#include "apps.h"
#include <esp_log.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/syslimits.h>
#include <time.h>
#include "app_inspect.h"
#include "app_management.h"
#include "app_metadata_parser.h"
#include "app_usage.h"
#include "appfs.h"
#include "appfs_settings.h"
#if CONFIG_ENABLE_LAUNCHERPLUGINS
#include "badge_elf.h"
#endif
#include "app_favorite.h"
#include "bsp/input.h"
#include "bsp/power.h"
#include "bsp/usb_device.h"
#include "common/display.h"
#include "common/theme.h"
#include "esp_wifi.h"
#include "filesystem_utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gui_elements.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/app_inspect.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "menu/screen_run.h"
#include "pax_gfx.h"
#include "pax_types.h"
#include "sdkconfig.h"
#include "usb_device.h"

static const char* TAG = "apps";

static int compare_apps_by_name(const void* a, const void* b) {
    const app_t* app_a = *(const app_t* const*)a;
    const app_t* app_b = *(const app_t* const*)b;
    if (app_a == NULL && app_b == NULL) return 0;
    if (app_a == NULL) return 1;
    if (app_b == NULL) return -1;
    if (app_a->name == NULL && app_b->name == NULL) return 0;
    if (app_a->name == NULL) return 1;
    if (app_b->name == NULL) return -1;
    return strcasecmp(app_a->name, app_b->name);
}

// The tags shown right of the app's name: [Favorite] (not in the favorites list), [Autostart], and how the app runs
static void app_right_text(app_t* app, bool favorites_only, char* right_text, size_t size) {
    right_text[0] = '\0';
    if (!favorites_only && app->favorite) {
        strlcat(right_text, "[Favorite] ", size);
    }
    if (app->autostart) {
        strlcat(right_text, "[Autostart] ", size);
    }
    if (app->executable_type == EXECUTABLE_TYPE_SCRIPT) {
        strlcat(right_text, "[Script]", size);
    } else if (app->executable_type == EXECUTABLE_TYPE_APPFS && app->executable_appfs_fd != APPFS_INVALID_FD) {
        if (!app->executable_on_fs_available && app_mgmt_is_int_only(app->slug)) {
            // Int-installed: binary only in AppFS, cannot be uncached.
            strlcat(right_text, "[Internal]", size);
        } else {
            bool mismatch = false;
            if (app->executable_on_fs_available) {
                // Check revision mismatch
                if (app->executable_on_fs_revision != app->executable_revision) {
                    mismatch = true;
                }
                // Check filesize mismatch
                int appfs_size = 0;
                appfsEntryInfoExt(app->executable_appfs_fd, NULL, NULL, NULL, &appfs_size);
                if (appfs_size != app->executable_on_fs_filesize) {
                    mismatch = true;
                }
            }
            strlcat(right_text, mismatch ? "[Mismatch]" : "[Cached]", size);
        }
    }
}

static void update_right_text(pgui_elem_t* item, bool favorites_only) {
    char right_text[128];
    app_right_text(pgui_get_userdata(item), favorites_only, right_text, sizeof(right_text));
    gui_item_set_right_text(item, right_text);
}

static pgui_elem_t* create_list(app_t** apps, size_t app_count, bool favorites_only) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < app_count; i++) {
        if (apps[i] != NULL && apps[i]->slug != NULL && apps[i]->name != NULL) {
            if (favorites_only && !apps[i]->favorite) {
                continue;
            }
            pgui_elem_t* item = gui_list_item_new(apps[i]->name, apps[i]->icon);
            if (item != NULL) {
                pgui_set_userdata(item, apps[i]);
                update_right_text(item, favorites_only);
                pgui_child_append(list, item);
            }
        }
    }
    return list;
}

extern bool wifi_stack_get_task_done(void);

