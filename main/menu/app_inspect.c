
#include "app_inspect.h"
#include <string.h>
#include "app_favorite.h"
#include "app_management.h"
#include "app_metadata_parser.h"
#include "appfs.h"
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "gui_element_icontext.h"
#include "gui_elements.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/apps.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "menu/screen_run.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "pax_types.h"

#if defined(GAMEPAD_UI)
#define FOOTER_LEFT_CACHE                                                                                    \
    ((gui_element_icontext_t[]){                                                                             \
        {NULL, MCH2022_SYM_B " Back"}, {NULL, MCH2022_SYM_START " Cache"}, {NULL, MCH2022_SYM_A " Start"}}), \
        3
#define FOOTER_LEFT_UNCACHE                                                                                    \
    ((gui_element_icontext_t[]){                                                                               \
        {NULL, MCH2022_SYM_B " Back"}, {NULL, MCH2022_SYM_START " Uncache"}, {NULL, MCH2022_SYM_A " Start"}}), \
        3
#define FOOTER_LEFT_PLAIN ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_B " Back"}, {NULL, MCH2022_SYM_A " Start"}}), 2
#define FOOTER_LEFT_CACHE_MOVE   FOOTER_LEFT_CACHE
#define FOOTER_LEFT_UNCACHE_MOVE FOOTER_LEFT_UNCACHE
#else
#define FOOTER_LEFT_CACHE_MOVE                                                           \
    ((gui_element_icontext_t[]){FOOTER_ESC_ITEM,                                         \
                                {get_icon(ICON_F1), "Back"},                             \
                                {get_icon(ICON_F2), "Start"},                            \
                                {get_icon(ICON_F3), "Move"},                             \
                                {get_icon(ICON_F4), "Cache"},                            \
                                {get_icon(ICON_F5), FOOTER_TEXT("Delete App", "Del")}}), \
        6
#define FOOTER_LEFT_UNCACHE_MOVE                                                         \
    ((gui_element_icontext_t[]){FOOTER_ESC_ITEM,                                         \
                                {get_icon(ICON_F1), "Back"},                             \
                                {get_icon(ICON_F2), "Start"},                            \
                                {get_icon(ICON_F3), "Move"},                             \
                                {get_icon(ICON_F4), "Uncache"},                          \
                                {get_icon(ICON_F5), FOOTER_TEXT("Delete App", "Del")}}), \
        6
#define FOOTER_LEFT_CACHE                                                                \
    ((gui_element_icontext_t[]){FOOTER_ESC_ITEM,                                         \
                                {get_icon(ICON_F1), "Back"},                             \
                                {get_icon(ICON_F2), "Start"},                            \
                                {get_icon(ICON_F4), "Cache"},                            \
                                {get_icon(ICON_F5), FOOTER_TEXT("Delete App", "Del")}}), \
        5
#define FOOTER_LEFT_UNCACHE                                                              \
    ((gui_element_icontext_t[]){FOOTER_ESC_ITEM,                                         \
                                {get_icon(ICON_F1), "Back"},                             \
                                {get_icon(ICON_F2), "Start"},                            \
                                {get_icon(ICON_F4), "Uncache"},                          \
                                {get_icon(ICON_F5), FOOTER_TEXT("Delete App", "Del")}}), \
        5
#define FOOTER_LEFT_PLAIN                                                                \
    ((gui_element_icontext_t[]){FOOTER_ESC_ITEM,                                         \
                                {get_icon(ICON_F1), "Back"},                             \
                                {get_icon(ICON_F2), "Start"},                            \
                                {get_icon(ICON_F5), FOOTER_TEXT("Delete App", "Del")}}), \
        4
#endif
#define TEXT_FONT    pax_font_sky_mono
#define TEXT_SIZE    18

static bool app_is_on_sd(app_t* app) {
    return app->path != NULL && strncmp(app->path, "/sd", 3) == 0;
}

static bool app_is_on_internal(app_t* app) {
    return app->path != NULL && strncmp(app->path, "/int", 4) == 0;
}

static bool app_has_install_dir(app_t* app) {
    return app_is_on_sd(app) || app_is_on_internal(app);
}

static bool check_move_possible(app_t* app) {
    if (!app_has_install_dir(app)) {
        return false;
    }
    app_mgmt_location_t from = app_is_on_sd(app) ? APP_MGMT_LOCATION_SD : APP_MGMT_LOCATION_INTERNAL;
    app_mgmt_location_t to   = app_is_on_sd(app) ? APP_MGMT_LOCATION_INTERNAL : APP_MGMT_LOCATION_SD;
    return app_mgmt_can_move(app->slug, from, to);
}

