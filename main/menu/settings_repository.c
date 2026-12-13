#include "settings_repository.h"
#include <string.h>
#include "appfs_settings.h"
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "device_settings.h"
#include "freertos/idf_additions.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu/textedit.h"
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

static void render(pax_buf_t* buffer, gui_theme_t* theme, menu_t* menu, pax_vec2_t position, bool partial, bool icons) {
    if (!partial || icons) {
#if defined(CONFIG_BSP_TARGET_MCH2022)
        render_base_screen_statusbar(
            buffer, theme, !partial, !partial || icons, !partial,
            ((gui_element_icontext_t[]){{get_icon(ICON_STOREFRONT), "Repository settings"}}), 1,
            ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_B " Back"},
                                        {NULL, MCH2022_SYM_START " Reset"}}),
            2, ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_A " Edit"}}), 1);
#else
        render_base_screen_statusbar(
            buffer, theme, !partial, !partial || icons, !partial,
            ((gui_element_icontext_t[]){{get_icon(ICON_STOREFRONT), "Repository settings"}}), 1,
            ((gui_element_icontext_t[]){
                {get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}, {get_icon(ICON_F4), "Reset defaults"}}),
            3, ((gui_element_icontext_t[]){{NULL, "↑ / ↓ | ⏎ Edit setting"}}), 1);
#endif
    }

    menu_render(buffer, menu, position, theme, partial);
    display_blit_buffer(buffer);
}

static void menu_populate(menu_t* menu) {
    char server[REPO_SERVER_MAX_LEN]     = {0};
    char base_uri[REPO_BASE_URI_MAX_LEN] = {0};

    nvs_settings_get_repo_server(server, sizeof(server), DEFAULT_REPO_SERVER);
    nvs_settings_get_repo_base_uri(base_uri, sizeof(base_uri), DEFAULT_REPO_BASE_URI);

    size_t previous_position = menu_get_position(menu);
    while (menu_get_length(menu) > 0) {
        menu_remove_item(menu, 0);
    }

    uint8_t auto_cleanup = 0;
    appfs_settings_get_auto_cleanup(&auto_cleanup);
    uint8_t mismatch_reinstall = 0;
    appfs_settings_get_mismatch_reinstall(&mismatch_reinstall);
    uint8_t download_icons = DEFAULT_REPO_DOWNLOAD_ICONS;
    nvs_settings_get_u8(NVS_KEY_REPO_DOWNLOAD_ICONS, DEFAULT_REPO_DOWNLOAD_ICONS, &download_icons);

    menu_insert_item_value(menu, "Server", server, NULL, (void*)ACTION_SERVER, -1);
    menu_insert_item_value(menu, "Base URI", base_uri, NULL, (void*)ACTION_BASE_URI, -1);
#if !defined(CONFIG_BSP_TARGET_MCH2022)
    menu_insert_item_value(menu, "Download icons", download_icons ? "Enabled" : "Disabled", NULL,
                           (void*)ACTION_DOWNLOAD_ICONS, -1);
#endif
    menu_insert_item_value(menu, "Auto-cleanup AppFS", auto_cleanup ? "Enabled" : "Disabled", NULL,
                           (void*)ACTION_AUTO_CLEANUP, -1);
    menu_insert_item_value(menu, "On AppFS mismatch auto-reinstall", mismatch_reinstall ? "Enabled" : "Disabled", NULL,
                           (void*)ACTION_MISMATCH_REINSTALL, -1);

    if (previous_position >= menu_get_length(menu)) {
        previous_position = menu_get_length(menu) - 1;
    }
    menu_set_position(menu, previous_position);
}

static void edit_server(pax_buf_t* buffer, gui_theme_t* theme, menu_t* menu) {
    char server[REPO_SERVER_MAX_LEN] = {0};
    bool accepted                    = false;

    nvs_settings_get_repo_server(server, sizeof(server), DEFAULT_REPO_SERVER);
    menu_textedit(buffer, theme, "Server", server, sizeof(server), false, &accepted);
    if (accepted) {
        nvs_settings_set_repo_server(server);
        menu_populate(menu);
    }
}

static void edit_base_uri(pax_buf_t* buffer, gui_theme_t* theme, menu_t* menu) {
    char base_uri[REPO_BASE_URI_MAX_LEN] = {0};
    bool accepted                        = false;

    nvs_settings_get_repo_base_uri(base_uri, sizeof(base_uri), DEFAULT_REPO_BASE_URI);
    menu_textedit(buffer, theme, "Base URI", base_uri, sizeof(base_uri), false, &accepted);
    if (accepted) {
        nvs_settings_set_repo_base_uri(base_uri);
        menu_populate(menu);
    }
}