// Helper: ensure interpreter is loaded into AppFS for script apps.
// Returns the appfs handle on success, APPFS_INVALID_FD on failure.
static appfs_handle_t ensure_interpreter_in_appfs(const char* interpreter_slug) {
    appfs_handle_t fd = find_appfs_handle_for_slug(interpreter_slug);
    if (fd != APPFS_INVALID_FD) {
        return fd;
    }

    char* exec_path = app_mgmt_find_firmware_path(interpreter_slug);
    if (exec_path == NULL) {
        message_dialog(get_icon(ICON_ERROR), "Error", "Interpreter binary not found", "OK");
        return APPFS_INVALID_FD;
    }

    busy_dialog(get_icon(ICON_APPS), "Loading", "Loading interpreter to AppFS...", true);
    esp_err_t res = app_mgmt_cache_to_appfs(interpreter_slug, interpreter_slug, 0, exec_path);
    free(exec_path);

    if (res == ESP_ERR_NO_MEM) {
        message_dialog(get_icon(ICON_ERROR), "No space",
                       "Not enough space in AppFS for interpreter.\nRemove cached apps (F4).", "OK");
    }
    if (res == ESP_OK) {
        return find_appfs_handle_for_slug(interpreter_slug);
    }
    return APPFS_INVALID_FD;
}

// Put the device into a known state before handing control to an app:
// switch USB to flash/monitor (debug) mode and power the radio off.
void prepare_device_for_app_launch(void) {
    bsp_usb_device_mode_set(BSP_USB_MODE_DEBUG);
    usb_resume_log_output();
    esp_wifi_stop();
    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
}