#define INSPECT_RESULT_CHANGED 1  // The app was moved, (un)cached or deleted: the list of apps must be read again

typedef struct {
    app_t*     app;
    pax_vec2_t position;
} inspect_screen_t;

static void fill_lines(pgui_elem_t* text, app_t* app) {
    if (app->name) {
        gui_text_add_line(text, "Name: %s", app->name);
    }
    if (app->description) {
        gui_text_add_line(text, "Description: %s", app->description);
    }
    if (app->author) {
        gui_text_add_line(text, "Author: %s", app->author);
    }
    if (app->version) {
        gui_text_add_line(text, "Version: %s", app->version);
    }
    if (app->slug) {
        gui_text_add_line(text, "Slug: %s", app->slug);
    }
    if (app->executable_type == EXECUTABLE_TYPE_SCRIPT && app->executable_interpreter_slug) {
        gui_text_add_line(text, "Interpreter: %s", app->executable_interpreter_slug);
    }
    gui_text_add_line(text, "Location: %s",
                      app_is_on_sd(app)         ? "SD Card"
                      : app_is_on_internal(app) ? "Internal"
                                                : "AppFS only");
    size_t free_kb  = appfsGetFreeMem() / 1024;
    size_t total_kb = appfsGetTotalMem() / 1024;
    gui_text_add_line(text, "AppFS: %u / %u KB free", free_kb, total_kb);
}

// F3 / Menu: move the app between internal storage and the SD card. Returns true if the app was moved (or moving
// failed).
static bool move_app(app_t* app) {
    if (!app_has_install_dir(app)) {
        return false;
    }
    app_mgmt_location_t from, to;
    const char*         to_name;
    if (app_is_on_sd(app)) {
        from    = APP_MGMT_LOCATION_SD;
        to      = APP_MGMT_LOCATION_INTERNAL;
        to_name = "Internal storage";
    } else {
        from    = APP_MGMT_LOCATION_INTERNAL;
        to      = APP_MGMT_LOCATION_SD;
        to_name = "SD Card";
    }
    char confirm_msg[128];
    snprintf(confirm_msg, sizeof(confirm_msg), "Move app to %s?", to_name);
    if (adv_dialog_yes_no(get_icon(ICON_HELP), "Move App", confirm_msg) != MSG_DIALOG_RETURN_OK) {
        return false;
    }
    busy_dialog(get_icon(ICON_APPS), "Moving", "Moving app...", true);
    esp_err_t res = app_mgmt_move(app->slug, from, to);
    if (res == ESP_OK) {
        char ok_msg[128];
        snprintf(ok_msg, sizeof(ok_msg), "Moved app to %s", to_name);
        message_dialog(get_icon(ICON_APPS), "Moved", ok_msg, "OK");
    } else if (res == ESP_ERR_NO_MEM) {
        char err_msg[128];
        snprintf(err_msg, sizeof(err_msg), "Not enough space on %s", to_name);
        message_dialog(get_icon(ICON_ERROR), "No space", err_msg, "OK");
    } else {
        message_dialog(get_icon(ICON_ERROR), "Failed", "Failed to move app", "OK");
    }
    return true;
}

// F4 / Start: remove a cached app from AppFS, or copy it to AppFS. Returns true if that was done (or failed).
static bool toggle_cached(app_t* app) {
    if (app->executable_type != EXECUTABLE_TYPE_APPFS) {
        return false;
    }
    if (app->executable_appfs_fd != APPFS_INVALID_FD && app_mgmt_can_uncache(app->slug)) {
        if (adv_dialog_yes_no(get_icon(ICON_HELP), "Remove from cache", "Remove app binary from AppFS cache?") !=
            MSG_DIALOG_RETURN_OK) {
            return false;
        }
        busy_dialog(get_icon(ICON_APPS), "Removing", "Removing from AppFS...", true);
        if (app_mgmt_remove_from_appfs(app->slug) != ESP_OK) {
            message_dialog(get_icon(ICON_ERROR), "Failed", "Failed to remove from AppFS", "OK");
        }
        return true;
    }
    if (app->executable_appfs_fd == APPFS_INVALID_FD) {
        char* firmware_path = app_mgmt_find_firmware_path(app->slug);
        if (firmware_path == NULL) {
            message_dialog(get_icon(ICON_ERROR), "Error", "App binary not found", "OK");
        } else {
            busy_dialog(get_icon(ICON_APPS), "Caching", "Copying app to AppFS...", true);
            esp_err_t res = app_mgmt_cache_to_appfs(app->slug, app->name, app->executable_revision, firmware_path);
            free(firmware_path);
            if (res == ESP_ERR_NO_MEM) {
                message_dialog(get_icon(ICON_ERROR), "No space",
                               "Not enough space in AppFS.\n"
                               "Remove cached apps (F4).",
                               "OK");
            } else if (res != ESP_OK) {
                message_dialog(get_icon(ICON_ERROR), "Failed", "Failed to cache app", "OK");
            }
        }
        return true;
    }
    return false;
}

