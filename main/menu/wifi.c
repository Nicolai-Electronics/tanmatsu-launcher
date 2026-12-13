#include "wifi.h"
#include <string.h>
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "freertos/idf_additions.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu_wifi_info.h"
#include "message_dialog.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"
#include "wifi_connection.h"
#include "wifi_edit.h"
#include "wifi_scan.h"
#include "wifi_settings.h"

extern bool wifi_stack_get_initialized(void);

static wifi_ap_record_t connected_ap = {0};

static const char* get_current_connection_ssid(void) {
    bool        radio_initialized = wifi_stack_get_initialized();
    wifi_mode_t mode              = WIFI_MODE_NULL;
    if (radio_initialized && esp_wifi_get_mode(&mode) == ESP_OK) {
        if (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA) {
            if (wifi_connection_is_connected() && esp_wifi_sta_get_ap_info(&connected_ap) == ESP_OK) {
                return (char*)connected_ap.ssid;
            }
        }
    }
    return "";
}

static bool update_connected(uint8_t index) {
    bool            connected = false;
    wifi_settings_t settings  = {0};
    if (wifi_settings_get(index, &settings) == ESP_OK) {
        connected = (strncmp(get_current_connection_ssid(), settings.ssid, 32) == 0);
    }
    return connected;
}

static bool populate_menu_from_wifi_entries(menu_t* menu) {
    bool empty = true;
    for (uint32_t index = 0; index < WIFI_SETTINGS_MAX; index++) {
        wifi_settings_t settings;
        esp_err_t       res = wifi_settings_get(index, &settings);
        if (res == ESP_OK) {
            menu_insert_item(menu, (char*)settings.ssid, NULL, (void*)index, -1);
            empty = false;
        }
    }
    return !empty;
}

static void render(pax_buf_t* buffer, gui_theme_t* theme, menu_t* menu, pax_vec2_t position, bool partial, bool icons,
                   bool loading, bool connected) {
    if (!partial || icons) {
#if defined(GAMEPAD_UI)
        gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_START " Scan"}};
        gui_element_icontext_t footer_right[] = {
            {NULL, MCH2022_SYM_A " Edit"},
            {NULL, connected ? (MCH2022_SYM_HOME " Disconnect") : (MCH2022_SYM_HOME " Connect")}};
        render_base_screen_statusbar(buffer, theme, !partial, !partial || icons, !partial,
                                     ((gui_element_icontext_t[]){{get_icon(ICON_WIFI), "WiFi networks"}}), 1,
                                     footer_left, sizeof(footer_left) / sizeof(footer_left[0]), footer_right,
                                     sizeof(footer_right) / sizeof(footer_right[0]));
#else
        render_base_screen_statusbar(
            buffer, theme, !partial, !partial || icons, !partial,
            ((gui_element_icontext_t[]){{get_icon(ICON_WIFI), "WiFi networks"}}), 1,
            ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"},
                                        {get_icon(ICON_F1), "Back"},
                                        {get_icon(ICON_F2), "Scan"},
                                        {get_icon(ICON_F3), "Add manually"},
                                        {get_icon(ICON_F4), connected ? "Disconnect" : "Connect"},
                                        {get_icon(ICON_F5), "Remove"},
                                        {get_icon(ICON_F6), "Info"}}),
            7, ((gui_element_icontext_t[]){{NULL, "↑ / ↓ | ⏎ Edit"}}), 1);
#endif
    }
    menu_render(buffer, menu, position, theme, partial);
    if (menu_find_item(menu, 0) == NULL) {
        if (loading) {
            pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font, 16, position.x0,
                          position.y0 + 18 * 0, "Loading list of stored WiFi networks...");
        } else {
            pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font, 16, position.x0,
                          position.y0 + 18 * 0, "No WiFi networks stored");
        }
    }
    display_blit_buffer(buffer);
}

static void add_manually(pax_buf_t* buffer, gui_theme_t* theme) {
    int index = wifi_settings_find_empty_slot();
    if (index == -1) {
        message_dialog(get_icon(ICON_ERROR), "Error", "No empty slot, can not add another network", "Go back");
        return;
    }
    menu_wifi_edit(buffer, theme, index, true, "", 0);
}