void execute_app(pax_buf_t* buffer, gui_theme_t* theme, pax_vec2_t position, app_t* app) {

    if (app == NULL) {
        message_dialog(get_icon(ICON_ERROR), "Error", "No app selected", "OK");
        return;
    }

    // Record last-used time for LRU eviction
    app_usage_set_last_used(app->slug, (uint32_t)time(NULL));

    render_base_screen_statusbar(buffer, theme, true, true, true,
                                 ((gui_element_icontext_t[]){{get_icon(ICON_APPS), "Apps"}}), 1, NULL, 0, NULL, 0);
    char message[64] = {0};
    snprintf(message, sizeof(message), "Starting %s...", app->name);
    pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font, theme->footer.text_height,
                  position.x0, position.y0, message);
    display_blit_buffer(buffer);
    printf("Starting %s (from %s)...\n", app->slug, app->path ? app->path : "AppFS");

    switch (app->executable_type) {
        case EXECUTABLE_TYPE_APPFS:
            if (app->executable_appfs_fd == APPFS_INVALID_FD) {
                message_dialog(get_icon(ICON_ERROR), "Error", "App not found in AppFS", "OK");
                return;
            }
            {
                char  app_path[256];
                char* app_path_arg = NULL;
                if (app->path != NULL) {
                    snprintf(app_path, sizeof(app_path), "%s/%s", app->path, app->slug);
                    app_path_arg = app_path;
                }
                appfsBootSelect(app->executable_appfs_fd, app_path_arg);
            }
            while (wifi_stack_get_task_done() == false) {
                printf("Waiting for wifi stack task to finish...\n");
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            prepare_device_for_app_launch();
            esp_restart();
            break;
        case EXECUTABLE_TYPE_ELF: {
#if CONFIG_ENABLE_LAUNCHERPLUGINS
            size_t req = snprintf(NULL, 0, "%s/%s/%s", app->path, app->slug, app->executable_filename);
            if (req > PATH_MAX) {
                message_dialog(get_icon(ICON_ERROR), "Error", "Applet path is too long", "OK");
            } else {
                char* path = malloc(req + 1);
                if (path == NULL) {
                    printf("Out of memory\r\n");
                    return;
                }
                snprintf(path, req + 1, "%s/%s/%s", app->path, app->slug, app->executable_filename);
                if (!fs_utils_exists(path)) {
                    message_dialog(get_icon(ICON_ERROR), "Error", "Applet not found", "OK");
                } else if (!badge_elf_start(path)) {
                    message_dialog(get_icon(ICON_ERROR), "Error", "Failed to start app", "OK");
                }
                free(path);
            }
#else
            message_dialog(get_icon(ICON_ERROR), "Error", "Applets are not supported on this platform", "OK");
#endif
            break;
        }
        case EXECUTABLE_TYPE_SCRIPT: {
            if (app->executable_interpreter_slug == NULL) {
                message_dialog(get_icon(ICON_ERROR), "Error", "No interpreter specified for script", "OK");
                return;
            }

            if (app->executable_filename == NULL) {
                ESP_LOGE(TAG, "No executable specified for script app %s", app->slug);
                return;
            }

            // Ensure interpreter is in AppFS (load on-demand if needed)
            appfs_handle_t interpreter_fd = ensure_interpreter_in_appfs(app->executable_interpreter_slug);
            if (interpreter_fd == APPFS_INVALID_FD) {
                return;
            }

            // Update last-used timestamp for the interpreter so it's not evicted prematurely
            app_usage_set_last_used(app->executable_interpreter_slug, (uint32_t)time(NULL));

            size_t req = snprintf(NULL, 0, "%s/%s/%s", app->path, app->slug, app->executable_filename);
            if (req > PATH_MAX) {
                message_dialog(get_icon(ICON_ERROR), "Error", "Script path is too long", "OK");
                return;
            }

            char* path = malloc(req + 1);
            if (path == NULL) {
                printf("Out of memory (failed to alloc %u bytes)\r\n", req + 1);
                return;
            }
            snprintf(path, req + 1, "%s/%s/%s", app->path, app->slug, app->executable_filename);
            if (!fs_utils_exists(path)) {
                message_dialog(get_icon(ICON_ERROR), "Error", "Script file not found", "OK");
                free(path);
                return;
            }

            ESP_LOGI(TAG, "Launching script: interpreter=%s path=%s", app->executable_interpreter_slug, path);
            appfsBootSelect(interpreter_fd, path);
            while (wifi_stack_get_task_done() == false) {
                printf("Waiting for wifi stack task to finish...\n");
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            prepare_device_for_app_launch();
            esp_restart();
            free(path);  // Not reached
            break;
        }
        default:
            message_dialog(get_icon(ICON_ERROR), "Error", "Unknown executable type", "OK");
            break;
    }
}

// Helper to load an app into AppFS on-demand, with auto-cleanup support.
// Returns ESP_OK on success, error otherwise. Shows dialogs.
static esp_err_t load_app_to_appfs(app_t* app, const char* firmware_path, const char* dialog_title) {
    busy_dialog(get_icon(ICON_APPS), dialog_title, "Copying app to AppFS...", true);
    esp_err_t res = app_mgmt_cache_to_appfs(app->slug, app->name, app->executable_revision, firmware_path);
    if (res == ESP_ERR_NO_MEM) {
        message_dialog(get_icon(ICON_ERROR), "No space",
                       "Not enough space in AppFS.\nRemove cached apps (F4) to free space.", "OK");
    } else if (res != ESP_OK) {
        message_dialog(get_icon(ICON_ERROR), "Failed", "Failed to load app to AppFS", "OK");
    }
    return res;
}

#define APPS_RESULT_RELOAD 1  // Leave the screen to read the list of apps again

typedef struct {
    bool       favorites_only;
    pax_vec2_t position;
#if !defined(GAMEPAD_UI)
    // The footer for the selected app, in two copies: a changed footer goes into the other copy, and pointing the
    // screen at it redraws the whole screen (as the old code did when the footer type or favorite changed)
    gui_element_icontext_t footer_left[2][6];
    size_t                 footer_left_count[2];
    char                   footer_right_text[2][80];
    gui_element_icontext_t footer_right[2][1];
    int                    footer_current;
#endif
} apps_screen_t;

static app_t* selected_app(gui_screen_t* screen) {
    pgui_elem_t* item = pgui_child_get(screen->root, pgui_get_selection(screen->root));
    return item != NULL ? pgui_get_userdata(item) : NULL;
}

#if !defined(GAMEPAD_UI)
typedef enum {
    APP_MENU_FOOTER_TYPE_NORMAL_CACHED = 0,  // In appfs, has install dir → F4 "Uncache"
    APP_MENU_FOOTER_TYPE_NORMAL_UNCACHED,    // Not in appfs, has install dir → F4 "Cache"
    APP_MENU_FOOTER_TYPE_NORMAL_PLAIN,       // In appfs, no install dir (dev/legacy) → no F4
    APP_MENU_FOOTER_TYPE_INSTALL,            // Binary on disk, not in appfs → F4 "Cache"
    APP_MENU_FOOTER_TYPE_UNAVAILABLE,        // Nothing available → no F4
} app_menu_footer_type_t;

static app_menu_footer_type_t footer_type_for(app_t* app) {
    if (app == NULL) {
        return APP_MENU_FOOTER_TYPE_UNAVAILABLE;
    }
    if (app->executable_type != EXECUTABLE_TYPE_APPFS) {
        return APP_MENU_FOOTER_TYPE_NORMAL_PLAIN;
    }
    if (app->executable_appfs_fd == APPFS_INVALID_FD) {
        if (app->executable_on_fs_available || app_mgmt_has_binary_in_install_dir(app->slug)) {
            return APP_MENU_FOOTER_TYPE_INSTALL;
        }
        return APP_MENU_FOOTER_TYPE_UNAVAILABLE;
    }
    // Without an install dir the app only exists in appfs (dev/legacy): no cache toggle
    return app_mgmt_can_uncache(app->slug) ? APP_MENU_FOOTER_TYPE_NORMAL_CACHED : APP_MENU_FOOTER_TYPE_NORMAL_PLAIN;
}

static void build_footer(apps_screen_t* state, int slot, app_t* app) {
    app_menu_footer_type_t footer_type = footer_type_for(app);

    size_t free_kb  = appfsGetFreeMem() / 1024;
    size_t total_kb = appfsGetTotalMem() / 1024;
    size_t used     = total_kb == 0 ? 100 : (100 - (free_kb * 100 / total_kb));
    char*  right    = state->footer_right_text[slot];
    if (footer_type == APP_MENU_FOOTER_TYPE_UNAVAILABLE) {
        snprintf(right, sizeof(state->footer_right_text[slot]), "AppFS: %u%%", used);
    } else {
        snprintf(right, sizeof(state->footer_right_text[slot]), "AppFS: %u%% | %s", used, "⏎ Start app");
    }
    // Next to all F-keys there is no room for it on small displays
    char* shown                  = footer_type == APP_MENU_FOOTER_TYPE_UNAVAILABLE ? right : FOOTER_TEXT(right, "");
    state->footer_right[slot][0] = (gui_element_icontext_t){NULL, shown};

    gui_element_icontext_t* left = state->footer_left[slot];
    left[0]                      = (gui_element_icontext_t)FOOTER_ESC_ITEM;
    left[1]                      = (gui_element_icontext_t){get_icon(ICON_F1), "Back"};
    left[2]                      = (gui_element_icontext_t){get_icon(ICON_F2), FOOTER_TEXT("Details", "Info")};
    left[3]                      = (gui_element_icontext_t){get_icon(ICON_F3), FOOTER_TEXT("Favorite", "Fav.")};
    left[4]                      = (gui_element_icontext_t){get_icon(ICON_F5), FOOTER_TEXT("Remove", "Del")};
    left[5]                      = (gui_element_icontext_t){NULL, ""};
    size_t count                 = 5;
    switch (footer_type) {
        case APP_MENU_FOOTER_TYPE_NORMAL_CACHED:
        case APP_MENU_FOOTER_TYPE_NORMAL_UNCACHED:
        case APP_MENU_FOOTER_TYPE_INSTALL:
            left[5] = left[4];  // Remove moves to the end
            left[4] = (gui_element_icontext_t){get_icon(ICON_F4),
                                               footer_type == APP_MENU_FOOTER_TYPE_NORMAL_CACHED     ? "Uncache"
                                               : footer_type == APP_MENU_FOOTER_TYPE_NORMAL_UNCACHED ? "Cache"
                                                                                                     : "Install"};
            count   = 6;
            break;
        case APP_MENU_FOOTER_TYPE_UNAVAILABLE:
            left[2] = (gui_element_icontext_t){NULL, ""};
            left[3] = (gui_element_icontext_t){NULL, ""};
            left[4] = (gui_element_icontext_t){NULL, ""};
            break;
        default:
            break;
    }
    if (app == NULL) {
        left[3] = (gui_element_icontext_t){NULL, ""};
    } else if (app->favorite) {
        left[3].text = FOOTER_TEXT("Unfavorite", "Unfav.");
    }
    state->footer_left_count[slot] = count;
}

static bool footer_equal(apps_screen_t* state) {
    int a = 0, b = 1;
    if (state->footer_left_count[a] != state->footer_left_count[b] ||
        strcmp(state->footer_right_text[a], state->footer_right_text[b]) != 0) {
        return false;
    }
    for (size_t i = 0; i < state->footer_left_count[a]; i++) {
        if (state->footer_left[a][i].icon != state->footer_left[b][i].icon ||
            strcmp(state->footer_left[a][i].text, state->footer_left[b][i].text) != 0) {
            return false;
        }
    }
    return true;
}

// Show the footer for the selected app: a different footer redraws the whole screen
static void on_before_draw(gui_screen_t* screen, bool full) {
    (void)full;
    apps_screen_t* state = screen->user_ctx;
    int            next  = 1 - state->footer_current;
    build_footer(state, next, selected_app(screen));
    if (screen->footer_left == NULL || !footer_equal(state)) {
        state->footer_current      = next;
        screen->footer_left        = state->footer_left[next];
        screen->footer_left_count  = state->footer_left_count[next];
        screen->footer_right       = state->footer_right[next];
        screen->footer_right_count = 1;
    }
}
#endif

static void on_draw(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    apps_screen_t* state = screen->user_ctx;
    if (full && selected_app(screen) == NULL) {
        gui_theme_t* theme = get_theme();
        pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font, theme->footer.text_height,
                      state->position.x0, state->position.y0,
                      state->favorites_only ? "No favorite apps" : "No apps installed");
    }
}

