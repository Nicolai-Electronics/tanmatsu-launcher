#include "settings_lora.h"
#include <stdbool.h>
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "device_settings.h"
#include "esp_log.h"
#include "freertos/idf_additions.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "lora.h"
#include "lora_settings_handler.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "menu/screen_run.h"
#include "nvs_settings.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"

static const char TAG[] = "LoRa settings menu";

extern lora_handle_t lora_handle;

typedef enum {
    SETTING_NONE,
    SETTING_FREQUENCY,
    SETTING_SPREADING_FACTOR,
    SETTING_BANDWIDTH,
    SETTING_CODING_RATE,
    SETTING_POWER,
    SETTING_OFFSET,
    SETTING_AUTOMATIC_OFFSET,
    SETTING_LOW_DATA_RATE_OPTIMIZATION,
} menu_setting_t;

#define NUMBER_SIZE 16

static gui_element_icontext_t footer_edit_inline[] = {{NULL, "Type to edit | ⏎ Save | Esc Undo"}};
#if defined(GAMEPAD_UI)
static gui_element_icontext_t footer_edit_text[]   = {{NULL, MCH2022_SYM_A " Edit"}};
static gui_element_icontext_t footer_edit_values[] = {{NULL, MCH2022_SYM_A " Edit"}};
static gui_element_icontext_t footer_toggle[]      = {{NULL, MCH2022_SYM_A " Toggle"}};
#else
static gui_element_icontext_t footer_edit_text[]   = {{NULL, "↑ / ↓ | ⏎ Edit"}};
static gui_element_icontext_t footer_edit_values[] = {{NULL, "↑ / ↓ | ← / → Edit"}};
static gui_element_icontext_t footer_toggle[]      = {{NULL, "↑ / ↓ | ⏎ Toggle"}};
#endif

static bool is_toggle(menu_setting_t setting) {
    return setting == SETTING_AUTOMATIC_OFFSET || setting == SETTING_LOW_DATA_RATE_OPTIMIZATION;
}

static menu_setting_t selected_setting(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    return item != NULL ? (menu_setting_t)pgui_get_userdata(item) : SETTING_NONE;
}

static pgui_elem_t* find_row(pgui_elem_t* list, menu_setting_t setting) {
    for (ptrdiff_t i = 0; pgui_child_get(list, i) != NULL; i++) {
        pgui_elem_t* item = pgui_child_get(list, i);
        if ((menu_setting_t)pgui_get_userdata(item) == setting) {
            return item;
        }
    }
    return NULL;
}

// The stored values; read again every refresh and after every change. The frequency and offset fields show them
// formatted while they're not edited in place; their text (in Hz) is set when the screen opens and after a commit.
static void update_values(pgui_elem_t* list) {
    uint32_t frequency = 0;
    device_settings_get_lora_frequency(&frequency);
    uint8_t spreading_factor = 0;
    nvs_settings_get_lora_spreading_factor(&spreading_factor);
    uint16_t bandwidth = 0;
    nvs_settings_get_lora_bandwidth(&bandwidth);
    float bandwidth_float = bandwidth;
    if (bandwidth == 7) bandwidth_float = 7.8;
    if (bandwidth == 10) bandwidth_float = 10.4;
    if (bandwidth == 15) bandwidth_float = 15.6;
    if (bandwidth == 20) bandwidth_float = 20.8;
    if (bandwidth == 31) bandwidth_float = 31.25;
    if (bandwidth == 41) bandwidth_float = 41.7;
    if (bandwidth == 62) bandwidth_float = 62.5;
    uint8_t coding_rate = 0;
    nvs_settings_get_lora_coding_rate(&coding_rate);
    uint8_t power = 0;
    nvs_settings_get_lora_power(&power);
    int32_t offset = 0;
    nvs_settings_get_lora_offset(&offset);
    bool automatic_offset = false;
    nvs_settings_get_lora_automatic_offset(&automatic_offset);
    bool low_data_rate_optimization = false;
    nvs_settings_get_lora_low_data_rate_optimization(&low_data_rate_optimization);

    char value_buffer[16];
    snprintf(value_buffer, sizeof(value_buffer), "%3.3f MHz", (float)(frequency) / 1000000.0);
    gui_item_set_value(find_row(list, SETTING_FREQUENCY), value_buffer);
    snprintf(value_buffer, sizeof(value_buffer), "%u", spreading_factor);
    gui_item_set_value(find_row(list, SETTING_SPREADING_FACTOR), value_buffer);
    snprintf(value_buffer, sizeof(value_buffer), "%.1f kHz", bandwidth_float);
    gui_item_set_value(find_row(list, SETTING_BANDWIDTH), value_buffer);
    snprintf(value_buffer, sizeof(value_buffer), "%u", coding_rate);
    gui_item_set_value(find_row(list, SETTING_CODING_RATE), value_buffer);
    snprintf(value_buffer, sizeof(value_buffer), "%u dBm", power);
    gui_item_set_value(find_row(list, SETTING_POWER), value_buffer);
    gui_item_set_check(find_row(list, SETTING_LOW_DATA_RATE_OPTIMIZATION), GUI_CHECK_BOX, low_data_rate_optimization);
    gui_item_set_check(find_row(list, SETTING_AUTOMATIC_OFFSET), GUI_CHECK_BOX, automatic_offset);
    snprintf(value_buffer, sizeof(value_buffer), "%" PRId32 " Hz", offset);
    gui_item_set_value(find_row(list, SETTING_OFFSET), value_buffer);
}

