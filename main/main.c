#include <stdio.h>
#include <sys/time.h>
#include <time.h>
#include "addon.h"
#include "app_favorite.h"
#include "app_management.h"
#include "app_metadata_parser.h"
#include "appfs.h"
#include "badgelink.h"
#include "badgelink_device_info.h"
#include "badgelink_input_inject.h"
#include "badgelink_screen_capture.h"
#include "bootloader_update.h"
#include "bsp/audio.h"
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/i2c.h"
#include "bsp/input.h"
#include "bsp/led.h"
#include "bsp/power.h"
#include "bsp/rtc.h"
#include "bsp/storage.h"
#include "cJSON.h"
#include "chakrapetchmedium.h"
#include "common/device.h"
#include "common/display.h"
#include "common/theme.h"
#include "coprocessor_management.h"
#include "custom_certificates.h"
#include "device_information.h"
#include "device_settings.h"
#include "driver/gpio.h"
#include "eeprom.h"
#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_heap_caps_init.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_types.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_system.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "global_event_handler.h"
#include "gui_element_footer.h"
#include "gui_element_header.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "hal/lcd_types.h"
#include "icon_provisioning.h"
#include "icons.h"
#include "lora.h"
#include "lora_settings_handler.h"
#include "menu/apps.h"
#include "menu/home.h"
#include "menu/menu_device_information.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "ntp.h"
#include "nvs_flash.h"
#include "nvs_settings.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "portmacro.h"
#include "radio_badgelink_protocol_client.h"
#include "radio_ota.h"
#include "radio_system_protocol_client.h"
#include "repository_client.h"
#include "sdkconfig.h"
#include "timezone.h"
#include "usb_device.h"
#include "wifi_connection.h"
#include "wifi_remote.h"

#ifdef CONFIG_ENABLE_AUDIOMIXER
#include "audio_mixer.h"
#endif
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
#include "plugin_manager.h"
#endif

#if defined(CONFIG_BSP_TARGET_TANMATSU)
#include "bsp/tanmatsu.h"
#include "tanmatsu_coprocessor.h"
#endif

#if defined(CONFIG_IDF_TARGET_ESP32P4)
#include "esp_hosted.h"
#endif

#if defined(CONFIG_BSP_TARGET_TANMATSU) || defined(CONFIG_BSP_TARGET_ESP32_P4_FUNCTION_EV_BOARD) || \
    defined(CONFIG_BSP_TARGET_ESP32_S31_KORVO_1)
#include "hid_keyboard.h"
#endif

// Constants
static char const TAG[] = "main";

// Global variables
static QueueHandle_t input_event_queue              = NULL;
static wl_handle_t   wl_handle                      = WL_INVALID_HANDLE;
static bool          wifi_stack_initialized         = false;
static bool          wifi_stack_task_done           = false;
static bool          wifi_firmware_version_mismatch = false;
static bool          display_available              = false;

lora_handle_t lora_handle = {0};

lora_handle_t* lora_get_handle(void) {
    return &lora_handle;
}

static void fix_rtc_out_of_bounds(void) {
    time_t rtc_time = time(NULL);

    bool adjust = false;

    if (rtc_time < 1735689600) {  // 2025-01-01 00:00:00 UTC
        rtc_time = 1735689600;
        adjust   = true;
    }

    if (rtc_time > 4102441200) {  // 2100-01-01 00:00:00 UTC
        rtc_time = 4102441200;
        adjust   = true;
    }

    if (adjust) {
        struct timeval rtc_timeval = {
            .tv_sec  = rtc_time,
            .tv_usec = 0,
        };

        settimeofday(&rtc_timeval, NULL);
        bsp_rtc_set_time(rtc_time);
    }
}

bool wifi_stack_get_initialized(void) {
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    bsp_radio_state_t state;
    bsp_power_get_radio_state(&state);
    return wifi_stack_initialized && state == BSP_POWER_RADIO_STATE_APPLICATION;
#else
    return wifi_stack_initialized;
#endif
}

