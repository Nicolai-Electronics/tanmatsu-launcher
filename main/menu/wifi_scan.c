#include <string.h>
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_log.h"
#include "gui_element_footer.h"
#include "gui_elements.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "message_dialog.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"
#include "wifi.h"
#include "wifi_connection.h"
#include "wifi_edit.h"
#include "wifi_settings.h"
// #include "shapes/pax_misc.h"

static const char* TAG = "WiFi scan";

extern bool wifi_stack_get_initialized(void);
extern bool wifi_stack_get_version_mismatch(void);

static void wifi_scan_done_handler(void* handler_arg, esp_event_base_t base, int32_t id, void* event_data) {
}

static inline void wifi_desc_record(wifi_ap_record_t* record) {
    char* bssid_str = malloc(3 * 6);
    if (!bssid_str) return;
    snprintf(bssid_str, 3 * 6, "%02X:%02X:%02X:%02X:%02X:%02X", record->bssid[0], record->bssid[1], record->bssid[2],
             record->bssid[3], record->bssid[4], record->bssid[5]);

    char* phy_str = malloc(9);
    if (!phy_str) {
        free(bssid_str);
        return;
    }
    *phy_str = 0;
    if (record->phy_11b | record->phy_11g | record->phy_11n) {
        strcpy(phy_str, " 1");
    }
    if (record->phy_11b) {
        strcat(phy_str, "/b");
    }
    if (record->phy_11g) {
        strcat(phy_str, "/g");
    }
    if (record->phy_11n) {
        strcat(phy_str, "/n");
    }

    printf("AP %s %s rssi=%hhd%s\r\n", bssid_str, record->ssid, record->rssi, phy_str);
    free(bssid_str);
    free(phy_str);
}

static esp_err_t scan_for_networks(pax_buf_t* buffer, gui_theme_t* theme, wifi_ap_record_t** out_aps,
                                   uint16_t* out_aps_length) {
    if (wifi_stack_get_initialized()) {
        esp_err_t res;

        wifi_config_t wifi_config = {0};
        ESP_RETURN_ON_ERROR(esp_wifi_stop(), TAG, "Failed to stop WiFi");
        ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "Failed to set WiFi mode");
        ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &wifi_config), TAG, "Failed to set WiFi configuration");
        ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "Failed to start WiFi");

        esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, wifi_scan_done_handler, NULL);
        wifi_scan_config_t cfg = {
            .ssid      = NULL,
            .bssid     = NULL,
            .channel   = 0,
            .scan_type = WIFI_SCAN_TYPE_ACTIVE,
            .scan_time = {.active = {0, 0}},
        };
        res = esp_wifi_scan_start(&cfg, true);
        if (res != ESP_OK) {
            ESP_LOGE(TAG, "Failed to start scan");
            return res;
        }

        uint16_t num_ap = 0;
        res             = esp_wifi_scan_get_ap_num(&num_ap);
        if (res != ESP_OK) {
            ESP_LOGE(TAG, "Failed to get number of APs");
            return res;
        }

        printf("Found %u APs\r\n", num_ap);
        if (num_ap == 0) {
            message_dialog(get_icon(ICON_ERROR), HEADER_TITLE("No access points found", "No networks found"),
                           "No access points found, please scan again.", "OK");
            return ESP_OK;
        }

        wifi_ap_record_t* aps = malloc(sizeof(wifi_ap_record_t) * num_ap);
        if (!aps) {
            ESP_LOGE(TAG, "Out of memory (failed to allocate %zd bytes)", sizeof(wifi_ap_record_t) * num_ap);
            num_ap = 0;
            esp_wifi_scan_get_ap_records(&num_ap, NULL);
            return ESP_ERR_NO_MEM;
        }

        res = esp_wifi_scan_get_ap_records(&num_ap, aps);
        if (res != ESP_OK) {
            ESP_LOGE(TAG, "Failed to fetch AP records");
            free(aps);
            return res;
        }

        for (uint16_t i = 0; i < num_ap; i++) {
            wifi_desc_record(&aps[i]);
        }

        if (out_aps) {
            *out_aps        = aps;
            *out_aps_length = num_ap;
        } else {
            free(aps);
        }
    } else if (wifi_stack_get_version_mismatch()) {
        message_dialog(get_icon(ICON_ERROR), "WiFi firmware version mismatch",
                       "The WiFi firmware version is incompatible with this application.\n"
                       "Please update the ESP-HOSTED firmware on the WiFi coprocessor.",
                       "OK");
        return ESP_ERR_NOT_SUPPORTED;
    } else {
        message_dialog(get_icon(ICON_ERROR), HEADER_TITLE("WiFi stack not initialized", "WiFi not initialized"),
                       "The WiFi stack is not initialized. Please try again later.", "OK");
        return ESP_ERR_NOT_FOUND;
    }
    return ESP_OK;
}