// F5 / Select: delete the app. Returns true if it was deleted (or deleting failed).
static bool delete_app(app_t* app) {
    if (adv_dialog_yes_no(get_icon(ICON_HELP), "Delete App", "Do you really want to delete the app?") !=
        MSG_DIALOG_RETURN_OK) {
        return false;
    }
    app_favorite_set(app->slug, false);
    esp_err_t res_int = app_mgmt_uninstall(app->slug, APP_MGMT_LOCATION_INTERNAL);
    esp_err_t res_sd  = app_mgmt_uninstall(app->slug, APP_MGMT_LOCATION_SD);
    if (res_int != ESP_OK && res_sd != ESP_OK) {
        message_dialog(get_icon(ICON_ERROR), "Failed", "Failed to remove app", "OK");
    }
    return true;
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    inspect_screen_t* state = screen->user_ctx;
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    bool changed = false;
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_ESC:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
            gui_screen_exit(screen, GUI_SCREEN_RESULT_BACK);
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_F2:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
        case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS:
            execute_app(display_get_buffer(), get_theme(), state->position, state->app);
            break;
        case BSP_INPUT_NAVIGATION_KEY_F3:
        case BSP_INPUT_NAVIGATION_KEY_MENU:
            if (!app_has_install_dir(state->app)) {
                return GUI_SCREEN_INPUT_HANDLED;
            }
            changed = move_app(state->app);
            break;
        case BSP_INPUT_NAVIGATION_KEY_F4:
        case BSP_INPUT_NAVIGATION_KEY_START:
            if (state->app->executable_type != EXECUTABLE_TYPE_APPFS) {
                return GUI_SCREEN_INPUT_HANDLED;
            }
            changed = toggle_cached(state->app);
            break;
        case BSP_INPUT_NAVIGATION_KEY_F5:
        case BSP_INPUT_NAVIGATION_KEY_SELECT:
            changed = delete_app(state->app);
            break;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
    if (changed) {
        gui_screen_exit(screen, INSPECT_RESULT_CHANGED);
        return GUI_SCREEN_INPUT_HANDLED;
    }
    return GUI_SCREEN_INPUT_REDRAW;
}

bool menu_app_inspect(pax_buf_t* buffer, gui_theme_t* theme, app_t* app) {
    // The footer depends on whether the app is in AppFS and whether it can be moved
    bool in_appfs    = (app->executable_type == EXECUTABLE_TYPE_APPFS && app->executable_appfs_fd != APPFS_INVALID_FD);
    bool can_uncache = app_mgmt_can_uncache(app->slug);
    bool can_move    = check_move_possible(app);
    // The FOOTER_LEFT_* macros expand to "array, count"
    struct {
        gui_element_icontext_t* items;
        size_t                  count;
    } footers[]   = {{FOOTER_LEFT_UNCACHE_MOVE},
                     {FOOTER_LEFT_UNCACHE},
                     {FOOTER_LEFT_CACHE_MOVE},
                     {FOOTER_LEFT_CACHE},
                     {FOOTER_LEFT_PLAIN}};
    size_t footer = 4;
    if (in_appfs && can_uncache) {
        footer = can_move ? 0 : 1;
    } else if (!in_appfs && app->executable_type == EXECUTABLE_TYPE_APPFS) {
        footer = can_move ? 2 : 3;
    }

    char title[256];
    snprintf(title, sizeof(title), HEADER_TITLE("App Info: %s", "%s"), app->name);

    pgui_elem_t* text = gui_text_new(TEXT_FONT, TEXT_SIZE, TEXT_SIZE + 2);
    if (text == NULL) {
        return false;
    }
    fill_lines(text, app);

    inspect_screen_t state  = {.app = app, .position = menu_calc_position(buffer, theme)};
    gui_screen_t     screen = {
            .root              = text,
            .header            = ((gui_element_icontext_t[]){{get_icon(ICON_INFO), title}}),
            .header_count      = 1,
            .footer_left       = footers[footer].items,
            .footer_left_count = footers[footer].count,
            .home_is_back      = true,
            .on_input          = on_input,
            .user_ctx          = &state,
    };
    int result = gui_screen_run(&screen);
    pgui_delete_recursive(text);
    return result == INSPECT_RESULT_CHANGED;
}