// Start the app (an AppFS app is copied to AppFS first if needed). Returns false if the list must be read again.
static bool start_app(apps_screen_t* state, app_t* app) {
    if (app->executable_type == EXECUTABLE_TYPE_APPFS && app->executable_appfs_fd == APPFS_INVALID_FD) {
        // On-demand AppFS loading for appfs-type apps
        char* firmware_path = app_mgmt_find_firmware_path(app->slug);
        if (firmware_path == NULL) {
            message_dialog(get_icon(ICON_ERROR), "Error", "App binary not found", "OK");
            return true;
        }
        esp_err_t res = load_app_to_appfs(app, firmware_path, "Loading");
        free(firmware_path);
        if (res != ESP_OK) {
            return false;
        }
        app->executable_appfs_fd = find_appfs_handle_for_slug(app->slug);
    } else if (app->executable_type == EXECUTABLE_TYPE_APPFS && app->executable_appfs_fd != APPFS_INVALID_FD &&
               app->executable_on_fs_available) {
        // Check for mismatch reinstall
        uint8_t mismatch_reinstall = 0;
        appfs_settings_get_mismatch_reinstall(&mismatch_reinstall);
        if (mismatch_reinstall) {
            int appfs_size = 0;
            appfsEntryInfoExt(app->executable_appfs_fd, NULL, NULL, NULL, &appfs_size);
            bool mismatch = (app->executable_on_fs_revision != app->executable_revision) ||
                            (appfs_size != app->executable_on_fs_filesize);
            if (mismatch) {
                busy_dialog(get_icon(ICON_APPS), "Loading", "Reinstalling to AppFS...", true);
                appfsDeleteFile(app->slug);
                char* firmware_path = app_mgmt_find_firmware_path(app->slug);
                if (firmware_path != NULL) {
                    app_mgmt_cache_to_appfs(app->slug, app->name, app->executable_on_fs_revision, firmware_path);
                    free(firmware_path);
                }
                app->executable_appfs_fd = find_appfs_handle_for_slug(app->slug);
            }
        }
    }
    execute_app(display_get_buffer(), get_theme(), state->position, app);
    return true;
}