static bool _menu_wifi(void) {
    pax_buf_t*    buffer              = display_get_buffer();
    gui_theme_t*  theme               = get_theme();
    char          message_buffer[128] = {0};
    QueueHandle_t input_event_queue   = NULL;
    ESP_ERROR_CHECK(bsp_input_get_queue(&input_event_queue));

    pax_vec2_t position = menu_calc_position(buffer, theme);

    menu_t menu = {0};
    menu_initialize(&menu);
    render(buffer, theme, &menu, position, false, true, true, false);
    populate_menu_from_wifi_entries(&menu);

    bool prev_connected = false;
    bool connected      = update_connected((uint32_t)menu_get_callback_args(&menu, menu_get_position(&menu)));
    render(buffer, theme, &menu, position, false, true, false, connected);

    while (1) {
        bsp_input_event_t event;
        if (xQueueReceive(input_event_queue, &event, pdMS_TO_TICKS(MENU_INPUT_REFRESH_TIMEOUT)) == pdTRUE) {
            switch (event.type) {
                case INPUT_EVENT_TYPE_NAVIGATION: {
                    if (event.args_navigation.state) {
                        switch (event.args_navigation.key) {
                            case BSP_INPUT_NAVIGATION_KEY_ESC:
                            case BSP_INPUT_NAVIGATION_KEY_F1:
                            case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
                                menu_free(&menu);
                                return false;
                            case BSP_INPUT_NAVIGATION_KEY_F2:
                            case BSP_INPUT_NAVIGATION_KEY_START:
                                menu_wifi_scan(buffer, theme);
                                menu_free(&menu);
                                return true;
                                break;
                            case BSP_INPUT_NAVIGATION_KEY_F3:
                                add_manually(buffer, theme);
                                menu_free(&menu);
                                return true;
                                break;
                            case BSP_INPUT_NAVIGATION_KEY_F4:
                            case BSP_INPUT_NAVIGATION_KEY_HOME: {
                                uint8_t index  = (uint32_t)menu_get_callback_args(&menu, menu_get_position(&menu));
                                prev_connected = connected;
                                connected      = update_connected(index);
                                if (!connected) {
                                    wifi_settings_t settings = {0};
                                    if (wifi_settings_get(index, &settings) == ESP_OK) {
                                        snprintf(message_buffer, sizeof(message_buffer),
                                                 "Connecting to WiFi network %s...", settings.ssid);
                                        busy_dialog(get_icon(ICON_WIFI), "WiFi", message_buffer, true);
                                        if (wifi_connection_connect(index, 1) == ESP_OK) {
                                            if (wifi_connection_await(1000)) {
                                                message_dialog(get_icon(ICON_WIFI), "WiFi", "Connected successfully",
                                                               "OK");
                                            } else {
                                                message_dialog(get_icon(ICON_ERROR), "WiFi",
                                                               "Failed to connect to network", "OK");
                                            }
                                        }
                                    } else {
                                        message_dialog(get_icon(ICON_ERROR), "WiFi",
                                                       "Please create or scan for a network first", "OK");
                                    }
                                } else {
                                    wifi_connection_disconnect();
                                    message_dialog(get_icon(ICON_WIFI), "WiFi", "Disconnected from WiFi network", "OK");
                                }
                                menu_free(&menu);
                                return true;
                                break;
                            }
                            case BSP_INPUT_NAVIGATION_KEY_F5:
                            case BSP_INPUT_NAVIGATION_KEY_SELECT: {
                                uint8_t index = (uint32_t)menu_get_callback_args(&menu, menu_get_position(&menu));
                                wifi_settings_t settings = {0};
                                if (wifi_settings_get(index, &settings) == ESP_OK) {
                                    snprintf(message_buffer, sizeof(message_buffer),
                                             "Do you really want to delete WiFi network %s?", settings.ssid);
                                } else {
                                    snprintf(message_buffer, sizeof(message_buffer),
                                             "Do you really want to delete this network?");
                                }
                                message_dialog_return_type_t msg_ret =
                                    adv_dialog_yes_no(get_icon(ICON_HELP), "Delete network", message_buffer);
                                if (msg_ret == MSG_DIALOG_RETURN_OK) {
                                    wifi_settings_erase(index);
                                }
                                menu_free(&menu);
                                return true;
                            }
                            case BSP_INPUT_NAVIGATION_KEY_F6:
                            case BSP_INPUT_NAVIGATION_KEY_MENU:
                                menu_wifi_info();
                                menu_free(&menu);
                                return true;
                            case BSP_INPUT_NAVIGATION_KEY_UP:
                                menu_navigate_previous(&menu);
                                render(buffer, theme, &menu, position, true, false, false, connected);
                                break;
                            case BSP_INPUT_NAVIGATION_KEY_DOWN:
                                menu_navigate_next(&menu);
                                render(buffer, theme, &menu, position, true, false, false, connected);
                                break;
                            case BSP_INPUT_NAVIGATION_KEY_RETURN:
                            case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
                            case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS: {
                                if (menu_find_item(&menu, 0) != NULL) {
                                    uint8_t index = (uint32_t)menu_get_callback_args(&menu, menu_get_position(&menu));
                                    menu_wifi_edit(buffer, theme, index, false, NULL, 0);
                                    render(buffer, theme, &menu, position, false, false, false, connected);
                                }
                                break;
                            }
                            default:
                                break;
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        } else {
            prev_connected = connected;
            uint8_t index  = (uint32_t)menu_get_callback_args(&menu, menu_get_position(&menu));
            connected      = update_connected(index);
            render(buffer, theme, &menu, position, (prev_connected != connected), true, false, connected);
        }
    }
}

void menu_settings_wifi(void) {
    while (_menu_wifi());
}
