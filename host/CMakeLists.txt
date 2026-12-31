# SPDX-License-Identifier: MIT
#
# Host (PC) build of the launcher GUI.
#
# Compiles the real launcher screens (main/menu, main/common), the gui component and pax against a host
# implementation of the BSP and small fakes of the hardware and network backends. Used for:
#   - gui_test: headless, scripted screenshots compared against reference images (CI)
#   - sim:      interactive SDL2 window (optional, needs SDL2)
#
# Configure the target with ESP-IDF first (make build DEVICE=<device>): this build reuses the generated
# sdkconfig.h and the components downloaded into managed_components/.

cmake_minimum_required(VERSION 3.16)
project(launcher_host C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)

set(DEVICE "tanmatsu" CACHE STRING "Target device to simulate")
option(HOST_SDL "Build the interactive SDL2 simulator" ON)

get_filename_component(REPO ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)
set(HOST ${CMAKE_CURRENT_LIST_DIR})

# ---- Target configuration ------------------------------------------------------------------------------------------

set(SDKCONFIG_DIR ${REPO}/build/${DEVICE}/config)
if(NOT EXISTS ${SDKCONFIG_DIR}/sdkconfig.h)
    message(FATAL_ERROR "${SDKCONFIG_DIR}/sdkconfig.h not found: run 'make build DEVICE=${DEVICE}' first")