static void reset_defaults(menu_t* menu) {
    nvs_settings_set_repo_server(DEFAULT_REPO_SERVER);
    nvs_settings_set_repo_base_uri(DEFAULT_REPO_BASE_URI);
    appfs_settings_set_auto_cleanup(DEFAULT_APPFS_AUTO_CLEANUP);
    appfs_settings_set_mismatch_reinstall(DEFAULT_APPFS_MISMATCH_REINSTALL);
    nvs_settings_set_u8(NVS_KEY_REPO_DOWNLOAD_ICONS, DEFAULT_REPO_DOWNLOAD_ICONS);
    menu_populate(menu);
}

void menu_settings_repository(void) {
    pax_buf_t*    buffer            = display_get_buffer();
    gui_theme_t*  theme             = get_theme();
    QueueHandle_t input_event_queue = NULL;
    ESP_ERROR_CHECK(bsp_input_get_queue(&input_event_queue));

    menu_t menu = {0};
    menu_initialize(&menu);
    menu_populate(&menu);

    pax_vec2_t position = menu_calc_position(buffer, theme);

    render(buffer, theme, &menu, position, false, true);
    while (1) {
        bsp_input_event_t event;
        if (xQueueReceive(input_event_queue, &event, pdMS_TO_TICKS(1000)) == pdTRUE) {
            switch (event.type) {
                case INPUT_EVENT_TYPE_NAVIGATION: {
                    if (event.args_navigation.state) {
                        switch (event.args_navigation.key) {
                            case BSP_INPUT_NAVIGATION_KEY_ESC:
                            case BSP_INPUT_NAVIGATION_KEY_F1:
                            case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
                            case BSP_INPUT_NAVIGATION_KEY_HOME:
                                menu_free(&menu);
                                return;
                            case BSP_INPUT_NAVIGATION_KEY_UP:
                                menu_navigate_previous(&menu);
                                render(buffer, theme, &menu, position, true, false);
                                break;
                            case BSP_INPUT_NAVIGATION_KEY_DOWN:
                                menu_navigate_next(&menu);
                                render(buffer, theme, &menu, position, true, false);
                                break;
                            case BSP_INPUT_NAVIGATION_KEY_F4:
                            case BSP_INPUT_NAVIGATION_KEY_START:
                                reset_defaults(&menu);
                                render(buffer, theme, &menu, position, false, true);
                                break;
                            case BSP_INPUT_NAVIGATION_KEY_RETURN:
                            case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
                            case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS: {
                                menu_repo_settings_action_t action =
                                    (menu_repo_settings_action_t)menu_get_callback_args(&menu,
                                                                                        menu_get_position(&menu));
                                switch (action) {
                                    case ACTION_SERVER:
                                        edit_server(buffer, theme, &menu);
                                        break;
                                    case ACTION_BASE_URI:
                                        edit_base_uri(buffer, theme, &menu);
                                        break;
                                    case ACTION_AUTO_CLEANUP: {
                                        uint8_t current = 0;
                                        appfs_settings_get_auto_cleanup(&current);
                                        current = current ? 0 : 1;
                                        appfs_settings_set_auto_cleanup(current);
                                        menu_populate(&menu);
                                        break;
                                    }
                                    case ACTION_MISMATCH_REINSTALL: {
                                        uint8_t current = 0;
                                        appfs_settings_get_mismatch_reinstall(&current);
                                        current = current ? 0 : 1;
                                        appfs_settings_set_mismatch_reinstall(current);
                                        menu_populate(&menu);
                                        break;
                                    }
                                    case ACTION_DOWNLOAD_ICONS: {
                                        uint8_t current = DEFAULT_REPO_DOWNLOAD_ICONS;
                                        nvs_settings_get_u8(NVS_KEY_REPO_DOWNLOAD_ICONS, DEFAULT_REPO_DOWNLOAD_ICONS,
                                                            &current);
                                        current = current ? 0 : 1;
                                        nvs_settings_set_u8(NVS_KEY_REPO_DOWNLOAD_ICONS, current);
                                        menu_populate(&menu);
                                        break;
                                    }
                                    default:
                                        break;
                                }
                                render(buffer, theme, &menu, position, false, true);
                                break;
                            }
                            default:
                                break;
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        } else {
            render(buffer, theme, &menu, position, true, true);
        }
    }
}