// F4 / Start: remove a cached app from AppFS, or copy an app to AppFS. Returns true if the list must be read again.
static bool toggle_cached(app_t* app) {
    if (app->executable_type != EXECUTABLE_TYPE_APPFS) {
        return false;
    }
    if (app->executable_appfs_fd != APPFS_INVALID_FD && app_mgmt_can_uncache(app->slug)) {
        message_dialog_return_type_t msg_ret =
            adv_dialog_yes_no(get_icon(ICON_HELP), "Remove from cache", "Remove app binary from AppFS cache?");
        if (msg_ret != MSG_DIALOG_RETURN_OK) {
            return false;
        }
        busy_dialog(get_icon(ICON_APPS), "Removing", "Removing from AppFS...", true);
        if (app_mgmt_remove_from_appfs(app->slug) != ESP_OK) {
            message_dialog(get_icon(ICON_ERROR), "Failed", "Failed to remove from AppFS", "OK");
        }
        return true;
    }
    if (app->executable_appfs_fd == APPFS_INVALID_FD) {
        // Pre-cache without launching
        char* firmware_path = app_mgmt_find_firmware_path(app->slug);
        if (firmware_path == NULL) {
            message_dialog(get_icon(ICON_ERROR), "Error", "App binary not found", "OK");
        } else {
            load_app_to_appfs(app, firmware_path, "Caching");
            free(firmware_path);
        }
        return true;
    }
    return false;
}

