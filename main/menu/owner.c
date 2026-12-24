#include "owner.h"
#include <stdbool.h>
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "freertos/idf_additions.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "menu/message_dialog.h"
#include "menu/textedit.h"
#include "nvs_settings.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"

typedef enum {
    SETTING_NONE,
    SETTING_NICKNAME,
    SETTING_BIRTHDAY_DAY,
    SETTING_BIRTHDAY_MONTH,
} menu_setting_t;

#define NICKNAME_SIZE 129

// The nickname field committed (Return, leaving the row or the screen, or the on-screen keyboard)
static void save_nickname(pgui_elem_t* field, char const* text) {
    (void)field;
    nvs_settings_set_owner_nickname(text);
}

const char* month_to_string(int month) {
    switch (month) {
        case 1:
            return "January";
        case 2:
            return "February";
        case 3:
            return "March";
        case 4:
            return "April";
        case 5:
            return "May";
        case 6:
            return "June";
        case 7:
            return "July";
        case 8:
            return "August";
        case 9:
            return "September";
        case 10:
            return "October";
        case 11:
            return "November";
        case 12:
            return "December";
        default:
            return "Unknown";
    }
}

int month_to_days(int month) {
    if (month == 1 || month == 3 || month == 5 || month == 7 || month == 8 || month == 10 || month == 12) {
        return 31;
    }
    if (month == 2) {
        return 29;
    }
    return 30;
}

static void edit_birthday_day(bool increase) {
    uint8_t day = 0;
    nvs_settings_get_owner_birthday_day(&day, 1);
    uint8_t month = 0;
    nvs_settings_get_owner_birthday_month(&month, 1);
    if (day > 1 && !increase) {
        day -= 1;
    } else if (day < month_to_days(month) && increase) {
        day += 1;
    }
    nvs_settings_set_owner_birthday_day(day);
}

static void edit_birthday_month(bool increase) {
    uint8_t month = 0;
    nvs_settings_get_owner_birthday_month(&month, 1);
    if (month > 1 && !increase) {
        month -= 1;
    } else if (month < 12 && increase) {
        month += 1;
    }
    nvs_settings_set_owner_birthday_month(month);

    uint8_t day = 0;
    nvs_settings_get_owner_birthday_day(&day, 1);
    if (day > month_to_days(month)) {
        day = month_to_days(month);
        nvs_settings_set_owner_birthday_day(day);
    }
}

// The stored birthday; read again every refresh and after every change. The nickname field keeps its own text.
static void update_values(pgui_elem_t* list) {
    uint8_t birthday_day = 1;
    nvs_settings_get_owner_birthday_day(&birthday_day, 1);
    uint8_t birthday_month = 1;
    nvs_settings_get_owner_birthday_month(&birthday_month, 1);

    size_t position_index = 1;
    char   value_buffer[16];
    snprintf(value_buffer, sizeof(value_buffer), "%u", birthday_day);
    gui_item_set_value(pgui_child_get(list, position_index++), value_buffer);
    gui_item_set_value(pgui_child_get(list, position_index++), month_to_string(birthday_month));
}

static menu_setting_t selected_setting(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    return item != NULL ? (menu_setting_t)pgui_get_userdata(item) : SETTING_NONE;
}

#if !defined(GAMEPAD_UI)
static gui_element_icontext_t footer_edit_text[]   = {{NULL, "↑ / ↓ | ⏎ Edit"}};
static gui_element_icontext_t footer_edit_values[] = {{NULL, "↑ / ↓ | ← / → Edit"}};
#endif
static gui_element_icontext_t footer_edit_inline[] = {{NULL, "Type to edit | ⏎ Save | Esc Undo"}};

// The footer hint depends on the selected row, and for the nickname on how it's edited
static void choose_footer(gui_screen_t* screen, bool full) {
    (void)full;
    bool nickname = selected_setting(screen->root) == SETTING_NICKNAME;
    if (nickname && gui_text_field_get_inline()) {
        screen->footer_right = footer_edit_inline;
        return;
    }
#if !defined(GAMEPAD_UI)
    screen->footer_right = nickname ? footer_edit_text : footer_edit_values;
#else
    screen->footer_right = screen->user_ctx;  // A Edit
#endif
}

// Return / A on the birthday rows (the nickname field handles its own): on gamepads A steps the day and month up
static void on_accept(pgui_elem_t* list) {
    switch (selected_setting(list)) {
        case SETTING_BIRTHDAY_DAY:
#if defined(GAMEPAD_UI)
            edit_birthday_day(true);
#endif
            break;
        case SETTING_BIRTHDAY_MONTH:
#if defined(GAMEPAD_UI)
            edit_birthday_month(true);
#endif
            break;
        default:
            break;
    }
    update_values(list);
}

// Left/Right change the day or month; Up/Down redraw everything (the footer changes). As before.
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
        case BSP_INPUT_NAVIGATION_KEY_RIGHT: {
            bool increase = event->args_navigation.key == BSP_INPUT_NAVIGATION_KEY_RIGHT;
            switch (selected_setting(screen->root)) {
                case SETTING_NICKNAME:
                    return GUI_SCREEN_INPUT_PASS;  // The field moves its cursor
                case SETTING_BIRTHDAY_DAY:
                    edit_birthday_day(increase);
                    break;
                case SETTING_BIRTHDAY_MONTH:
                    edit_birthday_month(increase);
                    break;
                default:
                    break;
            }
            update_values(screen->root);
            return GUI_SCREEN_INPUT_REDRAW;
        }
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
}

static void on_refresh(gui_screen_t* screen) {
    update_values(screen->root);
}

void menu_settings_owner(void) {
    char nickname[NICKNAME_SIZE] = {0};
    nvs_settings_get_owner_nickname(nickname, sizeof(nickname), "John Doe");

    pgui_elem_t* list     = gui_list_new();
    pgui_elem_t* field    = gui_text_field_new("Nickname", "Nickname", nickname, NICKNAME_SIZE - 1, save_nickname);
    pgui_elem_t* day      = gui_list_item_new("Birthday day", NULL);
    pgui_elem_t* month    = gui_list_item_new("Birthday month", NULL);
    if (list == NULL || field == NULL || day == NULL || month == NULL) {
        pgui_delete(field);
        pgui_delete(day);
        pgui_delete(month);
        pgui_delete(list);
        return;
    }
    pgui_set_userdata(field, (void*)SETTING_NICKNAME);
    pgui_set_userdata(day, (void*)SETTING_BIRTHDAY_DAY);
    pgui_set_userdata(month, (void*)SETTING_BIRTHDAY_MONTH);
    gui_item_set_value(day, "");
    gui_item_set_value(month, "");
    pgui_child_append(list, field);
    pgui_child_append(list, day);
    pgui_child_append(list, month);
    pgui_set_callback(list, on_accept);
    update_values(list);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Edit"}};
#else
    gui_element_icontext_t  footer_left[] = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
    gui_element_icontext_t* footer_right  = footer_edit_text;
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_BADGE), "Owner"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = 1,
        .on_input           = on_input,
        .on_refresh         = on_refresh,
        .on_before_draw     = choose_footer,
#if defined(GAMEPAD_UI)
        .user_ctx           = footer_right,
#endif
    };
    gui_screen_run(&screen);
    pgui_delete_recursive(list);
}