bool wifi_stack_get_version_mismatch(void) {
    return wifi_firmware_version_mismatch;
}

bool wifi_stack_get_task_done(void) {
    return wifi_stack_task_done;
}

static void wifi_task(void* pvParameters) {
    while (!wifi_stack_get_initialized()) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    ESP_LOGI(TAG, "WiFi task started");

#if defined(CONFIG_BSP_TARGET_TANMATSU)
    radio_system_protocol_information_t radio_information = {0};
    if (radio_system_protocol_get_information(&radio_information) == ESP_OK) {
        wifi_firmware_version_mismatch = (strcmp(radio_information.firmware_version, "v3.6.0") != 0);
    } else {
        wifi_firmware_version_mismatch = true;
        ESP_LOGW(TAG, "Radio version mismatch (expected 'v3.6.0', found '%s')", radio_information.firmware_version);
    }

    device_identity_t identity = {0};
    if (read_device_identity(&identity) == ESP_OK) {
        if (radio_information.board_revision != identity.revision ||
            radio_information.country_code[0] != identity.region[0] ||
            radio_information.country_code[1] != identity.region[1]) {
            radio_system_protocol_configuration_t configuration;
            configuration.board_revision = identity.revision, memcpy(configuration.country_code, identity.region, 2);
            if (radio_system_protocol_set_configuration(&configuration) == ESP_OK) {
                ESP_LOGI(TAG, "Configured radio");
            } else {
                ESP_LOGW(TAG, "Failed to configure radio");
            }
        } else {
            ESP_LOGI(TAG, "Radio already configured");
        }
    } else {
        ESP_LOGW(TAG, "Failed to read device identity");
    }
#endif

    if (ntp_get_enabled()) {
        if (wifi_connect_try_all() == ESP_OK) {
            esp_err_t res = ntp_start_service("pool.ntp.org");
            if (res == ESP_OK) {
                res = ntp_sync_wait();
                if (res != ESP_OK) {
                    ESP_LOGW(TAG, "NTP time sync failed: %s", esp_err_to_name(res));
                } else {
                    time_t rtc_time = time(NULL);
                    bsp_rtc_set_time(rtc_time);
                    ESP_LOGI(TAG, "NTP time sync succesful, RTC updated");
                }
            } else {
                ESP_LOGE(TAG, "Failed to initialize NTP service: %s", esp_err_to_name(res));
            }
        } else {
            ESP_LOGW(TAG, "Could not connect to network for NTP");
        }
    }

    vTaskDelete(NULL);
}

static void lora_task(void* pvParameters) {
    while (!wifi_stack_get_initialized()) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    if (device_has_lora()) {
        lora_protocol_status_params_t status = {0};
        esp_err_t                     res    = lora_get_status(&lora_handle, &status);
        if (res != ESP_OK) {
            ESP_LOGE(TAG, "Failed to read LoRa radio status: %s", esp_err_to_name(res));
            vTaskDelete(NULL);
        }

        ESP_LOGI(TAG, "LoRa radio version string: %s", status.version_string);

        lora_protocol_mode_t mode;
        res = lora_get_mode(&lora_handle, &mode);
        if (res != ESP_OK) {
            ESP_LOGE(TAG, "Failed to get LoRa mode: %s", esp_err_to_name(res));
            vTaskDelete(NULL);
        }
        ESP_LOGI(TAG, "LoRa mode: %d", (int)mode);

        if (status.chip_type == LORA_PROTOCOL_CHIP_SX1268) {
            ESP_LOGW(TAG, "SX1268 LoRa radio detected");
        } else {
            ESP_LOGW(TAG, "SX1262 LoRa radio detected");
        }

        res = lora_set_mode(&lora_handle, LORA_PROTOCOL_MODE_STANDBY_RC);
        if (res == ESP_OK) {
            ESP_LOGI(TAG, "LoRa set to standby mode");
        } else {
            ESP_LOGE(TAG, "Failed to set LoRa mode: %s", esp_err_to_name(res));
        }

        res = lora_apply_settings();
        if (res == ESP_OK) {
            ESP_LOGI(TAG, "LoRa configuration set");
        } else {
            ESP_LOGE(TAG, "Failed to set LoRa configuration: %s", esp_err_to_name(res));
        }

        res = lora_set_mode(&lora_handle, LORA_PROTOCOL_MODE_RX);
        if (res == ESP_OK) {
            ESP_LOGI(TAG, "LoRa set to RX mode");
        } else {
            ESP_LOGE(TAG, "Failed to set LoRa mode: %s", esp_err_to_name(res));
        }

        vTaskDelay(pdMS_TO_TICKS(1000));

        res = lora_get_mode(&lora_handle, &mode);
        if (res == ESP_OK) {
            ESP_LOGI(TAG, "LoRa mode (after setting to RX): %d", (int)mode);
        } else {
            ESP_LOGE(TAG, "Failed to get LoRa mode: %s", esp_err_to_name(res));
        }
    }

    vTaskDelete(NULL);
}

