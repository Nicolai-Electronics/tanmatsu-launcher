#include "settings_repository.h"
#include <string.h>
#include "appfs_settings.h"
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "device_settings.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "message_dialog.h"
#include "nvs_settings.h"
#include "nvs_settings_helpers.h"
#include "pax_gfx.h"
#include "pax_types.h"

#define REPO_SERVER_MAX_LEN   128
#define REPO_BASE_URI_MAX_LEN 64

#define DEFAULT_REPO_SERVER   "https://apps.tanmatsu.cloud"
#define DEFAULT_REPO_BASE_URI "/v1"

typedef enum {
    ACTION_NONE,
    ACTION_SERVER,
    ACTION_BASE_URI,
    ACTION_AUTO_CLEANUP,
    ACTION_MISMATCH_REINSTALL,
    ACTION_DOWNLOAD_ICONS,
} menu_repo_settings_action_t;

static gui_element_icontext_t footer_edit_inline[] = {
    {NULL, FOOTER_TEXT("Type to edit | ⏎ Save | Esc Undo", "⏎ Save | Esc Undo")}};
#if defined(GAMEPAD_UI)
static gui_element_icontext_t footer_edit[] = {{NULL, MCH2022_SYM_A " Edit"}};
#else
static gui_element_icontext_t footer_edit[] = {{NULL, FOOTER_TEXT("↑ / ↓ | ⏎ Edit setting", "⏎ Edit setting")}};
#endif

static pgui_elem_t* find_row(pgui_elem_t* list, menu_repo_settings_action_t action) {
    for (ptrdiff_t i = 0; pgui_child_get(list, i) != NULL; i++) {
        pgui_elem_t* item = pgui_child_get(list, i);
        if ((menu_repo_settings_action_t)pgui_get_userdata(item) == action) {
            return item;
        }
    }
    return NULL;
}

// The toggles show the stored values; read again after every change
static void update_toggles(pgui_elem_t* list) {
    uint8_t auto_cleanup = 0;
    appfs_settings_get_auto_cleanup(&auto_cleanup);
    uint8_t mismatch_reinstall = 0;
    appfs_settings_get_mismatch_reinstall(&mismatch_reinstall);
    uint8_t download_icons = DEFAULT_REPO_DOWNLOAD_ICONS;
    nvs_settings_get_u8(NVS_KEY_REPO_DOWNLOAD_ICONS, DEFAULT_REPO_DOWNLOAD_ICONS, &download_icons);

    pgui_elem_t* row = find_row(list, ACTION_DOWNLOAD_ICONS);
    if (row != NULL) {
        gui_item_set_check(row, GUI_CHECK_BOX, download_icons);
    }
    gui_item_set_check(find_row(list, ACTION_AUTO_CLEANUP), GUI_CHECK_BOX, auto_cleanup);
    gui_item_set_check(find_row(list, ACTION_MISMATCH_REINSTALL), GUI_CHECK_BOX, mismatch_reinstall);
}

// The text fields show the stored values (after a reset)
static void update_fields(pgui_elem_t* list) {
    char server[REPO_SERVER_MAX_LEN]     = {0};
    char base_uri[REPO_BASE_URI_MAX_LEN] = {0};
    nvs_settings_get_repo_server(server, sizeof(server), DEFAULT_REPO_SERVER);
    nvs_settings_get_repo_base_uri(base_uri, sizeof(base_uri), DEFAULT_REPO_BASE_URI);
    gui_text_field_set_text(find_row(list, ACTION_SERVER), server);
    gui_text_field_set_text(find_row(list, ACTION_BASE_URI), base_uri);
}

static void save_server(pgui_elem_t* field, char const* text) {
    (void)field;
    nvs_settings_set_repo_server(text);
}

static void save_base_uri(pgui_elem_t* field, char const* text) {
    (void)field;
    nvs_settings_set_repo_base_uri(text);
}

static void reset_defaults(pgui_elem_t* list) {
    nvs_settings_set_repo_server(DEFAULT_REPO_SERVER);
    nvs_settings_set_repo_base_uri(DEFAULT_REPO_BASE_URI);
    appfs_settings_set_auto_cleanup(DEFAULT_APPFS_AUTO_CLEANUP);
    appfs_settings_set_mismatch_reinstall(DEFAULT_APPFS_MISMATCH_REINSTALL);
    nvs_settings_set_u8(NVS_KEY_REPO_DOWNLOAD_ICONS, DEFAULT_REPO_DOWNLOAD_ICONS);
    update_fields(list);
    update_toggles(list);
}