endif()
file(STRINGS ${SDKCONFIG_DIR}/sdkconfig.h SDKCONFIG_LINES REGEX "^#define CONFIG_")
set(SDKCONFIG_VALUES "")
foreach(line ${SDKCONFIG_LINES})
    if(line MATCHES "^#define (CONFIG_[A-Za-z0-9_]+) (.*)$")
        set(${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
    endif()
endforeach()

# Pax is configured with the same CONFIG_PAX_* values as the firmware, so it renders the same pixels.
set(PAX_CONFIG_DEFINES "")
foreach(line ${SDKCONFIG_LINES})
    if(line MATCHES "^#define (CONFIG_PAX_[A-Za-z0-9_]+) (.*)$" AND NOT CMAKE_MATCH_1 STREQUAL "CONFIG_PAX_USE_FREERTOS")
        list(APPEND PAX_CONFIG_DEFINES "${CMAKE_MATCH_1}=${CMAKE_MATCH_2}")
    endif()
endforeach()

# ---- Component lookup: a local clone in components/ wins over managed_components/ ------------------------------------

function(find_component var name)
    if(EXISTS ${REPO}/components/${name})
        set(${var} ${REPO}/components/${name} PARENT_SCOPE)
    elseif(EXISTS ${REPO}/managed_components/${name})
        set(${var} ${REPO}/managed_components/${name} PARENT_SCOPE)
    else()
        message(FATAL_ERROR "Component ${name} not found: run 'make build DEVICE=${DEVICE}' first")
    endif()
endfunction()

# Components that only some devices download (the ESP32-P4 ones). Their headers are added when present; on the other
# devices the launcher doesn't include them.
function(find_optional_component var name)
    if(EXISTS ${REPO}/components/${name})
        set(${var} ${REPO}/components/${name} PARENT_SCOPE)
    elseif(EXISTS ${REPO}/managed_components/${name})
        set(${var} ${REPO}/managed_components/${name} PARENT_SCOPE)
    else()
        set(${var} "" PARENT_SCOPE)
    endif()
endfunction()

find_component(PAX_GFX_DIR robotman2412__pax-gfx)
find_component(PAX_CODECS_DIR robotman2412__pax-codecs)
find_component(BSP_DIR badgeteam__badge-bsp)
find_component(SETTINGS_DIR nicolaielectronics__tanmatsu-settings)
find_component(CJSON_DIR espressif__cjson)
find_component(WIFI_MANAGER_DIR nicolaielectronics__wifi-manager)
find_component(LORA_DIR nicolaielectronics__tanmatsu-lora)
find_component(APPFS_DIR badgeteam__appfs)
find_component(ADDON_DIR nicolaielectronics__tanmatsu-addon)
find_component(SCD4X_DIR nicolaielectronics__scd4x)
find_component(BADGELINK_DIR badgeteam__badgelink)
find_optional_component(ELF_API_DIR badgeteam__badge-elf-api)
find_optional_component(BADGE_ELF_DIR badgeteam__badge-elf)
find_optional_component(DSI_ABSTRACTION_DIR nicolaielectronics__mipi_dsi_abstraction)
find_component(SX126X_DIR nicolaielectronics__sx126x)
find_optional_component(COPROCESSOR_DIR nicolaielectronics__tanmatsu_coprocessor)
find_optional_component(ESPTOOL_DIR badgeteam__esptool)

# ---- Common compile settings ---------------------------------------------------------------------------------------

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

# Shim headers for ESP-IDF and FreeRTOS come first, then the generated sdkconfig.h.
set(HOST_INCLUDES ${HOST}/include ${SDKCONFIG_DIR})

add_compile_options(-g -Wall -Wno-unused-variable -Wno-unused-function -Wno-unused-but-set-variable
                    -Wno-unused-const-variable -fno-common)
# The launcher is written for a 32-bit target: it stores small integers in pointer-sized callback arguments and
# prints size_t and uint64_t with 32-bit format specifiers. Both are harmless on a 64-bit host.
add_compile_options($<$<COMPILE_LANGUAGE:C>:-Wno-int-to-pointer-cast> $<$<COMPILE_LANGUAGE:C>:-Wno-pointer-to-int-cast>
                    -Wno-format)
add_compile_definitions(HOST_BUILD=1)

# ---- pax-gfx (core + gui) ------------------------------------------------------------------------------------------

set(PAX_STATIC ON)
add_subdirectory(${PAX_GFX_DIR} ${CMAKE_BINARY_DIR}/pax-gfx)
target_compile_definitions(pax_gfx PUBLIC ${PAX_CONFIG_DEFINES})
target_compile_definitions(pax_gui PUBLIC ${PAX_CONFIG_DEFINES})

# ---- pax-codecs ----------------------------------------------------------------------------------------------------

add_library(pax_codecs STATIC ${PAX_CODECS_DIR}/src/pax_codecs.c ${PAX_CODECS_DIR}/libspng/spng/spng.c
            ${HOST}/src/pax/pax_log.c)
target_include_directories(pax_codecs PUBLIC ${PAX_CODECS_DIR}/include ${PAX_CODECS_DIR}/libspng/spng)
target_compile_definitions(pax_codecs PRIVATE PAX_STANDALONE=1 PAX_COMPILE_MCR=0)
target_link_libraries(pax_codecs PUBLIC pax_gfx ZLIB::ZLIB)

# ---- Host platform: ESP-IDF/FreeRTOS compatibility, BSP, fakes ------------------------------------------------------

file(GLOB HOST_COMPAT_SRCS ${HOST}/src/compat/*.c)
file(GLOB HOST_BSP_SRCS ${HOST}/src/bsp/*.c)
# The BSP's own input hook system is target independent: use it as is.
list(APPEND HOST_BSP_SRCS ${BSP_DIR}/common/badge_bsp_input_hooks.c)
file(GLOB HOST_FAKE_SRCS ${HOST}/src/fakes/*.c)

# Real launcher sources ----------------------------------------------------------------------------------------------

file(GLOB LAUNCHER_MENU_SRCS ${REPO}/main/menu/*.c)
# Talks to the radio over the BadgeLink protocol (nanopb): faked in fake_radio.c
list(REMOVE_ITEM LAUNCHER_MENU_SRCS ${REPO}/main/menu/menu_radio_apps.c)
if(NOT CONFIG_ENABLE_LAUNCHERPLUGINS)
    list(REMOVE_ITEM LAUNCHER_MENU_SRCS ${REPO}/main/menu/menu_plugins.c)
endif()

set(LAUNCHER_SRCS
    ${LAUNCHER_MENU_SRCS}
    ${REPO}/main/common/display.c
    ${REPO}/main/common/theme.c
    ${REPO}/main/common/theme_derive.c
    ${REPO}/main/common/theme_presets.c
    ${REPO}/main/common/device.c
    ${REPO}/main/hardware_test/test_keyboard_stuck_keys.c
    ${REPO}/main/hardware_test/test_keyboard.c
    ${REPO}/main/hardware_test/test_led.c
    ${REPO}/main/chakrapetchmedium.c
    ${REPO}/main/rajdhani.c
    ${REPO}/main/synthwave.c
    ${REPO}/main/mch2022_logo.c
    ${REPO}/main/hackaday2025_logo.c
    ${REPO}/main/app_metadata_parser.c
    # Launcher logic without hardware dependencies
    ${REPO}/main/app_favorite.c
    ${REPO}/main/app_usage.c
    ${REPO}/main/appfs_settings.c
    ${REPO}/main/app_management.c
    ${REPO}/main/device_information.c
    ${REPO}/main/device_settings.c
    ${REPO}/main/fastopen.c
    ${REPO}/main/filesystem_utils.c
    ${REPO}/main/global_event_handler.c
    ${REPO}/main/repository_cache.c
    ${REPO}/main/repository_client.c
    ${WIFI_MANAGER_DIR}/wifi_settings.c
)

file(GLOB GUI_SRCS ${REPO}/components/gui/*.c)
file(GLOB TIMEZONE_SRCS ${REPO}/components/timezone/*.c)
file(GLOB SETTINGS_SRCS ${SETTINGS_DIR}/src/*.c)

set(LAUNCHER_INCLUDES
    ${REPO}/main
    ${REPO}/main/include
    ${REPO}/main/hardware_test
    ${REPO}/components/gui/include
    ${REPO}/components/material-icons/include
    ${REPO}/components/timezone/include
    ${REPO}/components/plugin-api/include
    ${REPO}/components/usb-host/include
    ${REPO}/components/signature/include
    ${BSP_DIR}
    ${BSP_DIR}/common
    ${SETTINGS_DIR}/include
    ${CJSON_DIR}/cJSON
    ${WIFI_MANAGER_DIR}
    ${LORA_DIR}/include
    ${APPFS_DIR}/include
    ${ADDON_DIR}/include
    ${SCD4X_DIR}
    ${BADGELINK_DIR}
    ${SX126X_DIR}
)

# Everything except the entry points, as one library shared by the test runner and the simulator.
add_library(launcher_host STATIC
    ${LAUNCHER_SRCS}
    ${GUI_SRCS}
    ${REPO}/components/material-icons/icons.c
    ${TIMEZONE_SRCS}
    ${SETTINGS_SRCS}
    ${CJSON_DIR}/cJSON/cJSON.c
    ${CJSON_DIR}/cJSON/cJSON_Utils.c
    ${HOST_COMPAT_SRCS}
    ${HOST_BSP_SRCS}
    ${HOST_FAKE_SRCS}
    ${HOST}/src/host_app.c
    ${HOST}/src/host_input.c
    ${HOST}/src/host_png.c
)
target_include_directories(launcher_host PUBLIC ${HOST_INCLUDES} ${LAUNCHER_INCLUDES} ${HOST}/src)
foreach(dir ${ELF_API_DIR}/include ${BADGE_ELF_DIR}/include ${DSI_ABSTRACTION_DIR}/include ${COPROCESSOR_DIR}
            ${ESPTOOL_DIR}/include)
    if(IS_DIRECTORY ${dir} AND NOT dir STREQUAL "/include")
        target_include_directories(launcher_host PUBLIC ${dir})
    endif()
endforeach()
target_compile_definitions(launcher_host PUBLIC HOST_DEVICE="${DEVICE}" HOST_FAT_DIR="${REPO}/fat/${DEVICE}"
                                                   HOST_APPS_DIR="${HOST}/apps"
                                                   HOST_REPOSITORY_DIR="${HOST}/repository")
target_link_libraries(launcher_host PUBLIC pax_gui pax_gfx pax_codecs Threads::Threads m)

# Absolute paths used by the launcher (/int, /sd) are redirected to host folders: see src/compat/host_vfs.c.
set(HOST_WRAPPED_FUNCTIONS fopen opendir stat access mkdir remove rename unlink rmdir time gettimeofday settimeofday)
set(HOST_WRAP_OPTIONS "")
foreach(fn ${HOST_WRAPPED_FUNCTIONS})
    list(APPEND HOST_WRAP_OPTIONS "-Wl,--wrap=${fn}")
endforeach()

# ---- Executables ---------------------------------------------------------------------------------------------------

add_executable(gui_test ${HOST}/src/gui_test.c)
target_link_libraries(gui_test PRIVATE launcher_host)
target_link_options(gui_test PRIVATE ${HOST_WRAP_OPTIONS})

enable_testing()

# Unit tests of launcher code that runs without the launcher (e.g. the pgui glue)
add_executable(unit_test ${HOST}/src/unit_test.c ${HOST}/src/unit_repository_cache.c)
target_link_libraries(unit_test PRIVATE launcher_host)
target_link_options(unit_test PRIVATE ${HOST_WRAP_OPTIONS})
add_test(NAME unit COMMAND unit_test WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# Every script in tests/ is a test. Its screenshots are compared with golden/<device>/<script>/<shot>.png.
# Run them with ctest; a script that does not apply to this device is reported as skipped.
file(GLOB GUI_TEST_SCRIPTS ${HOST}/tests/*.txt)
foreach(script ${GUI_TEST_SCRIPTS})
    get_filename_component(name ${script} NAME_WE)
    add_test(NAME ${name}
             COMMAND gui_test --reference ${HOST}/golden/${DEVICE}/${name}
                              --output ${CMAKE_BINARY_DIR}/gui-test/${name} ${script})
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
endforeach()

if(HOST_SDL)
    find_package(SDL2 QUIET)
    if(SDL2_FOUND)
        add_executable(sim ${HOST}/src/sim.c)
        target_link_libraries(sim PRIVATE launcher_host SDL2::SDL2)
        target_link_options(sim PRIVATE ${HOST_WRAP_OPTIONS})
    else()
        message(WARNING "SDL2 not found: the interactive simulator (sim) is not built. Install SDL2 (or sdl2-compat).")
    endif()
endif()