// The text of the frequency and offset fields: the stored values in Hz
static void update_fields(pgui_elem_t* list) {
    char     temp[NUMBER_SIZE];
    uint32_t frequency = 0;
    device_settings_get_lora_frequency(&frequency);
    snprintf(temp, sizeof(temp), "%" PRIu32, frequency);
    gui_text_field_set_text(find_row(list, SETTING_FREQUENCY), temp);
    int32_t offset = 0;
    nvs_settings_get_lora_offset(&offset);
    snprintf(temp, sizeof(temp), "%" PRId32, offset);
    gui_text_field_set_text(find_row(list, SETTING_OFFSET), temp);
}

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static bool is_digit_or_minus(char c) {
    return is_digit(c) || c == '-';
}

static void save_frequency(pgui_elem_t* field, char const* text) {
    uint32_t new_frequency = strtoul(text, NULL, 10);
    if (new_frequency >= 1) {
        nvs_settings_set_lora_frequency(new_frequency);
    }
    pgui_elem_t* list = gui_item_get_container(field);
    update_fields(list);  // Back to the stored value if it was not accepted, and normalized
    update_values(list);
}

static void save_offset(pgui_elem_t* field, char const* text) {
    nvs_settings_set_lora_offset(strtol(text, NULL, 10));
    pgui_elem_t* list = gui_item_get_container(field);
    update_fields(list);
    update_values(list);
}

static void edit_updown(menu_setting_t setting, bool up) {
    switch (setting) {
        case SETTING_FREQUENCY:
            break;
        case SETTING_SPREADING_FACTOR: {
            uint8_t spreading_factor = 0;
            nvs_settings_get_lora_spreading_factor(&spreading_factor);
            spreading_factor += up ? 1 : -1;
            if (spreading_factor < 7) spreading_factor = 7;
            if (spreading_factor > 12) spreading_factor = 12;
            nvs_settings_set_lora_spreading_factor(spreading_factor);
            break;
        }
        case SETTING_BANDWIDTH: {
            uint16_t bandwidth = 0;
            nvs_settings_get_lora_bandwidth(&bandwidth);
            switch (bandwidth) {
                case 7:
                    bandwidth = up ? 10 : 7;
                    break;
                case 10:
                    bandwidth = up ? 15 : 7;
                    break;
                case 15:
                    bandwidth = up ? 20 : 10;
                    break;
                case 20:
                    bandwidth = up ? 31 : 15;
                    break;
                case 31:
                    bandwidth = up ? 41 : 20;
                    break;
                case 41:
                    bandwidth = up ? 62 : 31;
                    break;
                case 62:
                    bandwidth = up ? 125 : 41;
                    break;
                case 125:
                    bandwidth = up ? 250 : 62;
                    break;
                case 250:
                    bandwidth = up ? 500 : 125;
                    break;
                case 500:
                    bandwidth = up ? 500 : 250;
                    break;
                default:
                    bandwidth = 125;
            }
            nvs_settings_set_lora_bandwidth(bandwidth);
            break;
        }
        case SETTING_CODING_RATE: {
            uint8_t coding_rate = 0;
            nvs_settings_get_lora_coding_rate(&coding_rate);
            coding_rate += up ? 1 : -1;
            if (coding_rate < 5) coding_rate = 5;
            if (coding_rate > 8) coding_rate = 8;
            nvs_settings_set_lora_coding_rate(coding_rate);
            break;
        }
        case SETTING_POWER: {
            uint8_t power = 0;
            nvs_settings_get_lora_power(&power);
            if (power > 0 && !up) power -= 1;
            if (up) {
                power++;
                if (power > 22) power = 22;
            }
            nvs_settings_set_lora_power(power);
            break;
        }
        case SETTING_OFFSET:
            break;
        case SETTING_AUTOMATIC_OFFSET: {
            bool automatic_offset = false;
            nvs_settings_get_lora_automatic_offset(&automatic_offset);
            nvs_settings_set_lora_automatic_offset(!automatic_offset);
            break;
        }
        case SETTING_LOW_DATA_RATE_OPTIMIZATION: {
            bool low_data_rate_optimization = false;
            nvs_settings_get_lora_low_data_rate_optimization(&low_data_rate_optimization);
            nvs_settings_set_lora_low_data_rate_optimization(!low_data_rate_optimization);
            break;
        }
        default:
            break;
    }
}