// Return / A on a toggle row (the text fields handle their own)
static void on_accept(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item == NULL) {
        return;
    }
    switch ((menu_repo_settings_action_t)pgui_get_userdata(item)) {
        case ACTION_AUTO_CLEANUP: {
            uint8_t current = 0;
            appfs_settings_get_auto_cleanup(&current);
            appfs_settings_set_auto_cleanup(current ? 0 : 1);
            break;
        }
        case ACTION_MISMATCH_REINSTALL: {
            uint8_t current = 0;
            appfs_settings_get_mismatch_reinstall(&current);
            appfs_settings_set_mismatch_reinstall(current ? 0 : 1);
            break;
        }
        case ACTION_DOWNLOAD_ICONS: {
            uint8_t current = DEFAULT_REPO_DOWNLOAD_ICONS;
            nvs_settings_get_u8(NVS_KEY_REPO_DOWNLOAD_ICONS, DEFAULT_REPO_DOWNLOAD_ICONS, &current);
            nvs_settings_set_u8(NVS_KEY_REPO_DOWNLOAD_ICONS, current ? 0 : 1);
            break;
        }
        default:
            break;
    }
    update_toggles(list);
}

// F4 / Start: reset defaults
static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_F4:
        case BSP_INPUT_NAVIGATION_KEY_START:
            reset_defaults(screen->root);
            return GUI_SCREEN_INPUT_REDRAW;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
}

// The footer hint depends on the selected row: a text field edited in place has its own
static void choose_footer(gui_screen_t* screen, bool full) {
    (void)full;
    bool text = gui_text_field_selected(screen->root) != NULL;
    screen->footer_right = text && gui_text_field_get_inline() ? footer_edit_inline : footer_edit;
}

static void add_toggle(pgui_elem_t* list, char const* label, menu_repo_settings_action_t action) {
    pgui_elem_t* item = gui_list_item_new(label, NULL);
    if (item != NULL) {
        pgui_set_userdata(item, (void*)action);
        gui_item_set_value(item, "");
        pgui_child_append(list, item);
    }
}

static void add_field(pgui_elem_t* list, char const* label, size_t size, gui_text_field_commit_t save,
                      menu_repo_settings_action_t action) {
    pgui_elem_t* field = gui_text_field_new(label, label, "", size - 1, save);
    if (field != NULL) {
        pgui_set_userdata(field, (void*)action);
        pgui_child_append(list, field);
    }
}

void menu_settings_repository(void) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return;
    }
    add_field(list, "Server", REPO_SERVER_MAX_LEN, save_server, ACTION_SERVER);
    add_field(list, "Base URI", REPO_BASE_URI_MAX_LEN, save_base_uri, ACTION_BASE_URI);
#if !defined(CONFIG_BSP_TARGET_MCH2022)
    add_toggle(list, "Download icons", ACTION_DOWNLOAD_ICONS);
#endif
    add_toggle(list, "Auto-cleanup AppFS", ACTION_AUTO_CLEANUP);
    add_toggle(list, "On AppFS mismatch auto-reinstall", ACTION_MISMATCH_REINSTALL);
    update_fields(list);
    update_toggles(list);
    gui_container_select(list, 0);
    pgui_set_callback(list, on_accept);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[] = {{NULL, MCH2022_SYM_B " Back"}, {NULL, MCH2022_SYM_START " Reset"}};
#else
    gui_element_icontext_t footer_left[] = {{get_icon(ICON_ESC), "/"},
                                            {get_icon(ICON_F1), "Back"},
                                            {get_icon(ICON_F4), FOOTER_TEXT("Reset defaults", "Reset")}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_STOREFRONT), "Repository settings"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_edit,
        .footer_right_count = 1,
        .home_is_back       = true,
        .on_input           = on_input,
        .on_before_draw     = choose_footer,
    };
    gui_screen_run(&screen);
    pgui_delete_recursive(list);
}