static void monitor_task(void* pvParameters) {
    while (1) {
        ESP_LOGI(TAG, "free:%lu min-free:%lu lfb-dma:%u lfb-def:%u lfb-8bit:%u\n", esp_get_free_heap_size(),
                 esp_get_minimum_free_heap_size(), heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
                 heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT),
                 heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));

#if CONFIG_PM_ENABLE
        esp_pm_config_t pm_config = {0};
        esp_err_t       res       = esp_pm_get_configuration(&pm_config);
        if (res == ESP_OK) {
            ESP_LOGI(TAG, "PM config: max_freq_mhz=%d min_freq_mhz=%d light_sleep_enable=%d", pm_config.max_freq_mhz,
                     pm_config.min_freq_mhz, pm_config.light_sleep_enable);
        } else {
            ESP_LOGE(TAG, "Failed to get PM configuration: %s", esp_err_to_name(res));
        }

        esp_pm_lock_stats_t lock_stats[ESP_PM_LOCK_MAX] = {0};
        res                                             = esp_pm_get_lock_stats_all(lock_stats);
        if (res == ESP_OK) {
            static const char* lock_type_names[ESP_PM_LOCK_MAX] = {
                [ESP_PM_CPU_FREQ_MAX]   = "CPU_FREQ_MAX",
                [ESP_PM_APB_FREQ_MAX]   = "APB_FREQ_MAX",
                [ESP_PM_NO_LIGHT_SLEEP] = "NO_LIGHT_SLEEP",
            };
            for (int i = 0; i < ESP_PM_LOCK_MAX; i++) {
                ESP_LOGI(TAG, "PM lock %-14s: created=%u acquired=%u", lock_type_names[i],
                         (unsigned int)lock_stats[i].created, (unsigned int)lock_stats[i].acquired);
            }
        } else {
            ESP_LOGE(TAG, "Failed to get PM lock statistics: %s", esp_err_to_name(res));
        }

        esp_pm_dump_locks(stdout);
#endif
        vTaskDelay(pdMS_TO_TICKS(5000));
    }

    vTaskDelete(NULL);
}

