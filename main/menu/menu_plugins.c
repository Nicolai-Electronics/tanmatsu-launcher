// SPDX-License-Identifier: MIT
// Plugin management menu

#include "menu_plugins.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "esp_log.h"
#include "fastopen.h"
#include "gui_elements.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "menu/screen_run.h"
#include "pax_codecs.h"
#include "pax_gfx.h"
#include "pax_types.h"
#include "plugin_manager.h"

static const char* TAG = "menu_plugins";

#define SERVICE_REFRESH_MS 200  // Status bar refresh while a service runs (its status widget may change)

typedef struct {
    plugin_discovery_info_t* plugins;
    size_t                   count;
    pax_buf_t**              icons;  // Per plugin: its own icon, or NULL (the default icon is shown)
    pax_vec2_t               position;
} plugins_screen_t;

static gui_element_icontext_t footer_left[]  = {{NULL, "Back"}, {NULL, "Load"}};
static gui_element_icontext_t footer_right[] = {{NULL, "Auto[A]"}};

static pax_buf_t* load_plugin_icon(const char* plugin_path) {
    char icon_path[512];
    snprintf(icon_path, sizeof(icon_path), "%s/icon32.png", plugin_path);
    FILE* fd = fastopen(icon_path, "rb");
    if (fd == NULL) return NULL;
    pax_buf_t* icon = calloc(1, sizeof(pax_buf_t));
    if (icon != NULL) {
        if (!pax_decode_png_fd(icon, fd, PAX_BUF_32_8888ARGB, 0)) {
            free(icon);
            icon = NULL;
        }
    }
    fastclose(fd);
    return icon;
}

// Frees the plugin icons (not the shared default icon)
static void free_icons(pax_buf_t** icons, size_t count) {
    for (size_t i = 0; icons != NULL && i < count; i++) {
        if (icons[i] != NULL) {
            pax_buf_destroy(icons[i]);
            free(icons[i]);
        }
    }
    free(icons);
}

// "[*] Name [Type] [A]": [*] loaded, [A] starts automatically
static void plugin_label(plugin_discovery_info_t const* plugin, char* label, size_t size) {
    const char* type_str = "";
    switch (plugin->type) {
        case PLUGIN_TYPE_MENU:
            type_str = "[Menu]";
            break;
        case PLUGIN_TYPE_SERVICE:
            type_str = "[Svc]";
            break;
        case PLUGIN_TYPE_HOOK:
            type_str = "[Hook]";
            break;
    }
    snprintf(label, size, "%s%s %s%s", plugin->is_loaded ? "[*] " : "[ ] ", plugin->name, type_str,
             plugin_manager_get_autostart(plugin->slug) ? " [A]" : "");
}

static void update_label(pgui_elem_t* item, plugin_discovery_info_t const* plugin) {
    char label[80];
    plugin_label(plugin, label, sizeof(label));
    gui_item_set_label(item, label);
}

static int refresh_interval(void) {
    return plugin_manager_has_running_services() ? SERVICE_REFRESH_MS : 0;
}

static void on_draw(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    plugins_screen_t* state = screen->user_ctx;
    if (full && state->count == 0) {
        gui_theme_t* theme = get_theme();
        pax_draw_text(buffer, theme->palette.color_foreground, theme->menu.text_font, theme->menu.text_height,
                      state->position.x0, state->position.y0,
                      "No plugins found.\nPlace plugins in /sd/plugins/ or /int/plugins/");
    }
}

