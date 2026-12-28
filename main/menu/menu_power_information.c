#include "menu_power_information.h"
#include <string.h>
#include "bsp/input.h"
#include "bsp/power.h"
#include "common/display.h"
#include "common/theme.h"
#include "driver/temperature_sensor.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "gui_elements.h"
#include "menu/message_dialog.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_text.h"
#include "pax_types.h"

#if defined(GAMEPAD_UI)
#define FOOTER_LEFT ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_B " Back"}}), 1
#else
#define FOOTER_LEFT ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}}), 2
#endif
#define FOOTER_RIGHT NULL, 0
#define TEXT_FONT    pax_font_sky_mono
#define TEXT_SIZE    18

#if defined(CONFIG_IDF_TARGET_ESP32P4)
static temperature_sensor_handle_t temp_handle = NULL;
#endif

// The information lines; read again every refresh
static void fill(pgui_elem_t* text) {
    gui_text_clear(text);
    char text_buffer[256];

    bsp_power_battery_information_t information = {0};

    esp_err_t res = bsp_power_get_battery_information(&information);

    if (res != ESP_OK) {
        snprintf(text_buffer, sizeof(text_buffer), "Unavailable (%s)", esp_err_to_name(res));
        gui_text_add_line(text, "%s", text_buffer);
        return;
    }

    if (information.battery_available) {
        snprintf(text_buffer, sizeof(text_buffer), "Battery type:             %s",
                 information.type ? information.type : "Unknown");
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Charging disabled:        %s",
                 information.charging_disabled ? "Yes" : "No");
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Battery charging:         %s",
                 information.battery_charging ? "Yes" : "No");
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Max charging current:     %" PRIu16 " mA",
                 information.maximum_charging_current);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Current charging current: %" PRIu16 " mA",
                 information.current_charging_current);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Battery voltage:          %" PRIu16 " mV", information.voltage);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Charging target voltage:  %" PRIu16 " mV",
                 information.charging_target_voltage);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Remaining charge:         %.2f%%",
                 information.remaining_percentage);
        gui_text_add_line(text, "%s", text_buffer);
    } else {
        snprintf(text_buffer, sizeof(text_buffer), "No battery detected");
        gui_text_add_line(text, "%s", text_buffer);
    }

    gui_text_add_blank(text);
    snprintf(text_buffer, sizeof(text_buffer), "Power supply detected:    %s",
             information.power_supply_available ? "Yes" : "No");
    gui_text_add_line(text, "%s", text_buffer);

    uint16_t  system_voltage = 0;
    esp_err_t res_sys        = bsp_power_get_system_voltage(&system_voltage);
    if (res_sys == ESP_OK) {
        snprintf(text_buffer, sizeof(text_buffer), "System voltage:           %" PRIu16 " mV", system_voltage);
        gui_text_add_line(text, "%s", text_buffer);
    }

    uint16_t  input_voltage = 0;
    esp_err_t res_input     = bsp_power_get_input_voltage(&input_voltage);
    if (res_input == ESP_OK) {
        snprintf(text_buffer, sizeof(text_buffer), "Input voltage:            %" PRIu16 " mV", input_voltage);
        gui_text_add_line(text, "%s", text_buffer);
    }

#if defined(CONFIG_IDF_TARGET_ESP32P4)
    res = temperature_sensor_enable(temp_handle);
    if (res == ESP_OK) {
        float tsens_out;
        res = temperature_sensor_get_celsius(temp_handle, &tsens_out);
        if (res == ESP_OK) {
            gui_text_add_blank(text);
            snprintf(text_buffer, sizeof(text_buffer), "SoC temperature:         ~%.2f *C", tsens_out);
            gui_text_add_line(text, "%s", text_buffer);
        };
        temperature_sensor_disable(temp_handle);
    }
#endif
}

static void on_refresh(gui_screen_t* screen) {
    fill(screen->root);
    gui_screen_request_redraw(screen);  // As before: the whole screen, every refresh
}

void menu_power_information(void) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    if (temp_handle == NULL) {
        temperature_sensor_config_t temp_sensor_config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(20, 50);
        ESP_ERROR_CHECK(temperature_sensor_install(&temp_sensor_config, &temp_handle));
    }
#endif

    pgui_elem_t* text = gui_text_new(TEXT_FONT, TEXT_SIZE, TEXT_SIZE + 2);
    if (text != NULL) {
        fill(text);
    }
    menu_run_text(text, ((gui_element_icontext_t[]){{get_icon(ICON_INFO), "Power information"}}), 1, FOOTER_LEFT,
                  FOOTER_RIGHT, on_refresh);
}