esp_err_t check_i2c_bus(void) {
    i2c_master_bus_handle_t i2c_bus_handle_internal;
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    ESP_ERROR_CHECK(bsp_i2c_primary_bus_get_handle(&i2c_bus_handle_internal));
    esp_err_t ret_codec  = i2c_master_probe(i2c_bus_handle_internal, 0x08, 50);
    esp_err_t ret_bmi270 = i2c_master_probe(i2c_bus_handle_internal, 0x68, 50);

    if (ret_codec) {
        ESP_LOGE(TAG, "Audio codec not found on I2C bus");
    }

    if (ret_bmi270) {
        ESP_LOGE(TAG, "Orientation sensor not found on I2C bus");
    }

    if (ret_codec != ESP_OK && ret_bmi270 != ESP_OK) {
        // Neither the audio codec nor the BMI270 sensor were found on the I2C bus.
        // This probably means something is wrong with the I2C bus, we check if the coprocessor is present
        // to determine if the I2C bus is working at all
        esp_err_t ret_coprocessor = i2c_master_probe(i2c_bus_handle_internal, 0x5F, 50);
        if (ret_coprocessor != ESP_OK) {
            ESP_LOGE(TAG, "Coprocessor not found on I2C bus");
            if (display_available) {
                pax_buf_t* buffer = display_get_buffer();
                pax_background(buffer, 0xFFFF0000);
                pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 0,
                              "The internal I2C bus is not working!");
                pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 1,
                              "Please remove add-on board, modifications and other plugged in");
                pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 2,
                              "devices and wires and power cycle the device.");
                display_blit_buffer(buffer);
                vTaskDelay(pdMS_TO_TICKS(3000));
            }

            startup_dialog("Initializing coprocessor...");
            coprocessor_flash(true);
            return ESP_FAIL;
        } else {
            pax_buf_t* buffer = display_get_buffer();
            if (display_available) {
                pax_background(buffer, 0xFFFF0000);
                pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 0,
                              "Audio codec and orientation sensor not detected");
                pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 1,
                              "This could indicate a hardware issue.");
                pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 2,
                              "Please power cycle the device, if that does not");
                pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 3, "help please contact support.");
                display_blit_buffer(buffer);
                vTaskDelay(pdMS_TO_TICKS(3000));
            }
        }
    } else if (ret_codec != ESP_OK) {
        if (display_available) {
            pax_buf_t* buffer = display_get_buffer();
            pax_background(buffer, 0xFFFF0000);
            pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 0, "Audio codec not detected");
            pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 1,
                          "This could indicate a hardware issue.");
            pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 2,
                          "Please power cycle the device, if that does not");
            pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 3, "help please contact support.");
            display_blit_buffer(buffer);
            vTaskDelay(pdMS_TO_TICKS(3000));
        }
    } else if (ret_bmi270 != ESP_OK) {
        if (display_available) {
            pax_buf_t* buffer = display_get_buffer();
            pax_background(buffer, 0xFFFF0000);
            pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 0, "Orientation sensor does not respond");
            pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 1,
                          "This could indicate a hardware issue.");
            pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 2,
                          "Please power cycle the device, if that does not");
            pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 18 * 3, "help please contact support.");
            display_blit_buffer(buffer);
            vTaskDelay(pdMS_TO_TICKS(3000));
        }
    }
#endif
    return ESP_OK;
}

static void* json_malloc(size_t size) {
    return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
}

#if CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL
static void reserve_internal_memory(size_t size) {
    while (size > 0) {
        size_t chunk = heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (chunk > size) {
            chunk = size;
        }
        uint8_t* pool = chunk > 0 ? heap_caps_malloc(chunk, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) : NULL;
        if (pool == NULL) {
            ESP_LOGE(TAG, "Failed to reserve internal memory");
            return;
        }
        const uint32_t caps[] = {0, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL, MALLOC_CAP_8BIT | MALLOC_CAP_32BIT};
        if (heap_caps_add_region_with_caps(caps, (intptr_t)pool, (intptr_t)pool + chunk - 1) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to register reserved internal memory");
            heap_caps_free(pool);
            return;
        }
        size -= chunk;
    }
}
#endif

