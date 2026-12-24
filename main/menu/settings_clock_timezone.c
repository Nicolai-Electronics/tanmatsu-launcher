#include <string.h>
#include "bsp/input.h"
#include "common/display.h"
#include "esp_log.h"
#include "freertos/idf_additions.h"
#include "gui_element_footer.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "menu/message_dialog.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"
#include "timezone.h"
// #include "shapes/pax_misc.h"

static const char* TAG = "timezone settings";

static void populate_menu_from_timezones(menu_t* menu) {
    char current_timezone[TIMEZONE_NAME_LEN] = {0};
    timezone_nvs_get("system", "timezone", (char*)current_timezone, sizeof(current_timezone));
    const timezone_t* current_timezone_ptr = NULL;
    timezone_get_name((char*)current_timezone, &current_timezone_ptr);

    for (uint32_t i = 0; i < timezone_get_amount(); i++) {
        const timezone_t* timezone = timezone_get_index(i);
        const char*       name     = timezone->name;
        menu_insert_item(menu, name, NULL, (void*)i, -1);
        if (current_timezone_ptr == timezone) {
            menu_set_position(menu, i);
        }
    }
}

static void set_timezone(uint32_t index) {
    const timezone_t* timezone = timezone_get_index(index);
    if (timezone == NULL) {
        ESP_LOGE(TAG, "Failed to find timezone");
        return;
    }

    timezone_nvs_set("system", "timezone", timezone->name);
    timezone_nvs_set_tzstring("system", "tz", timezone->tz);
    timezone_apply_timezone(timezone);
}

// Return / A: set the selected timezone and leave
static void on_accept(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item != NULL) {
        set_timezone((uint32_t)pgui_get_userdata(item));
    }
    gui_screen_exit(pgui_get_userdata(list), 0);
}

// Left/Right jump five timezones
static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION) {
        return GUI_SCREEN_INPUT_PASS;
    }
    int steps = 0;
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_LEFT:
            steps = -5;
            break;
        case BSP_INPUT_NAVIGATION_KEY_RIGHT:
            steps = 5;
            break;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
    if (event->args_navigation.state) {
        gui_container_move(screen->root, steps);
    }
    return GUI_SCREEN_INPUT_HANDLED;
}

void menu_clock_timezone(pax_buf_t* buffer, gui_theme_t* theme) {
    (void)buffer;
    (void)theme;
    menu_t menu = {0};
    menu_initialize(&menu);
    populate_menu_from_timezones(&menu);
    pgui_elem_t* list = gui_menu_build(&menu, false);
    menu_free(&menu);
    if (list == NULL) {
        return;
    }

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Set"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, "↑ / ↓ | ⏎ Set timezone"}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_GLOBE_LOCATION), "Timezone"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
        .home_is_back       = true,
        .on_input           = on_input,
    };
    pgui_set_userdata(list, &screen);
    pgui_set_callback(list, on_accept);
    gui_screen_run(&screen);
    pgui_delete_recursive(list);
}