static void apply(void) {
    esp_err_t res = lora_set_mode(&lora_handle, LORA_PROTOCOL_MODE_STANDBY_RC);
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
}

// The footer hint depends on the selected row, and for the text fields on how they're edited
static void choose_footer(gui_screen_t* screen, bool full) {
    (void)full;
    bool text = gui_text_field_selected(screen->root) != NULL;
    if (text && gui_text_field_get_inline()) {
        screen->footer_right = footer_edit_inline;
    } else if (text) {
        screen->footer_right = footer_edit_text;
    } else {
        screen->footer_right = is_toggle(selected_setting(screen->root)) ? footer_toggle : footer_edit_values;
    }
}

// Accept on a checkbox row toggles it (Left/Right do too); the text fields handle their own
static void on_accept(pgui_elem_t* list) {
    menu_setting_t setting = selected_setting(list);
    if (is_toggle(setting)) {
        edit_updown(setting, true);
        update_values(list);
    }
}

// Left/Right change the selected value (the text fields move their cursor); Up/Down redraw everything, as before
static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_UP:
        case BSP_INPUT_NAVIGATION_KEY_DOWN:
            gui_screen_request_redraw(screen);
            return GUI_SCREEN_INPUT_PASS;
        case BSP_INPUT_NAVIGATION_KEY_LEFT:
        case BSP_INPUT_NAVIGATION_KEY_RIGHT:
            if (gui_text_field_selected(screen->root) != NULL) {
                return GUI_SCREEN_INPUT_PASS;
            }
            edit_updown(selected_setting(screen->root), event->args_navigation.key == BSP_INPUT_NAVIGATION_KEY_RIGHT);
            update_values(screen->root);
            return GUI_SCREEN_INPUT_REDRAW;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
}

static void on_refresh(gui_screen_t* screen) {
    update_values(screen->root);
}

static void add_row(pgui_elem_t* list, char const* label, menu_setting_t setting) {
    pgui_elem_t* item = gui_list_item_new(label, NULL);
    if (item != NULL) {
        pgui_set_userdata(item, (void*)setting);
        gui_item_set_value(item, "");
        pgui_child_append(list, item);
    }
}

static void add_field(pgui_elem_t* list, char const* label, char const* title, gui_text_field_commit_t save,
                      bool (*filter)(char c), menu_setting_t setting) {
    pgui_elem_t* field = gui_text_field_new(label, title, "", NUMBER_SIZE - 1, save);
    if (field != NULL) {
        pgui_set_userdata(field, (void*)setting);
        gui_text_field_set_filter(field, filter);
        pgui_child_append(list, field);
    }
}

void menu_settings_lora(void) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return;
    }
    add_field(list, "Frequency", "Frequency (Hz)", save_frequency, is_digit, SETTING_FREQUENCY);
    add_row(list, "Spreading factor", SETTING_SPREADING_FACTOR);
    add_row(list, "Bandwidth", SETTING_BANDWIDTH);
    add_row(list, "Coding rate", SETTING_CODING_RATE);
    add_row(list, "Transmit power", SETTING_POWER);
    add_row(list, "Low data rate optimization", SETTING_LOW_DATA_RATE_OPTIMIZATION);
    add_row(list, "Automatic frequency offset", SETTING_AUTOMATIC_OFFSET);
    add_field(list, "Manual frequency offset", "Offset (Hz)", save_offset, is_digit_or_minus, SETTING_OFFSET);
    update_fields(list);
    update_values(list);
    gui_container_select(list, 0);
    pgui_set_callback(list, on_accept);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[] = {{NULL, MCH2022_SYM_B " Back"}};
#else
    gui_element_icontext_t footer_left[] = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_WORKSPACES), "LoRa radio"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_edit_text,
        .footer_right_count = 1,
        .home_is_back       = true,
        .on_input           = on_input,
        .on_refresh         = on_refresh,
        .on_before_draw     = choose_footer,
    };
    gui_screen_run(&screen);  // Saves the field being edited when the screen is left
    pgui_delete_recursive(list);
    apply();                  // So the radio gets the new values, including that field
}