void app_main(void) {
#if CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL
    reserve_internal_memory(CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL);
#endif
    cJSON_InitHooks(&(cJSON_Hooks){.malloc_fn = json_malloc, .free_fn = free});

    // Initialize the Non Volatile Storage service
    esp_err_t res = nvs_flash_init();
    if (res == ESP_ERR_NVS_NO_FREE_PAGES || res == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        res = nvs_flash_init();
    }
    ESP_ERROR_CHECK(res);

    // Initialize theme struct
    nvs_settings_erase_legacy_theme();  // The fixed list of themes of older versions
    theme_initialize();

    // Initialize the Board Support Package
    const bsp_configuration_t bsp_configuration = {
        .display =
            {
                .requested_color_format = BSP_DISPLAY_COLOR_FORMAT_24_888RGB,
                .num_fbs                = 1,
            },
    };
    esp_err_t bsp_init_result = bsp_device_initialize(&bsp_configuration);

    if (bsp_init_result == ESP_OK) {
        ESP_ERROR_CHECK(bsp_input_get_queue(&input_event_queue));
        bsp_display_set_backlight_brightness(100);
    }

    display_available = display_init() == ESP_OK;
    if (display_available) {
        pax_set_renderer_async(true);
    } else {
        // No display detected (or it failed to respond): signal the error on the LEDs
        // instead, since we have no screen to show it on. Keep LEDs in manual mode so
        // the later `bsp_led_set_mode(true)` call below doesn't override this indicator.
        ESP_LOGE(TAG, "No display detected, continuing without display output");
        if (!bsp_device_get_initialized_without_coprocessor()) {
            bsp_led_set_mode(false);
            bsp_led_set_brightness(100);
            uint32_t led_count = 0;
            bsp_led_get_count(&led_count);
            for (uint32_t i = 0; i < led_count; i++) {
                bsp_led_set_pixel_rgb(i, 255, 0, 0);
            }
            bsp_led_send();
        }
    }

    if (bsp_device_get_initialized_without_coprocessor()) {
        startup_dialog("Device started without coprocessor!");
        ESP_LOGW(TAG, "Device started without coprocessor!");
        vTaskDelay(pdMS_TO_TICKS(2000));
    } else if (bsp_init_result != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize BSP, bailing out.");

        bsp_led_set_mode(false);
        bsp_led_set_brightness(100);
        bsp_led_set_pixel_rgb(1, 0, 255, 255);
        bsp_led_send();

        bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_BOOTLOADER);
        return;
    }

    // Apply settings
    startup_dialog("Applying settings...");
    device_settings_apply();

    // Configure LEDs, unless they're already showing the "no display" error indicator
    if (display_available) {
        bsp_led_clear();
        bsp_led_set_mode(true);
    }

    // Bootloader
    startup_dialog("Checking bootloader...");
    bootloader_update();
    reinit_startup_dialog();

    // Collect device information for repository access
    repository_client_prepare_device_query();

    // Initialize filesystems
    startup_dialog("Mounting FAT filesystem...");

    esp_vfs_fat_mount_config_t fat_mount_config = {
        .format_if_mount_failed   = false,
        .max_files                = 10,
        .allocation_unit_size     = CONFIG_WL_SECTOR_SIZE,
        .disk_status_check_enable = false,
        .use_one_fat              = false,
    };

    res = esp_vfs_fat_spiflash_mount_rw_wl("/int", "locfd", &fat_mount_config, &wl_handle);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to mount FAT filesystem: %s", esp_err_to_name(res));
        if (display_available) {
            startup_dialog("Error: Failed to mount FAT filesystem");
            vTaskDelay(pdMS_TO_TICKS(2000));
        }
    } else {
        startup_dialog("Loading icons...");
        load_icons(get_theme()->palette.color_foreground);
    }

    startup_dialog("Checking I2C bus...");
    if (check_i2c_bus() != ESP_OK) {
        startup_dialog("Error: Internal I2C bus failure");
        return;
    }

    startup_dialog("Initializing coprocessor...");
    coprocessor_flash(false);

    if (bsp_init_result != ESP_OK || bsp_device_get_initialized_without_coprocessor()) {
        startup_dialog("Error: Failed to initialize coprocessor");
        return;
    }

    bool radio_recovery_requested = false;
    res = bsp_input_read_navigation_key(BSP_INPUT_NAVIGATION_KEY_VOLUME_UP, &radio_recovery_requested);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read volume up key state: %s", esp_err_to_name(res));
    }
    if (radio_recovery_requested) {
        bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_BOOTLOADER);
        ESP_LOGW(TAG, "Radio firmware update mode requested, starting radio in bootloader mode");
        printf(
            "Volume up was held down while starting the device. The radio is\nhas been started in bootloader "
            "\r\n"
            "mode to allow firmware recovery.\n\nGo to https://recovery.tanmatsu.cloud for instructions.");
        if (display_available) {
            gui_theme_t* theme = get_theme();
            pax_buf_t*   fb    = display_get_buffer();
            pax_background(fb, theme->palette.color_background);
            gui_header_draw(
                fb, theme,
                ((gui_element_icontext_t[]){{get_icon(ICON_SYSTEM_UPDATE), (char*)"Radio firmware update mode"}}), 1,
                NULL, 0);
            gui_footer_draw(fb, theme, NULL, 0, NULL, 0);
            int x = theme->menu.horizontal_margin + theme->menu.horizontal_padding;
            int y = theme->header.height + (theme->header.vertical_margin * 2) + theme->menu.vertical_margin +
                    theme->menu.vertical_padding;
            pax_draw_text(
                fb, theme->palette.color_foreground, theme->menu.text_font, 16, x, y + 18 * 0,
                "Volume up was held down while starting the device. The radio is\nhas been started in "
                "bootloader "
                "mode to allow firmware recovery.\n\nGo to https://recovery.tanmatsu.cloud for instructions.");
            display_blit_buffer(fb);
        }
        while (1) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }

    startup_dialog("Mounting AppFS filesystem...");
    res = appfsInit(APPFS_PART_TYPE, APPFS_PART_SUBTYPE);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize AppFS: %s", esp_err_to_name(res));
        pax_buf_t* buffer = display_get_buffer();
        pax_background(buffer, 0xFFFF0000);
        pax_draw_text(buffer, 0xFFFFFFFF, pax_font_sky_mono, 18, 0, 0, "Failed to initialize app filesystem");
        display_blit_buffer(buffer);
        return;
    }

    startup_dialog("Initializing clock...");
    bsp_rtc_update_time();
    if (timezone_nvs_apply("system", "timezone") != ESP_OK) {
        ESP_LOGE(TAG, "Failed to apply timezone, setting timezone to Etc/UTC");
        const timezone_t* zone = NULL;
        res                    = timezone_get_name("Etc/UTC", &zone);
        if (res != ESP_OK) {
            ESP_LOGE(TAG, "Timezone Etc/UTC not found");  // Should never happen
        } else {
            if (timezone_nvs_set("system", "timezone", zone->name) != ESP_OK) {
                ESP_LOGE(TAG, "Failed to save timezone to NVS");
            }
            if (timezone_nvs_set_tzstring("system", "tz", zone->tz) != ESP_OK) {
                ESP_LOGE(TAG, "Failed to save TZ string to NVS");
            }
        }
        timezone_apply_timezone(zone);
    }
    fix_rtc_out_of_bounds();

    startup_dialog("Initializing event handler...");
    global_event_handler_initialize();

    // App autostart
    esp_reset_reason_t reset_reason = esp_reset_reason();
    if ((reset_reason == ESP_RST_POWERON || reset_reason == ESP_RST_JTAG) && display_available) {
        char* autostart_slug = malloc(APP_MAX_SLUG_SIZE);
        if (autostart_slug) {
            if (app_autostart_get(autostart_slug) == ESP_OK && strlen(autostart_slug) > 0) {
                app_t** apps           = calloc(MAX_NUM_APPS, sizeof(app_t*));
                size_t  number_of_apps = apps != NULL ? create_list_of_apps(apps, MAX_NUM_APPS) : 0;

                app_t* app = NULL;
                for (size_t i = 0; i < number_of_apps; i++) {
                    if (apps[i] != NULL && apps[i]->slug != NULL) {
                        if (strncmp(apps[i]->slug, autostart_slug, APP_MAX_SLUG_SIZE) == 0) {
                            app = apps[i];
                        }
                    }
                }

                if (app == NULL) {
                    ESP_LOGE(TAG, "Could not find application '%s' to autostart, disabling autostart.", autostart_slug);
                    app_autostart_get(NULL);  // Reset autostart NVS entry when app can not be found
                    if (apps != NULL) {
                        free_list_of_apps(apps, MAX_NUM_APPS);
                        free(apps);
                    }
                } else {
                    bool canceled = false;
                    for (uint8_t i = 4; i >= 1; i--) {
                        char text[128] = {0};
                        snprintf(text, sizeof(text), "Starting %s in %u... Press X (F1) to cancel", autostart_slug, i);
                        startup_dialog(text);
                        bsp_input_event_t event;
                        if (xQueueReceive(input_event_queue, &event, pdMS_TO_TICKS(MENU_INPUT_REFRESH_TIMEOUT)) ==
                            pdTRUE) {
                            if (i < 3) i = 3;  // Reset counter on event
                            if (event.type == INPUT_EVENT_TYPE_NAVIGATION &&
                                (event.args_navigation.key == BSP_INPUT_NAVIGATION_KEY_F1 ||
                                 event.args_navigation.key == BSP_INPUT_NAVIGATION_KEY_HOME ||
                                 event.args_navigation.key == BSP_INPUT_NAVIGATION_KEY_ESC ||
                                 event.args_navigation.key == BSP_INPUT_NAVIGATION_KEY_SPACE_L ||
                                 event.args_navigation.key == BSP_INPUT_NAVIGATION_KEY_SPACE_M ||
                                 event.args_navigation.key == BSP_INPUT_NAVIGATION_KEY_SPACE_R) &&
                                event.args_navigation.state) {
                                canceled = true;
                                break;
                            }
                        }
                    }

                    if (!canceled) {
                        gui_theme_t* theme    = get_theme();
                        pax_buf_t*   buffer   = display_get_buffer();
                        pax_vec2_t   position = menu_calc_position(buffer, theme);
                        wifi_stack_task_done  = true;  // Workaround
                        execute_app(buffer, theme, position, app);
                        wifi_stack_task_done = false;  // Workaround
                        message_dialog(get_icon(ICON_ERROR), "Autostart failed",
                                       "The configured autostart app could not be started.", "Close");
                        reinit_startup_dialog();
                    }
                    free_list_of_apps(apps, MAX_NUM_APPS);
                    free(apps);
                }
            }
            free(autostart_slug);
        }
    }

    startup_dialog("Initializing certificate store...");
    ESP_ERROR_CHECK(initialize_custom_ca_store());

    // Temporary workaround because of an issue where ESP-HOSTED can try to allocate a lot of memory
    // if the communication channel is left open before restarting. Also prevents the radio from being
    // in unknown state.
    bsp_radio_state_t previous_state = BSP_POWER_RADIO_STATE_OFF;
    bsp_power_get_radio_state(&previous_state);
    if (previous_state != BSP_POWER_RADIO_STATE_OFF) {
        bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_APPLICATION);

    startup_dialog("Initializing radio...");
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    ESP_ERROR_CHECK(lora_init_remote(&lora_handle, 32));
    radio_system_protocol_init();           // Return value ignored
    radio_badgelink_protocol_client_init();  // Return value ignored
