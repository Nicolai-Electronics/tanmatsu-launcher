// SPDX-License-Identifier: MIT
// Launcher startup on the host: the parts of app_main() (main/main.c) that the GUI depends on, in the same order.
// Hardware checks, firmware updates, Wi-Fi and LoRa tasks, app autostart and the welcome message are left out.

#include <stdlib.h>
#include "bsp/device.h"
#include "bsp/display.h"
#include "common/display.h"
#include "common/theme.h"
#include "device_settings.h"
#include "esp_log.h"
#include "global_event_handler.h"
#include "host.h"
#include "icons.h"
#include "menu/home.h"
#include "nvs_flash.h"
#include "timezone.h"

static const char* TAG = "host";

void host_app_run(void) {
    ESP_ERROR_CHECK(nvs_flash_init());
    theme_initialize();

    const bsp_configuration_t bsp_configuration = {
        .display =
            {
                .requested_color_format = BSP_DISPLAY_COLOR_FORMAT_24_888RGB,
                .num_fbs                = 1,
            },
    };
    ESP_ERROR_CHECK(bsp_device_initialize(&bsp_configuration));
    bsp_display_set_backlight_brightness(100);
    ESP_ERROR_CHECK(display_init());

    device_settings_apply();
    load_icons(get_theme()->palette.color_foreground);

    if (timezone_nvs_apply("system", "timezone") != ESP_OK) {
        const timezone_t* zone = NULL;
        if (timezone_get_name("Etc/UTC", &zone) == ESP_OK) {
            timezone_nvs_set("system", "timezone", zone->name);
            timezone_nvs_set_tzstring("system", "tz", zone->tz);
            timezone_apply_timezone(zone);
        } else {
            ESP_LOGE(TAG, "Timezone Etc/UTC not found");
        }
    }

    global_event_handler_initialize();

    menu_home();
    exit(0);
}
