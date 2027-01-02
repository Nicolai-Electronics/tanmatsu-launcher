#include "apps.h"
#include <esp_log.h>
#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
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
#include "gui_background.h"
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

// The tags shown right of the app's name: [Favorite], [Autostart], and how the app runs
static void app_right_text(app_t* app, char* right_text, size_t size) {
    right_text[0] = '\0';
    if (app->favorite) {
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

static void update_right_text(pgui_elem_t* item) {
    char right_text[128];
    app_right_text(pgui_get_userdata(item), right_text, sizeof(right_text));
    gui_item_set_right_text(item, right_text);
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

#define APPS_QUERY_SIZE     32  // What can be typed to search, with its terminator
#define APPS_MAX_CATEGORIES 32

// Typing filters the list on the apps' names; F6 (the purple diamond) picks a category. Both stay while the list is read
// again (after a start, remove, ...) and are gone when the Apps menu is left.
typedef struct {
    char        query[APPS_QUERY_SIZE];  // As typed
    char        category[48];            // "": all apps
} apps_filter_t;

typedef struct {
    pax_vec2_t     position;
    app_t**        apps;       // All apps, sorted by name
    size_t         app_count;
    apps_filter_t* filter;
    size_t         shown;      // Apps in the list after filtering
#if !defined(GAMEPAD_UI)
    // The footer for the selected app, in two copies: a changed footer goes into the other copy, and pointing the
    // screen at it redraws the whole screen (as the old code did when the footer type or favorite changed)
    gui_element_icontext_t footer_left[2][7];
    size_t                 footer_left_count[2];
    char                   footer_right_text[2][80];
    gui_element_icontext_t footer_right[2][1];
    int                    footer_current;
#endif
} apps_screen_t;

// ---- Search and category filter

static bool is_name_char(unsigned char c) {
    return isalnum(c) || c >= 0x80;  // Letters and digits count, spaces and punctuation don't
}

// How well an app's name matches what was typed, ignoring case, spaces and punctuation: 0 the name begins with it,
// 1 a word in the name begins with it, 2 the name contains it, 3 the name has its letters in that order, -1 no match.
// marks gets the bytes of the name that matched (bit n: byte n).
static int match_name(char const* name, char const* query, uint64_t* marks) {
    char   wanted[APPS_QUERY_SIZE];
    size_t wanted_length = 0;
    for (char const* c = query; *c != '\0'; c++) {
        if (is_name_char((unsigned char)*c)) {
            wanted[wanted_length++] = (char)tolower((unsigned char)*c);
        }
    }
    *marks = 0;
    if (wanted_length == 0) {
        return 0;
    }

    size_t position[128];  // Where each letter of the name is in the name
    char   letters[128];   // The name's letters and digits, in lower case
    size_t count = 0;
    for (size_t i = 0; name[i] != '\0' && count < sizeof(letters); i++) {
        unsigned char c = (unsigned char)name[i];
        if (is_name_char(c)) {
            position[count] = i;
            letters[count]  = (char)tolower(c);
            count++;
        }
    }

    int    best    = -1;
    size_t best_at = 0;
    for (size_t at = 0; at + wanted_length <= count && best != 0; at++) {
        if (memcmp(letters + at, wanted, wanted_length) != 0) {
            continue;
        }
        size_t i          = position[at];
        bool   word_start = i == 0 || !is_name_char((unsigned char)name[i - 1]) ||
                          (isupper((unsigned char)name[i]) && islower((unsigned char)name[i - 1]));
        int tier = at == 0 ? 0 : word_start ? 1 : 2;
        if (best < 0 || tier < best) {
            best    = tier;
            best_at = at;
        }
    }
    if (best >= 0) {
        for (size_t k = 0; k < wanted_length; k++) {
            if (position[best_at + k] < 64) {
                *marks |= 1ULL << position[best_at + k];
            }
        }
        return best;
    }

    size_t found = 0;
    for (size_t at = 0; at < count && found < wanted_length; at++) {
        if (letters[at] == wanted[found]) {
            if (position[at] < 64) {
                *marks |= 1ULL << position[at];
            }
            found++;
        }
    }
    if (found == wanted_length) {
        return 3;
    }
    *marks = 0;
    return -1;
}

static bool app_in_category(app_t const* app, char const* category) {
    if (category == NULL) {
        return true;
    }
    for (size_t i = 0; i < APP_MAX_NUM_CATEGORIES; i++) {
        if (app->categories[i] != NULL && strcasecmp(app->categories[i], category) == 0) {
            return true;
        }
    }
    return false;
}

typedef struct {
    app_t*   app;
    int      tier;
    uint64_t marks;
} app_match_t;

static int compare_matches(const void* a, const void* b) {
    app_match_t const* match_a = a;
    app_match_t const* match_b = b;
    if (match_a->tier != match_b->tier) {
        return match_a->tier - match_b->tier;
    }
    return compare_apps_by_name(&match_a->app, &match_b->app);
}

// The list of the apps that pass the filter: the best matches first, otherwise by name
static pgui_elem_t* create_filtered_list(apps_screen_t* state) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return NULL;
    }
    app_match_t* matches = calloc(state->app_count > 0 ? state->app_count : 1, sizeof(app_match_t));
    if (matches == NULL) {
        return list;
    }
    size_t count = 0;
    for (size_t i = 0; i < state->app_count; i++) {
        app_t* app = state->apps[i];
        if (app == NULL || app->slug == NULL || app->name == NULL || !app_in_category(app, state->filter->category[0] != '\0' ? state->filter->category : NULL)) {
            continue;
        }
        uint64_t marks = 0;
        int      tier  = match_name(app->name, state->filter->query, &marks);
        if (tier >= 0) {
            matches[count++] = (app_match_t){app, tier, marks};
        }
    }
    qsort(matches, count, sizeof(app_match_t), compare_matches);
    for (size_t i = 0; i < count; i++) {
        pgui_elem_t* item = gui_list_item_new(matches[i].app->name, matches[i].app->icon);
        if (item != NULL) {
            pgui_set_userdata(item, matches[i].app);
            update_right_text(item);
            gui_item_set_marks(item, matches[i].marks);
            pgui_child_append(list, item);
        }
    }
    state->shown = count;
    free(matches);
    return list;
}

static bool filter_active(apps_screen_t const* state) {
    return state->filter->query[0] != '\0' || state->filter->category[0] != '\0';
}

// Height of the search bar above the list (0 without a filter)
static int search_bar_height(apps_screen_t const* state) {
    return filter_active(state) ? (int)get_theme()->menu.list_entry_height + 6 : 0;
}

// Shows the list for the current filter in place of the old one
static void apply_filter(gui_screen_t* screen) {
    apps_screen_t* state = screen->user_ctx;
    pgui_elem_t*   list  = create_filtered_list(state);
    if (list == NULL) {
        return;
    }
    pgui_delete_recursive(screen->root);
    screen->root        = list;
    screen->reserve_top = search_bar_height(state);
    if (pgui_child_get(list, 0) != NULL) {
        gui_container_select(list, 0);
    }
}

// The category as shown: its first letter in upper case, underscores as spaces ("event_related": "Event related")
static void category_label(char const* category, char* out, size_t size) {
    strlcpy(out, category, size);
    if (out[0] != '\0') {
        out[0] = (char)toupper((unsigned char)out[0]);
    }
    for (char* c = out; *c != '\0'; c++) {
        if (*c == '_') {
            *c = ' ';
        }
    }
}

typedef struct {
    char const* name;
    size_t      count;
} app_category_t;

static int compare_categories(const void* a, const void* b) {
    return strcasecmp(((app_category_t const*)a)->name, ((app_category_t const*)b)->name);
}

// The categories of the installed apps, by name, with how many apps are in each
static size_t collect_categories(apps_screen_t const* state, app_category_t* out, size_t size) {
    size_t count = 0;
    for (size_t i = 0; i < state->app_count; i++) {
        app_t* app = state->apps[i];
        if (app == NULL || app->slug == NULL || app->name == NULL) {
            continue;
        }
        for (size_t c = 0; c < APP_MAX_NUM_CATEGORIES; c++) {
            char const* name = app->categories[c];
            if (name == NULL || name[0] == '\0') {
                continue;
            }
            bool   seen_in_app = false;  // An app that names a category twice counts once
            for (size_t d = 0; d < c; d++) {
                if (app->categories[d] != NULL && strcasecmp(app->categories[d], name) == 0) {
                    seen_in_app = true;
                }
            }
            if (seen_in_app) {
                continue;
            }
            size_t k = 0;
            while (k < count && strcasecmp(out[k].name, name) != 0) {
                k++;
            }
            if (k < count) {
                out[k].count++;
            } else if (count < size) {
                out[count++] = (app_category_t){name, 1};
            }
        }
    }
    qsort(out, count, sizeof(app_category_t), compare_categories);
    return count;
}

static gui_screen_input_t category_on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_RETURN:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
        case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS:
            gui_screen_exit(screen, (int)pgui_get_selection(screen->root));
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_F6:
        case BSP_INPUT_NAVIGATION_KEY_SUPER: {  // The next category, after the last one the first again
            size_t    count    = 0;
            ptrdiff_t selected = pgui_get_selection(screen->root);
            while (pgui_child_get(screen->root, count) != NULL) {
                count++;
            }
            gui_container_select(screen->root, selected + 1 < (ptrdiff_t)count ? (size_t)(selected + 1) : 0);
            return GUI_SCREEN_INPUT_HANDLED;
        }
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
}