#if defined(GAMEPAD_UI)
static gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
static gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Add"}};
#else
static gui_element_icontext_t footer_left[]  = {{NULL, "/"}, {NULL, "Back"}};
static gui_element_icontext_t footer_right[] = {{NULL, "↑ / ↓ | ⏎ Add network"}};
#endif

#define SCAN_RESULT_ADD_MANUALLY 1
#define SCAN_RESULT_STORED       2

typedef struct {
    pax_vec2_t position;
} scan_screen_t;

static void draw_status(pax_buf_t* buffer, gui_theme_t* theme, pax_vec2_t position, char const* text) {
    render_base_screen_statusbar(buffer, theme, true, true, true,
                                 ((gui_element_icontext_t[]){{get_icon(ICON_WIFI), "WiFi network scan"}}), 1,
                                 footer_left, sizeof(footer_left) / sizeof(footer_left[0]), footer_right,
                                 sizeof(footer_right) / sizeof(footer_right[0]));
    pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font,
                  theme->footer.text_font->default_size, position.x0, position.y0, text);
    display_blit_buffer(buffer);
}

static void on_draw(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    scan_screen_t* state = screen->user_ctx;
    if (full && pgui_child_get(screen->root, 0) == NULL) {
        gui_theme_t* theme = get_theme();
        pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font,
                      theme->footer.text_font->default_size, state->position.x0, state->position.y0,
                      "No WiFi networks found");
    }
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type == INPUT_EVENT_TYPE_NAVIGATION && event->args_navigation.state &&
        (event->args_navigation.key == BSP_INPUT_NAVIGATION_KEY_F2 ||
         event->args_navigation.key == BSP_INPUT_NAVIGATION_KEY_START)) {
        gui_screen_exit(screen, SCAN_RESULT_ADD_MANUALLY);
        return GUI_SCREEN_INPUT_HANDLED;
    }
    return GUI_SCREEN_INPUT_PASS;
}

// Return / A: add the selected network (the form starts with its name and security); leave once it's stored
static void on_accept(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item == NULL) {
        return;
    }
    gui_screen_t* screen = pgui_get_userdata(list);
    int           index  = wifi_settings_find_empty_slot();
    if (index >= 0) {
        wifi_ap_record_t* ap = pgui_get_userdata(item);
        if (menu_wifi_edit(display_get_buffer(), get_theme(), index, true, (char*)ap->ssid, ap->authmode)) {
            gui_screen_exit(screen, SCAN_RESULT_STORED);
        }
    } else {
        message_dialog(get_icon(ICON_ERROR), "Error", "No empty slot, can not add another network", "Go back");
    }
}

static void add_manually(pax_buf_t* buffer, gui_theme_t* theme) {
    int index = wifi_settings_find_empty_slot();
    if (index == -1) {
        message_dialog(get_icon(ICON_ERROR), "Error", "No empty slot, can not add another network", "Go back");
        return;
    }
    menu_wifi_edit(buffer, theme, index, true, "", 0);
}

void menu_wifi_scan(pax_buf_t* buffer, gui_theme_t* theme) {
#if !defined(GAMEPAD_UI)
    footer_left[0].icon = get_icon(ICON_ESC);
    footer_left[1].icon = get_icon(ICON_F1);
#endif
    scan_screen_t state = {.position = menu_calc_position(buffer, theme)};
    draw_status(buffer, theme, state.position, "Scanning for WiFi networks...");

    wifi_ap_record_t* aps     = NULL;
    uint16_t          num_aps = 0;
    esp_err_t         res     = scan_for_networks(buffer, theme, &aps, &num_aps);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "WiFi scan failed (%d)", res);
        if (res != ESP_ERR_NOT_FOUND) {
            message_dialog(get_icon(ICON_ERROR), "An error occurred", "Scanning for WiFi networks failed", "OK");
        }
        return;
    }

    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        free(aps);
        return;
    }
    // One row per network name (access points with the same name are one network)
    for (uint16_t i = 0; i < num_aps; i++) {
        wifi_ap_record_t* ap    = &aps[i];
        bool              found = false;
        for (ptrdiff_t row = 0; pgui_child_get(list, row) != NULL; row++) {
            if (strcmp(gui_item_get_label(pgui_child_get(list, row)), (char*)ap->ssid) == 0) {
                found = true;
                break;
            }
        }
        if (!found) {
            pgui_elem_t* item = gui_list_item_new((char*)ap->ssid, NULL);
            if (item != NULL) {
                pgui_set_userdata(item, ap);
                pgui_child_append(list, item);
            }
        }
    }
    if (pgui_child_get(list, 0) != NULL) {
        gui_container_select(list, 0);
    }

    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_WIFI), "WiFi network scan"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
        .home_is_back       = true,
        .on_input           = on_input,
        .on_draw            = on_draw,
        .user_ctx           = &state,
    };
    pgui_set_userdata(list, &screen);
    pgui_set_callback(list, on_accept);
    int result = gui_screen_run(&screen);
    pgui_delete_recursive(list);
    free(aps);

    if (result == SCAN_RESULT_ADD_MANUALLY) {
        add_manually(buffer, theme);
    }
}