// Returns true if the app was deleted (or deleting failed): the list must be read again
static bool delete_app(app_t* app) {
    message_dialog_return_type_t msg_ret =
        adv_dialog_yes_no(get_icon(ICON_HELP), "Delete App", "Do you really want to delete the app?");
    if (msg_ret != MSG_DIALOG_RETURN_OK) {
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

// F3: favorite, Fn+F3: start automatically (one app at most). The rows are updated in place; in the favorites list an
// app that is no longer a favorite disappears, so that list is read again.
static gui_screen_input_t toggle_flag(gui_screen_t* screen, app_t* app, bool autostart) {
    apps_screen_t* state = screen->user_ctx;
    if (autostart) {
        app->autostart = !app->autostart;
        app_autostart_set(app->autostart ? app->slug : NULL);
    } else {
        app->favorite = !app->favorite;
        app_favorite_set(app->slug, app->favorite);
        if (state->favorites_only) {
            gui_screen_exit(screen, APPS_RESULT_RELOAD);
            return GUI_SCREEN_INPUT_HANDLED;
        }
    }
    for (size_t i = 0; pgui_child_get(screen->root, i) != NULL; i++) {
        pgui_elem_t* item  = pgui_child_get(screen->root, i);
        app_t*       other = pgui_get_userdata(item);
        if (autostart && other != app) {
            other->autostart = false;  // Another app no longer starts automatically
        }
        update_right_text(item, state->favorites_only);
    }
    return GUI_SCREEN_INPUT_HANDLED;
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    apps_screen_t* state = screen->user_ctx;
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    app_t* app    = selected_app(screen);
    bool   reload = false;
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_ESC:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
            gui_screen_exit(screen, GUI_SCREEN_RESULT_BACK);
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_RETURN:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
        case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS:
            if (app == NULL) {
                return GUI_SCREEN_INPUT_HANDLED;
            }
            reload = !start_app(state, app);
            break;
        case BSP_INPUT_NAVIGATION_KEY_F4:
        case BSP_INPUT_NAVIGATION_KEY_START:
            if (app == NULL) {
                return GUI_SCREEN_INPUT_HANDLED;
            }
            reload = toggle_cached(app);
            break;
        case BSP_INPUT_NAVIGATION_KEY_MENU:
        case BSP_INPUT_NAVIGATION_KEY_F2:
            if (app == NULL) {
                return GUI_SCREEN_INPUT_HANDLED;
            }
            reload = menu_app_inspect(display_get_buffer(), get_theme(), app);
            break;
        case BSP_INPUT_NAVIGATION_KEY_F3:
            if (app == NULL) {
                return GUI_SCREEN_INPUT_HANDLED;
            }
            return toggle_flag(screen, app, event->args_navigation.modifiers & BSP_INPUT_MODIFIER_FUNCTION);
        case BSP_INPUT_NAVIGATION_KEY_SELECT:
        case BSP_INPUT_NAVIGATION_KEY_F5:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_Y:
            if (app == NULL) {
                return GUI_SCREEN_INPUT_HANDLED;
            }
            reload = delete_app(app);
            break;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
    if (reload) {
        gui_screen_exit(screen, APPS_RESULT_RELOAD);
        return GUI_SCREEN_INPUT_HANDLED;
    }
    return GUI_SCREEN_INPUT_REDRAW;
}

void menu_apps(bool favorites_only) {
    gui_theme_t* theme  = get_theme();
    pax_buf_t*   buffer = display_get_buffer();

#if defined(GAMEPAD_UI)
    static gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_MENU " Details"},
                                                    {NULL, MCH2022_SYM_SELECT " Remove"}};
    static gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Start"}};
#endif

    size_t saved_position = 0;
    int    result         = APPS_RESULT_RELOAD;
    while (result == APPS_RESULT_RELOAD) {
        app_t* apps[MAX_NUM_APPS] = {0};
        size_t number_of_apps     = create_list_of_apps(apps, MAX_NUM_APPS);
        qsort(apps, number_of_apps, sizeof(app_t*), compare_apps_by_name);

        pgui_elem_t* list = create_list(apps, number_of_apps, favorites_only);
        if (list == NULL) {
            free_list_of_apps(apps, MAX_NUM_APPS);
            return;
        }
        size_t count = 0;
        while (pgui_child_get(list, count) != NULL) {
            count++;
        }
        // Restore previous position (clamped to list bounds)
        if (count > 0) {
            if (saved_position >= count) {
                saved_position = count - 1;
            }
            gui_container_select(list, saved_position);
        }

        apps_screen_t state = {
            .favorites_only = favorites_only,
            .position       = menu_calc_position(buffer, theme),
        };
        gui_screen_t screen = {
            .root         = list,
            .header       = favorites_only ? ((gui_element_icontext_t[]){{get_icon(ICON_FAVORITE), "Favorite apps"}})
                                           : ((gui_element_icontext_t[]){{get_icon(ICON_APPS), "Apps"}}),
            .header_count = 1,
#if defined(GAMEPAD_UI)
            .footer_left        = footer_left,
            .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
            .footer_right       = footer_right,
            .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
#else
            .on_before_draw = on_before_draw,
#endif
            .home_is_back = true,
            .on_input     = on_input,
            .on_draw      = on_draw,
            .user_ctx     = &state,
        };
        result = gui_screen_run(&screen);

        saved_position = count > 0 ? (size_t)pgui_get_selection(list) : 0;
        pgui_delete_recursive(list);
        free_list_of_apps(apps, MAX_NUM_APPS);
    }
}

size_t menu_apps_get_favorites(app_t** out_list, size_t list_size) {
    app_t** apps = calloc(MAX_NUM_APPS, sizeof(app_t*));
    if (apps == NULL) {
        return 0;
    }
    size_t number_of_apps = create_list_of_apps(apps, MAX_NUM_APPS);
    size_t count          = 0;
    for (size_t i = 0; i < number_of_apps; i++) {
        if (apps[i] != NULL && apps[i]->favorite && apps[i]->name != NULL && count < list_size) {
            out_list[count++] = apps[i];
        } else if (apps[i] != NULL) {
            free_app(apps[i]);
        }
    }
    free(apps);
    qsort(out_list, count, sizeof(app_t*), compare_apps_by_name);
    return count;
}

void menu_apps_start(app_t* app) {
    apps_screen_t state = {.position = menu_calc_position(display_get_buffer(), get_theme())};
    start_app(&state, app);
}