// F6 (the purple diamond): pick a category of the installed apps, or all apps. Returns true if the filter changed.
static bool pick_category(apps_screen_t* state) {
    app_category_t categories[APPS_MAX_CATEGORIES];
    size_t         count = collect_categories(state, categories, APPS_MAX_CATEGORIES);

    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return false;
    }
    char   text[32];
    size_t current = 0;
    size_t all     = 0;
    for (size_t i = 0; i < state->app_count; i++) {
        if (state->apps[i] != NULL && state->apps[i]->slug != NULL && state->apps[i]->name != NULL) {
            all++;
        }
    }
    pgui_elem_t* item = gui_list_item_new("All apps", NULL);
    if (item != NULL) {
        snprintf(text, sizeof(text), "%u", (unsigned)all);
        gui_item_set_right_text(item, text);
        pgui_child_append(list, item);
    }
    for (size_t i = 0; i < count; i++) {
        char label[64];
        category_label(categories[i].name, label, sizeof(label));
        item = gui_list_item_new(label, NULL);
        if (item != NULL) {
            snprintf(text, sizeof(text), "%u", (unsigned)categories[i].count);
            gui_item_set_right_text(item, text);
            pgui_child_append(list, item);
        }
        if (strcasecmp(state->filter->category, categories[i].name) == 0) {
            current = i + 1;
        }
    }
    gui_container_select(list, current);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Cancel"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Choose"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_ESC), "Cancel"}, {get_icon(ICON_F6), "Next"}};
    gui_element_icontext_t footer_right[] = {{NULL, "⏎ Choose"}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_APPS), "Category"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
        .home_is_back       = true,
        .on_input           = category_on_input,
    };
    int result = gui_screen_run(&screen);
    pgui_delete_recursive(list);
    if (result < 0 || (size_t)result > count) {
        return false;
    }
    char const* chosen = result == 0 ? "" : categories[result - 1].name;
    if (strcasecmp(chosen, state->filter->category) == 0) {
        return false;
    }
    strlcpy(state->filter->category, chosen, sizeof(state->filter->category));
    return true;
}