#endif

    if (wifi_remote_initialize() == ESP_OK) {
        res = wifi_connection_init_stack();
        if (res != ESP_OK) {
            ESP_LOGE(TAG, "Failed to initialize WiFi stack %d (%s)", res, esp_err_to_name(res));
        } else {
            wifi_stack_initialized = true;
        }
    } else {
        ESP_LOGE(TAG, "WiFi radio not responding, did you flash ESP-HOSTED firmware?");
    }
    wifi_stack_task_done = true;

    xTaskCreatePinnedToCore(wifi_task, TAG, 4096, NULL, 10, NULL, CONFIG_SOC_CPU_CORES_NUM - 1);
    if (device_has_lora()) {
        xTaskCreatePinnedToCore(lora_task, TAG, 4096, NULL, 10, NULL, CONFIG_SOC_CPU_CORES_NUM - 1);
    }
    // xTaskCreatePinnedToCore(monitor_task, TAG, 4096, NULL, 10, NULL, CONFIG_SOC_CPU_CORES_NUM - 1);

    startup_dialog("Initializing BadgeLink...");
    badgelink_init();
    badgelink_set_prepare_device_callback(prepare_device_for_app_launch);
    badgelink_set_usb_mode_callback(usb_mode_set_from_badgelink);
    badgelink_set_device_info_callback(badgelink_gather_device_info);
    badgelink_set_screenshot_callback(badgelink_capture_screen);
    badgelink_set_input_event_callback(badgelink_inject_input_event);
    usb_initialize();
    badgelink_start(usb_send_data);

    startup_dialog("Detecting Add-On boards...");
    addon_read_descriptor(ADDON_LOCATION_INTERNAL);
    addon_read_descriptor(ADDON_LOCATION_CATT);

    if (!display_available) {
        ESP_LOGE(TAG, "Started without display");

        bsp_led_set_mode(false);
        bsp_led_set_brightness(100);
        uint32_t led_count = 0;
        bsp_led_get_count(&led_count);
        for (uint32_t i = 0; i < led_count; i++) {
            bsp_led_set_pixel_rgb(i, 0, 255, 0);
        }
        bsp_led_send();
        return;
    }

    // Check patch level and apply patches if needed
    // Note: this explicitly checks the patch level once
    // if the patch fails we can at least try to show the menu,
    // the home menu will show a button to retry the patch in case of failure

    uint8_t patch = 0;
    nvs_settings_get_firmware_patch_level(&patch);
    if (patch < 9 && get_icons_missing()) {
        nvs_settings_set_firmware_patch_level(9);
        download_icons(true);
        bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
    }
    if (patch < 10 && wifi_stack_get_version_mismatch()) {
        nvs_settings_set_firmware_patch_level(10);
        bsp_audio_set_amplifier(false);  // Disable amplifier to prevent noise on reboot
        radio_ota_update();
        bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
    }

    // App start

    bsp_power_set_usb_host_boost_enabled(true);