// Loads or unloads the plugin (a service is also started)
static void toggle_loaded(plugin_discovery_info_t* plugin) {
    if (plugin->is_loaded) {
        plugin_context_t* ctx = plugin_manager_get_by_slug(plugin->slug);
        if (ctx != NULL) {
            if (plugin_manager_unload(ctx)) {
                plugin->is_loaded = false;
            } else {
                message_dialog(get_icon(ICON_ERROR), "Error", "Failed to unload plugin", "OK");
            }
        }
    } else {
        plugin_context_t* ctx = plugin_manager_load(plugin->path);
        if (ctx != NULL) {
            plugin->is_loaded = true;
            if (plugin->type == PLUGIN_TYPE_SERVICE) {
                plugin_manager_start_service(ctx);
            }
        } else {
            message_dialog(get_icon(ICON_ERROR), "Error", "Failed to load plugin", "OK");
        }
    }
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    plugins_screen_t* state = screen->user_ctx;
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    bsp_input_navigation_key_t key = event->args_navigation.key;
    if (key != BSP_INPUT_NAVIGATION_KEY_RETURN && key != BSP_INPUT_NAVIGATION_KEY_F2 &&
        key != BSP_INPUT_NAVIGATION_KEY_F3) {
        return GUI_SCREEN_INPUT_PASS;
    }
    pgui_elem_t* item  = pgui_child_get(screen->root, pgui_get_selection(screen->root));
    size_t       index = item != NULL ? (size_t)(uintptr_t)pgui_get_userdata(item) : state->count;
    if (index >= state->count) {
        return GUI_SCREEN_INPUT_HANDLED;
    }
    plugin_discovery_info_t* plugin = &state->plugins[index];
    gui_screen_input_t       result = GUI_SCREEN_INPUT_HANDLED;
    if (key == BSP_INPUT_NAVIGATION_KEY_F3) {
        bool autostart = plugin_manager_get_autostart(plugin->slug);
        if (!plugin_manager_set_autostart(plugin->slug, !autostart)) {
            ESP_LOGE(TAG, "Failed to change auto-start of plugin %s", plugin->slug);
        }
    } else {
        toggle_loaded(plugin);
        result = GUI_SCREEN_INPUT_REDRAW;  // after a dialog, and the status bar may show a widget now
    }
    update_label(item, plugin);
    screen->refresh_ms = refresh_interval();
    return result;
}

static void on_refresh(gui_screen_t* screen) {
    screen->refresh_ms = refresh_interval();
}

void menu_plugins(void) {
    pax_buf_t*   buffer = display_get_buffer();
    gui_theme_t* theme  = get_theme();

    ESP_LOGI(TAG, "Entering plugins menu");

    footer_left[0].icon  = get_icon(ICON_F1);
    footer_left[1].icon  = get_icon(ICON_F2);
    footer_right[0].icon = get_icon(ICON_F3);

    plugins_screen_t state = {.position = menu_calc_position(buffer, theme)};
    state.count            = plugin_manager_discover(&state.plugins);

    pgui_elem_t* list = gui_list_new();
    state.icons       = state.count > 0 ? calloc(state.count, sizeof(pax_buf_t*)) : NULL;
    if (list == NULL || (state.count > 0 && state.icons == NULL)) {
        if (list != NULL) pgui_delete_recursive(list);
        free(state.icons);
        plugin_manager_free_discovery(state.plugins, state.count);
        return;
    }
    for (size_t i = 0; i < state.count; i++) {
        char label[80];
        plugin_label(&state.plugins[i], label, sizeof(label));
        state.icons[i]    = load_plugin_icon(state.plugins[i].path);
        pgui_elem_t* item = gui_list_item_new(label, state.icons[i] != NULL ? state.icons[i] : get_icon(ICON_EXTENSION));
        if (item == NULL) {
            continue;
        }
        pgui_set_userdata(item, (void*)(uintptr_t)i);
        pgui_child_append(list, item);
    }
    if (pgui_child_get(list, 0) != NULL) {
        gui_container_select(list, 0);
    }

    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_EXTENSION), "Plugins"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = state.count > 0 ? 2 : 1,
        .footer_right       = footer_right,
        .footer_right_count = state.count > 0 ? 1 : 0,
        .refresh_ms         = refresh_interval(),
        .on_input           = on_input,
        .on_refresh         = on_refresh,
        .on_draw            = on_draw,
        .user_ctx           = &state,
    };
    gui_screen_run(&screen);

    pgui_delete_recursive(list);
    free_icons(state.icons, state.count);
    plugin_manager_free_discovery(state.plugins, state.count);
    ESP_LOGI(TAG, "Exiting plugins menu");
}
