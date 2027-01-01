if (CONFIG_BSP_TARGET_TANMATSU)
list(APPEND files "tanmatsu_coprocessor.bin")
list(APPEND files "p4_bootloader.bin")
endif()

idf_build_get_property(idf_target IDF_TARGET)
if("${idf_target}" STREQUAL "esp32p4")
list(APPEND extra_requires
	esp-hosted-tanmatsu
	usb-host
)
endif()

if("${idf_target}" STREQUAL "esp32s31")
list(APPEND extra_requires
	usb-host
)
endif()

if(CONFIG_ENABLE_LAUNCHERPLUGINS)
list(APPEND extra_sources
	# Plugin system
	"plugin_api.c"
	"plugin_manager.c"
	"menu/menu_plugins.c"
)
endif()

if(CONFIG_ENABLE_AUDIOMIXER)
list(APPEND extra_sources
	"audio_mixer.c"
	"hardware_test/test_audio.c"
)
endif()

idf_component_register(
	SRCS
		# Application
		"main.c"
		"common/display.c"
		"common/theme.c"
		"common/theme_derive.c"
		"common/theme_presets.c"
		"common/device.c"
		
		# Menus
		"menu/home.c"
		"menu/menu_helpers.c"
		"menu/screen_run.c"
		"menu/settings.c"
		"menu/information.c"
		"menu/tools.c"
		"menu/about.c"
		"menu/wifi.c"
		"menu/wifi_edit.c"
		"menu/wifi_scan.c"
		"menu/apps.c"
		"menu/app_inspect.c"
		"menu/firmware_update.c"
		"menu/message_dialog.c"
		"menu/menu_device_information.c"
		"menu/settings_clock.c"
		"menu/settings_clock_timezone.c"
		"menu/charging_mode.c"
		"menu/textedit.c"
		"menu/radio_update.c"
		"menu/nametag.c"
		"menu/menu_repository_client.c"
		"menu/menu_repository_client_categories.c"
		"menu/menu_repository_client_project.c"
		"menu/menu_wifi_info.c"
		"menu/menu_power_information.c"
		"menu/menu_hardware_test.c"
		"menu/menu_filebrowser.c"
		"menu/menu_radio_apps.c"
		"menu/menu_brightness.c"
		"menu/settings_repository.c"
		"menu/settings_lora.c"
		"menu/lora_information.c"
		"menu/owner.c"
		"menu/settings_theme.c"
		"menu/color_editor.c"
		"menu/sensors.c"
		"menu/signature_test.c"
		"radio_ota.c"
		"radio_sdio_port.c"
		"lora_settings_handler.c"
		"radio_system_protocol_client.c"
		"radio_badgelink_protocol_client.c"

		# Tests
		"hardware_test/test_keyboard_stuck_keys.c"
		"hardware_test/test_keyboard.c"
		"hardware_test/test_led.c"

		# Fonts
		"chakrapetchmedium.c"
		"rajdhani.c"

		# Libraries
		"coprocessor_management.c"
		"wifi_ota.c"
		"icon_provisioning.c"
		"usb_device.c"
		"esp_efuse_custom_table.c"
		"app_metadata_parser.c"
		"http_download.c"
		"repository_cache.c"
		"repository_client.c"
		"device_information.c"
		"filesystem_utils.c"
		"app_management.c"
		"ntp.c"
		"device_settings.c"
		"appfs_settings.c"
		"app_usage.c"
		"app_favorite.c"
		"badgelink_device_info.c"
		"badgelink_input_inject.c"
		"badgelink_screen_capture.c"
		"fastopen.c"
		"global_event_handler.c"
		"bootloader_update.c"
		"synthwave.c"
		"mch2022_logo.c"
		"hackaday2025_logo.c"

		${extra_sources}

	PRIV_REQUIRES
		fatfs
		nvs_flash
		badge-bsp
		gui
		material-icons
		wpa_supplicant
		esp_https_ota
		app_update
		esp_bootloader_format
		custom-certificates
		wifi-manager
		esp-tls
		pax-gfx
		pax-codecs
		efuse
		timezone
		freertos
		badgelink
		tanmatsu-wifi
		lwip
		eeprom
		tanmatsu-addon
		tanmatsu-lora
		tanmatsu-settings
		scd4x
		esp_driver_tsens
		esp_driver_usb_serial_jtag
		esp_driver_uart
		signature
		${extra_requires}
	INCLUDE_DIRS
		"."
		"include"
		"hardware_test"
	EMBED_FILES
		${files}
)

if(CONFIG_ENABLE_LAUNCHERPLUGINS AND "${idf_target}" STREQUAL "esp32p4")
# idf_component_optional_requires runs after Kconfig is processed, so CONFIG_*
# values are available here. The early-scan REQUIRES list above can't depend
# on CONFIG_* values, so plugin-only deps must be added through this hook.
idf_component_optional_requires(PRIVATE badge-elf badge-elf-api plugin-api)
endif()

if(CONFIG_BSP_TARGET_TANMATSU)
# Radio firmware update over SDIO through the ESP32-C6 ROM bootloader (radio_ota.c, radio_sdio_port.c)
idf_component_optional_requires(PRIVATE esp-serial-flasher esp_driver_sdmmc sdmmc)
endif()

if (FAT STREQUAL "1")
fatfs_create_spiflash_image(locfd ../fat/${DEVICE} FLASH_IN_PROJECT)
endif()

idf_build_set_property(COMPILE_OPTIONS "-Wno-error=unused-variable" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=unused-const-variable" APPEND)