#if defined(CONFIG_BSP_TARGET_TANMATSU) || defined(CONFIG_BSP_TARGET_ESP32_P4_FUNCTION_EV_BOARD) || \
    defined(CONFIG_BSP_TARGET_ESP32_S31_KORVO_1)
    res = hid_kbd_init();
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize USB HID keyboard support");
    }
#endif

#ifdef CONFIG_ENABLE_AUDIOMIXER
    startup_dialog("Initializing audio mixer...");
    res = audio_mixer_init();
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize audio mixer: %s", esp_err_to_name(res));
    }
#endif

#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
    startup_dialog("Initializing plugins...");
    plugin_manager_init();
    plugin_manager_load_autostart();
#endif

#if defined(CONFIG_BSP_TARGET_TANMATSU)
    uint8_t welcome = 0;
    nvs_settings_get_welcome_message_state(&welcome);

    const uint8_t welcome_target = 5;
    if (welcome < welcome_target) {
        /*const esp_app_desc_t* app_description   = esp_app_get_description();
        char                  title_buffer[128] = {0};
        snprintf(title_buffer, sizeof(title_buffer), "Welcome to Tanmatsu launcher %s", app_description->version);
        message_dialog(get_icon(ICON_HELP), title_buffer,
                       "This release adds support for new revisions of Tanmatsu\n"
                       "and fixes multiple issues with the repository client.\n"
                       "If you encounter bugs and/or crashes in the launcher\n"
                       "then please let us know via Github or Discord.\n",
                       "Close");*/
        nvs_settings_set_welcome_message_state(welcome_target);
    }
#endif

#if CONFIG_PM_ENABLE
    esp_pm_config_t pm_config = {
        .max_freq_mhz       = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
        .min_freq_mhz       = CONFIG_XTAL_FREQ,
        .light_sleep_enable = true,
    };
    res = esp_pm_configure(&pm_config);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to enable light sleep: %s", esp_err_to_name(res));
    }
#endif

    menu_home();
}