// Letters, digits, spaces and punctuation typed in the list go into the search
static bool search_type(apps_screen_t* state, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_KEYBOARD) {
        return false;
    }
    char c = event->args_keyboard.ascii;
    if (c <= 0x20 && state->filter->query[0] == '\0') {
        return false;  // No search begins with a space
    }
    if (c < 0x20 || c > 0x7E ||
        (event->args_keyboard.modifiers & (BSP_INPUT_MODIFIER_CTRL | BSP_INPUT_MODIFIER_ALT | BSP_INPUT_MODIFIER_FUNCTION))) {
        return false;
    }
    size_t length = strlen(state->filter->query);
    if (length + 1 >= APPS_QUERY_SIZE) {
        return true;  // Full: the key is still the search's
    }
    state->filter->query[length]     = c;
    state->filter->query[length + 1] = '\0';
    return true;
}

// The search bar: the category (if one is picked), what was typed with a cursor, and how many apps are shown
static void draw_search_bar(apps_screen_t* state, pax_buf_t* buffer) {
    gui_theme_t* theme  = get_theme();
    float        x      = state->position.x0 + 1;
    float        y      = state->position.y0;
    float        width  = state->position.x1 - state->position.x0 - 2;
    float        height = theme->menu.list_entry_height;
    float        text_y = y + ((height - theme->menu.text_height) / 2) + 1;
    gui_background_fill(buffer, theme, x, y, width, height);
    if (state->filter->category[0] != '\0') {
        char label[40];
        category_label(state->filter->category, label, sizeof(label));
        float chip = pax_text_size(theme->menu.text_font, theme->menu.text_height, label).x + 20;
        pax_simple_rect(buffer, theme->palette.color_highlight_primary, x, y, chip, height);
        pax_draw_text(buffer, theme->palette.color_background, theme->menu.text_font, theme->menu.text_height, x + 10,
                      text_y, label);
        x     += chip + 8;
        width -= chip + 8;
    }
    pax_outline_rect(buffer, theme->palette.color_highlight_primary, x, y, width, height - 1);
    float       tx     = x + 8;
    char const* prompt = "Search: ";
    pax_draw_text(buffer, theme->palette.color_foreground, theme->menu.text_font, theme->menu.text_height, tx, text_y,
                  prompt);
    tx += pax_text_size(theme->menu.text_font, theme->menu.text_height, prompt).x;
    pax_draw_text(buffer, theme->palette.color_foreground, theme->menu.text_font, theme->menu.text_height, tx, text_y,
                  state->filter->query);
    tx += pax_text_size(theme->menu.text_font, theme->menu.text_height, state->filter->query).x;
    pax_simple_rect(buffer, theme->palette.color_foreground, tx + 1, text_y, 2, theme->menu.text_height);
    char   count[32];
    size_t all = 0;  // The apps in the category (or all apps)
    for (size_t i = 0; i < state->app_count; i++) {
        app_t* app = state->apps[i];
        if (app != NULL && app->slug != NULL && app->name != NULL &&
            app_in_category(app, state->filter->category[0] != '\0' ? state->filter->category : NULL)) {
            all++;
        }
    }
    snprintf(count, sizeof(count), "%u of %u", (unsigned)state->shown, (unsigned)all);
    pax_right_text(buffer, theme->palette.color_foreground, theme->menu.text_font, theme->menu.text_height,
                   x + width - 8, text_y, count);
}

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

    // How full AppFS is shows in the header
    char* right = state->footer_right_text[slot];
    snprintf(right, sizeof(state->footer_right_text[slot]), "%s",
             footer_type == APP_MENU_FOOTER_TYPE_UNAVAILABLE ? "" : "⏎ Start app");
    // Next to all F-keys there is no room for it on small displays
    state->footer_right[slot][0] = (gui_element_icontext_t){NULL, FOOTER_TEXT(right, "")};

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
    if (filter_active(state)) {
        left[0] = (gui_element_icontext_t){get_icon(ICON_ESC), "Clear"};
    }
    // F6 (the purple diamond) picks a category. Next to all six other keys there is room for a short label on narrow
    // displays (the WHY2025 badge's 720 pixels) and none on small ones.
    bool narrow = pax_buf_get_width(display_get_buffer()) < 800;
    if (count < 6 || !FOOTER_TEXT(false, true)) {
        left[count] = (gui_element_icontext_t){get_icon(ICON_F6),
                                               FOOTER_TEXT(count >= 6 && narrow ? "Cat." : "Category", "Cat.")};
        count++;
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
    if (full && filter_active(state)) {
        draw_search_bar(state, buffer);
    }
    if (full && selected_app(screen) == NULL) {
        gui_theme_t* theme = get_theme();
        char         text[64];
        if (filter_active(state)) {
            snprintf(text, sizeof(text), state->filter->query[0] != '\0' ? "No apps match \"%s\"" : "No apps",
                     state->filter->query);
        } else {
            strlcpy(text, "No apps installed", sizeof(text));
        }
        pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font, theme->footer.text_height,
                      state->position.x0 + 8, state->position.y0 + search_bar_height(state) + 8, text);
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

// F3: favorite, Fn+F3: start automatically (one app at most). The rows are updated in place.
static gui_screen_input_t toggle_flag(gui_screen_t* screen, app_t* app, bool autostart) {
    if (autostart) {
        app->autostart = !app->autostart;
        app_autostart_set(app->autostart ? app->slug : NULL);
    } else {
        app->favorite = !app->favorite;
        app_favorite_set(app->slug, app->favorite);
    }
    for (size_t i = 0; pgui_child_get(screen->root, i) != NULL; i++) {
        pgui_elem_t* item  = pgui_child_get(screen->root, i);
        app_t*       other = pgui_get_userdata(item);
        if (autostart && other != app) {
            other->autostart = false;  // Another app no longer starts automatically
        }
        update_right_text(item);
    }
    return GUI_SCREEN_INPUT_HANDLED;
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    apps_screen_t* state = screen->user_ctx;
    if (search_type(state, event)) {
        apply_filter(screen);
        return GUI_SCREEN_INPUT_REDRAW;
    }
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_BACKSPACE: {
            size_t length = strlen(state->filter->query);
            if (length == 0) {
                return GUI_SCREEN_INPUT_HANDLED;
            }
            state->filter->query[length - 1] = '\0';
            apply_filter(screen);
            return GUI_SCREEN_INPUT_REDRAW;
        }
        case BSP_INPUT_NAVIGATION_KEY_ESC:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
            // Esc clears the search first, then the category, and only then leaves
            if (state->filter->query[0] != '\0') {
                state->filter->query[0] = '\0';
            } else if (state->filter->category[0] != '\0') {
                state->filter->category[0] = '\0';
            } else {
                break;
            }
            apply_filter(screen);
            return GUI_SCREEN_INPUT_REDRAW;
        case BSP_INPUT_NAVIGATION_KEY_F6:
        case BSP_INPUT_NAVIGATION_KEY_SUPER:
            if (pick_category(state)) {
                apply_filter(screen);
            }
            return GUI_SCREEN_INPUT_REDRAW;
        default:
            break;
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

void menu_apps(void) {
    gui_theme_t* theme  = get_theme();
    pax_buf_t*   buffer = display_get_buffer();

#if defined(GAMEPAD_UI)
    static gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_MENU " Details"},
                                                    {NULL, MCH2022_SYM_SELECT " Remove"}};
    static gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Start"}};
#endif

    statusbar_show_appfs(true);
    size_t        saved_position = 0;
    int           result         = APPS_RESULT_RELOAD;
    apps_filter_t filter         = {0};
    while (result == APPS_RESULT_RELOAD) {
        app_t** apps = calloc(MAX_NUM_APPS, sizeof(app_t*));
        if (apps == NULL) {
            statusbar_show_appfs(false);
            return;
        }
        size_t number_of_apps = create_list_of_apps(apps, MAX_NUM_APPS);
        qsort(apps, number_of_apps, sizeof(app_t*), compare_apps_by_name);

        apps_screen_t state = {
            .position  = menu_calc_position(buffer, theme),
            .apps      = apps,
            .app_count = number_of_apps,
            .filter    = &filter,
        };
        pgui_elem_t* list = create_filtered_list(&state);
        if (list == NULL) {
            free_list_of_apps(apps, MAX_NUM_APPS);
            free(apps);
            statusbar_show_appfs(false);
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

        gui_screen_t screen = {
            .root         = list,
            .header       = ((gui_element_icontext_t[]){{get_icon(ICON_APPS), "Apps"}}),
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
            .reserve_top  = search_bar_height(&state),
            .on_input     = on_input,
            .on_draw      = on_draw,
            .user_ctx     = &state,
        };
        result = gui_screen_run(&screen);

        // The filter may have put another list in the screen
        list           = screen.root;
        saved_position = pgui_child_get(list, 0) != NULL ? (size_t)pgui_get_selection(list) : 0;
        pgui_delete_recursive(list);
        free_list_of_apps(apps, MAX_NUM_APPS);
        free(apps);
    }
    statusbar_show_appfs(false);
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
