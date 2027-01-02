#include "menu_repository_client_categories.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "bsp/input.h"
#include "cJSON.h"
#include "common/display.h"
#include "common/theme.h"
#include "device_settings.h"
#include "esp_log.h"
#include "filesystem_utils.h"
#include "gui_elements.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/list_search.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "menu/screen_run.h"
#include "menu_repository_client.h"
#include "message_dialog.h"
#include "nvs_settings_repository.h"
#include "pax_types.h"
#include "repository_client.h"
#include "wifi_connection.h"

extern bool wifi_stack_get_initialized(void);

static const char* TAG = "Repository client";

repository_json_data_t categories = {0};

// Each item's userdata is its category as the API names it (NULL: all categories)
static pgui_elem_t* create_categories_list(cJSON* json_categories) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return NULL;
    }
    pgui_child_append(list, gui_list_item_new("All categories", NULL));

    cJSON* entry_obj;
    if (!cJSON_IsArray(json_categories)) {
        ESP_LOGE(TAG, "Result from server was not an array");
        return list;
    }
    cJSON_ArrayForEach(entry_obj, json_categories) {
        if (!cJSON_IsString(entry_obj)) {
            ESP_LOGE(TAG, "Skipped item because it was not a string");
            continue;
        }
        char* category = entry_obj->valuestring;
        if (strlen(category) < 1) {
            continue;
        }

        // Temporary way for adjusting name due to repository api limitation
        char label[64] = "";
        snprintf(label, sizeof(label), "%s", category);
        label[0] = toupper(label[0]);
        for (size_t i = 0; i < strlen(label); i++) {
            if (label[i] == '_') {
                label[i] = ' ';
            }
        }

        pgui_elem_t* item = gui_list_item_new(label, NULL);
        if (item != NULL) {
            pgui_set_userdata(item, category);
            pgui_child_append(list, item);
        }
    }
    return list;
}

#define CATEGORIES_RESULT_OPEN   1  // Leave the screen to show the projects of the selected category
#define CATEGORIES_RESULT_SEARCH 2  // Typing: leave the screen to search all projects

static char first_key[LIST_SEARCH_SIZE];  // What was typed on this screen, to begin the search with

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    first_key[0] = '\0';
    if (list_search_type(first_key, sizeof(first_key), event)) {
        gui_screen_exit(screen, CATEGORIES_RESULT_SEARCH);
        return GUI_SCREEN_INPUT_HANDLED;
    }
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_ESC:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
            gui_screen_exit(screen, GUI_SCREEN_RESULT_BACK);
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_RETURN:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
        case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS:
            gui_screen_exit(screen, CATEGORIES_RESULT_OPEN);
            return GUI_SCREEN_INPUT_HANDLED;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
}

void menu_repository_client_categories(void) {
    busy_dialog(get_icon(ICON_STOREFRONT), "Repository", "Connecting to WiFi...", true);

    if (!wifi_stack_get_initialized()) {
        ESP_LOGE(TAG, "WiFi stack not initialized");
        message_dialog(get_icon(ICON_STOREFRONT), HEADER_TITLE("Something went wrong", "Error"),
                       "WiFi stack not initialized", "Quit");
        return;
    }

    if (!wifi_connection_is_connected()) {
        if (wifi_connect_try_all() != ESP_OK) {
            ESP_LOGE(TAG, "Not connected to WiFi");
            message_dialog(get_icon(ICON_STOREFRONT), HEADER_TITLE("Something went wrong", "Error"),
                           "Failed to connect to WiFi network", "Quit");
            return;
        }
    }

    busy_dialog(get_icon(ICON_STOREFRONT), "Repository", "Downloading list of categories...", true);

    char server[128] = {0};
    nvs_settings_get_repo_server(server, sizeof(server), DEFAULT_REPO_SERVER);
    http_result_t result  = HTTP_RESULT_OTHER;
    bool          success = load_categories(server, &categories, &result);
    if (!success) {
        ESP_LOGE(TAG, "Failed to load categories (result=%d)", result);
        char msg[192];
        repository_describe_load_failure(msg, sizeof(msg), "categories", result);
        message_dialog(get_icon(ICON_STOREFRONT), HEADER_TITLE("Something went wrong", "Error"), msg, "Quit");
        return;
    }

    busy_dialog(get_icon(ICON_STOREFRONT), "Repository", "Rendering list of categories...", true);

#if defined(GAMEPAD_UI)
    static gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    static gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Select"}};
#else
    gui_element_icontext_t        footer_left[]  = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
    static gui_element_icontext_t footer_right[] = {{NULL, "↑ / ↓ | ⏎ Load projects"}};
#endif

    size_t position = 0;
    while (true) {
        pgui_elem_t* list = create_categories_list(categories.json);
        if (list == NULL) {
            break;
        }
        gui_container_select(list, position);

        gui_screen_t screen = {
            .root               = list,
            .header             = ((gui_element_icontext_t[]){{get_icon(ICON_STOREFRONT), "Repository"}}),
            .header_count       = 1,
            .footer_left        = footer_left,
            .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
            .footer_right       = footer_right,
            .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
            .home_is_back       = true,
            .on_input           = on_input,
        };
        int          screen_result = gui_screen_run(&screen);
        pgui_elem_t* selected      = pgui_child_get(list, pgui_get_selection(list));
        char*        category      = selected != NULL ? pgui_get_userdata(selected) : NULL;
        position                   = pgui_get_selection(list);
        pgui_delete_recursive(list);
        if (screen_result == CATEGORIES_RESULT_SEARCH) {
            menu_repository_client(NULL, first_key);  // Typing searches all categories
            continue;
        }
        if (screen_result != CATEGORIES_RESULT_OPEN) {
            break;
        }
        menu_repository_client(category, NULL);
    }
    free_repository_data_json(&categories);
}
