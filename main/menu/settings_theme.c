#include <stdbool.h>
#include "common/display.h"
#include "common/theme.h"
#include "device_information.h"
#include "gui_elements.h"
#include "gui_menu.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "nvs_settings.h"
#include "pax_types.h"

// The themes, each a row with a radio mark on the current one
static void update_marks(pgui_elem_t* list) {
    theme_setting_t theme = THEME_BLACK;
    nvs_settings_get_theme(&theme);
    int count = 0;
    while (pgui_child_get(list, count) != NULL) {
        count++;
    }
    if ((int)theme > count) {
        theme = THEME_BLACK;
        nvs_settings_set_theme(theme);
    }
    for (ptrdiff_t i = 0; pgui_child_get(list, i) != NULL; i++) {
        pgui_elem_t* item = pgui_child_get(list, i);
        gui_item_set_check(item, GUI_CHECK_RADIO, (theme_setting_t)pgui_get_userdata(item) == theme);
    }
}

static void on_accept(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item == NULL) {
        return;
    }
    nvs_settings_set_theme((theme_setting_t)pgui_get_userdata(item));
    update_marks(list);
    theme_initialize();
    unload_icons();
    load_icons(get_theme()->palette.color_foreground);
}

static void add_theme(pgui_elem_t* list, char const* label, theme_setting_t theme) {
    pgui_elem_t* item = gui_list_item_new(label, NULL);
    if (item != NULL) {
        pgui_set_userdata(item, (void*)theme);
        pgui_child_append(list, item);
    }
}

void menu_settings_theme(void) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return;
    }
    add_theme(list, "Light", THEME_BLACK);
    add_theme(list, "Dark", THEME_WHITE);
    add_theme(list, "Red", THEME_RED);
    add_theme(list, "Blue", THEME_BLUE);
    add_theme(list, "Purple", THEME_PURPLE);
    add_theme(list, "Orange", THEME_ORANGE);
    add_theme(list, "Green", THEME_GREEN);
    add_theme(list, "Yellow", THEME_YELLOW);

    device_identity_t device_identity = {0};
    read_device_identity(&device_identity);
    if (device_identity.color == DEVICE_VARIANT_COLOR_COMMODORE) {
        add_theme(list, "Commodore blue", THEME_C_BLUE);
        add_theme(list, "Commodore red", THEME_C_RED);
    }

    update_marks(list);
    gui_container_select(list, 0);
    pgui_set_callback(list, on_accept);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Select"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, "↑ / ↓ | ⏎ Select"}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_COLORS), "Theme"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
    };
    gui_screen_run(&screen);
    pgui_delete_recursive(list);
}
