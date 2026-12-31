#include "home.h"
#include <string.h>
#include <sys/unistd.h>
#include <time.h>
#include "addon.h"
#include "app_management.h"
#include "apps.h"
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/power.h"
#include "bsp/usb_device.h"
#include "charging_mode.h"
#include "common/device.h"
#include "common/display.h"
#include "common/theme.h"
#include "coprocessor_management.h"
#include "device_information.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "gui_background.h"
#include "gui_elements.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icon_provisioning.h"
#include "icons.h"
#include "information.h"
#include "lora.h"
#include "menu/menu_helpers.h"
#include "menu/menu_repository_client_categories.h"
#include "menu/message_dialog.h"
#include "menu/nametag.h"
#include "menu/screen_run.h"
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
#include "menu/menu_plugins.h"
#include "plugin_manager.h"
#endif
#include "esp_wifi.h"
#include "menu_repository_client_categories.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"
#include "radio_ota.h"
#include "sensors.h"
#include "settings.h"
#include "tools.h"
#include "usb_device.h"

static const char TAG[] = "home menu";

extern bool           wifi_stack_get_initialized(void);
extern bool           wifi_stack_get_version_mismatch(void);
extern bool           wifi_stack_get_task_done(void);
extern lora_handle_t* lora_get_handle(void);

typedef enum {
    ACTION_NONE,
    ACTION_RADIO_OTA,
    ACTION_DOWNLOAD_ICONS,
    ACTION_APPS,
    ACTION_NAMETAG,
    ACTION_REPOSITORY,
    ACTION_SETTINGS,
    ACTION_TOOLS,
    ACTION_INFORMATION,
    ACTION_USB_MODE,
    ACTION_SENSORS,
    ACTION_FAVORITE_APP = 0x100,  // + index in favorites
} menu_home_action_t;

#define MAX_HOME_FAVORITES 32
#define HOME_REBUILD       1  // gui_screen_run() result: read the favorites again

static void toggle_usb_mode(void) {
    if (bsp_usb_device_mode_get() == BSP_USB_MODE_DEVICE) {
        busy_dialog(get_icon(ICON_USB), "USB mode", "Debug mode", true);
        bsp_usb_device_mode_set(BSP_USB_MODE_DEBUG);
        usb_resume_log_output();
        vTaskDelay(pdMS_TO_TICKS(1000));
    } else {
        busy_dialog(get_icon(ICON_USB), "USB mode", "BadgeLink mode", true);
        bsp_usb_device_mode_set(BSP_USB_MODE_DEVICE);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

static void execute_action(menu_home_action_t action) {
    pax_buf_t*   fb    = display_get_buffer();
    gui_theme_t* theme = get_theme();
    switch (action) {
        case ACTION_RADIO_OTA:
            radio_ota_update();
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
            plugin_manager_shutdown();
#endif
            esp_restart();
            break;
        case ACTION_DOWNLOAD_ICONS:
            download_icons(true);
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
            plugin_manager_shutdown();
#endif
            esp_restart();
            break;
        case ACTION_APPS:
            menu_apps();
            break;
        case ACTION_NAMETAG:
            menu_nametag(fb, theme);
            break;
        case ACTION_REPOSITORY:
            menu_repository_client_categories();
            break;
        case ACTION_SETTINGS:
            menu_settings();
            break;
        case ACTION_TOOLS:
            menu_tools();
            break;
        case ACTION_INFORMATION:
            menu_information();
            break;
        case ACTION_USB_MODE:
            toggle_usb_mode();
            break;
        case ACTION_SENSORS:
            menu_sensors();
            break;
        default:
            break;
    }
}

static void describe_addon(addon_location_t location, char* description, size_t description_size) {
    addon_descriptor_t* descriptor = addon_get_descriptor(location);
    if (descriptor) {
        const char* location_str = location == ADDON_LOCATION_INTERNAL ? "Internal" : "CATT";
        switch (descriptor->descriptor_type) {
            case ADDON_TYPE_UNINITIALIZED:
                snprintf(&description[strlen(description)], description_size - strlen(description),
                         "%s add-on: uninitialized add-on detected\r\n", location_str);
                break;
            case ADDON_TYPE_BINARY_SAO:
                snprintf(&description[strlen(description)], description_size - strlen(description), "%s add-on: %s\r\n",
                         location_str, descriptor->binary_sao.name);
                break;
            case ADDON_TYPE_JSON:
                snprintf(&description[strlen(description)], description_size - strlen(description),
                         "%s add-on: (json descriptor)\r\n", location_str);
                break;
            case ADDON_TYPE_HEXPANSION:
                snprintf(&description[strlen(description)], description_size - strlen(description), "%s add-on: %s\r\n",
                         location_str, descriptor->catt.name);
                break;
            case ADDON_TYPE_CATT:
                snprintf(&description[strlen(description)], description_size - strlen(description), "%s add-on: %s\r\n",
                         location_str, descriptor->catt.name);
                break;
            default:
                break;
        }
    }
}

static void describe_addons(char* description, size_t description_size) {
    describe_addon(ADDON_LOCATION_INTERNAL, description, description_size);
    describe_addon(ADDON_LOCATION_CATT, &description[strlen(description)], description_size - strlen(description));
}

typedef struct {
    bool          provisioned;
    bool          name_match;
    bool          power_button_latch;
    app_t*        favorites[MAX_HOME_FAVORITES];
    size_t        favorite_count;
    gui_screen_t* screen;
} home_state_t;

// The status line under the grid: radio, provisioning and add-on messages (redrawn every time, as before)
static void draw_status(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    (void)full;
    home_state_t* state       = screen->user_ctx;
    bool          provisioned = state->provisioned;
    bool          name_match  = state->name_match;
    gui_theme_t*  theme       = get_theme();
    pax_vec2_t    position    = menu_calc_position(buffer, theme);
    if (wifi_stack_get_task_done()) {
        if (pax_buf_get_height(buffer) >= 480) {
            gui_background_fill(buffer, theme, position.x0,
                                pax_buf_get_height(buffer) - theme->footer.height - theme->footer.vertical_margin - 18 * 3,
                                pax_buf_get_width(buffer) - position.x0 * 2, 18 * 2);
            if (wifi_stack_get_version_mismatch()) {
                pax_draw_text(
                    buffer, 0xFF999900, theme->footer.text_font, 16, position.x0,
                    pax_buf_get_height(buffer) - theme->footer.height - theme->footer.vertical_margin - 18 * 3,
                    "Radio firmware version mismatch, WiFi still works but LoRa might not until you "
                    "update.\r\nYou can update the radio using the 'Update radio' button.");
            } else if (!wifi_stack_get_initialized()) {
                pax_draw_text(
                    buffer, 0xFFFF0000, theme->footer.text_font, 16, position.x0,
                    pax_buf_get_height(buffer) - theme->footer.height - theme->footer.vertical_margin - 18 * 3,
                    "Radio communication error!\r\nPlease flash the radio firmware using the recovery website.");
            } else {
                lora_protocol_status_params_t status = {0};
                esp_err_t res = device_has_lora() ? lora_get_status(lora_get_handle(), &status) : ESP_OK;
                if (res != ESP_OK || status.errors > 0) {
                    pax_draw_text(
                        buffer, 0xFFFF0000, theme->footer.text_font, 16, position.x0,
                        pax_buf_get_height(buffer) - theme->footer.height - theme->footer.vertical_margin - 18 * 3,
                        "LoRa radio fault detected!");
                } else if (device_has_provisioning() && !provisioned) {
                    pax_draw_text(
                        buffer, 0xFF0000FF, theme->footer.text_font, 16, position.x0,
                        pax_buf_get_height(buffer) - theme->footer.height - theme->footer.vertical_margin - 18 * 3,
                        "Device not provisioned!\r\nPlease contact the manufacturer.");
                } else if (device_has_provisioning() && !name_match) {
                    pax_draw_text(
                        buffer, 0xFF0000FF, theme->footer.text_font, 16, position.x0,
                        pax_buf_get_height(buffer) - theme->footer.height - theme->footer.vertical_margin - 18 * 3,
                        "Device type mismatch!\r\nPlease contact the manufacturer.");
                } else {
                    char description[256] = {0};
                    describe_addons(description, sizeof(description));

                    pax_draw_text(
                        buffer, 0xFF000000, theme->footer.text_font, 16, position.x0,
                        pax_buf_get_height(buffer) - theme->footer.height - theme->footer.vertical_margin - 18 * 3,
                        description);
                }
            }
        }
    }
}

static void keyboard_backlight(void) {
    uint8_t brightness;
    bsp_input_get_backlight_brightness(&brightness);
    if (brightness != 100) {
        brightness = 100;
    } else {
        brightness = 0;
    }
    printf("Keyboard brightness: %u%%\r\n", brightness);
    bsp_input_set_backlight_brightness(brightness);
}

static void display_backlight(void) {
    uint8_t brightness;
    bsp_display_get_backlight_brightness(&brightness);
    brightness += 5;
    if (brightness > 100) {
        brightness = 10;
    }
    printf("Display brightness: %u%%\r\n", brightness);
    bsp_display_set_backlight_brightness(brightness);
}

static void is_provisioned(bool* out_provisioned, bool* out_name_match) {
    device_identity_t identity = {0};
    esp_err_t         res      = read_device_identity(&identity);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read device identity: %s", esp_err_to_name(res));
        return;
    }
    *out_provisioned       = strlen(identity.name) > 0;
    char expected_name[32] = {0};
    bsp_device_get_name(expected_name, sizeof(expected_name) - 1);
    *out_name_match = strcmp(identity.name, expected_name) == 0;
}

// Accept on the grid: start the selected favorite or run the selected action
static void on_accept(pgui_elem_t* container) {
    home_state_t* state = pgui_get_userdata(container);
    pgui_elem_t*  item  = pgui_child_get(container, pgui_get_selection(container));
    if (item == NULL) {
        return;
    }
    uintptr_t action = (uintptr_t)pgui_get_userdata(item);
    if (action >= ACTION_FAVORITE_APP) {
        menu_apps_start(state->favorites[action - ACTION_FAVORITE_APP]);
    } else {
        execute_action((menu_home_action_t)action);
    }
    // Favorites can be added or removed in Apps and Repository
    if (action >= ACTION_FAVORITE_APP || action == ACTION_APPS || action == ACTION_REPOSITORY) {
        gui_screen_exit(state->screen, HOME_REBUILD);
    }
}

// Screen-level keys. Everything handled here gets a full redraw afterwards, as before. The back keys (Esc, F1, B,
// Home) are swallowed: Home is the top level.
static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    home_state_t* state = screen->user_ctx;
    if (event->type == INPUT_EVENT_TYPE_ACTION && event->args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON) {
        if (event->args_action.state) {
            state->power_button_latch = true;
        } else if (state->power_button_latch) {
            state->power_button_latch = false;
            charging_mode(display_get_buffer(), get_theme());
            return GUI_SCREEN_INPUT_REDRAW;
        }
        return GUI_SCREEN_INPUT_HANDLED;
    }
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION) {
        return GUI_SCREEN_INPUT_PASS;
    }
    bsp_input_event_args_navigation_t const* nav = &event->args_navigation;
    switch (nav->key) {
        case BSP_INPUT_NAVIGATION_KEY_ESC:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
        case BSP_INPUT_NAVIGATION_KEY_HOME:
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_F1:
        case BSP_INPUT_NAVIGATION_KEY_F2:
        case BSP_INPUT_NAVIGATION_KEY_F3:
        case BSP_INPUT_NAVIGATION_KEY_F4:
        case BSP_INPUT_NAVIGATION_KEY_START:
        case BSP_INPUT_NAVIGATION_KEY_MENU:
        case BSP_INPUT_NAVIGATION_KEY_F5:
        case BSP_INPUT_NAVIGATION_KEY_F6:
        case BSP_INPUT_NAVIGATION_KEY_SUPER:
            break;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
    if (!nav->state) {
        return GUI_SCREEN_INPUT_HANDLED;
    }
    switch (nav->key) {
        case BSP_INPUT_NAVIGATION_KEY_F1:
            if (nav->modifiers & BSP_INPUT_MODIFIER_CTRL_L) {
                toggle_usb_mode();
            }
            break;
        case BSP_INPUT_NAVIGATION_KEY_F2:
            execute_action(ACTION_TOOLS);
            break;
        case BSP_INPUT_NAVIGATION_KEY_F3:
            execute_action(ACTION_INFORMATION);
            break;
        case BSP_INPUT_NAVIGATION_KEY_F4:
        case BSP_INPUT_NAVIGATION_KEY_START:
            if (nav->modifiers & BSP_INPUT_MODIFIER_FUNCTION) {
                keyboard_backlight();
            }
            break;
        case BSP_INPUT_NAVIGATION_KEY_MENU:
        case BSP_INPUT_NAVIGATION_KEY_F5:
            if (nav->modifiers & BSP_INPUT_MODIFIER_FUNCTION) {
                display_backlight();
            } else {
                execute_action(ACTION_SETTINGS);
            }
            break;
        case BSP_INPUT_NAVIGATION_KEY_F6:
            if (nav->modifiers & BSP_INPUT_MODIFIER_FUNCTION) {
                busy_dialog(get_icon(ICON_SYSTEM_UPDATE), "Coprocessor update", "Stopping WiFi...", false);
                esp_wifi_stop();
                bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
                busy_dialog(get_icon(ICON_SYSTEM_UPDATE), "Coprocessor update", "Starting forced update...", false);
                coprocessor_flash(true);
            } else {
                execute_action(ACTION_USB_MODE);
            }
            break;
        case BSP_INPUT_NAVIGATION_KEY_SUPER:
            execute_action(ACTION_APPS);
            gui_screen_exit(screen, HOME_REBUILD);
            return GUI_SCREEN_INPUT_HANDLED;
        default:
            break;
    }
    return GUI_SCREEN_INPUT_REDRAW;
}

static void build_menu(menu_t* menu, home_state_t* state) {
    menu_initialize(menu);
    // The favorite apps first
    for (size_t i = 0; i < state->favorite_count; i++) {
        app_t* app = state->favorites[i];
        menu_insert_item_icon(menu, app->name, NULL, (void*)(ACTION_FAVORITE_APP + i), -1,
                              app->icon != NULL ? app->icon : get_icon(ICON_APPS));
    }
    menu_insert_item_icon(menu, "Apps", NULL, (void*)ACTION_APPS, -1, get_icon(ICON_APPS));
    if (access("/sd/nametag.png", F_OK) == 0 || access("/int/nametag.png", F_OK) == 0) {
        menu_insert_item_icon(menu, "Nametag", NULL, (void*)ACTION_NAMETAG, -1, get_icon(ICON_BADGE));
    }
    menu_insert_item_icon(menu, "Repository", NULL, (void*)ACTION_REPOSITORY, -1, get_icon(ICON_STOREFRONT));
    menu_insert_item_icon(menu, "Settings", NULL, (void*)ACTION_SETTINGS, -1, get_icon(ICON_SETTINGS));
    if (wifi_stack_get_version_mismatch()) {
        menu_insert_item_icon(menu, "Update radio", NULL, (void*)ACTION_RADIO_OTA, -1, get_icon(ICON_SYSTEM_UPDATE));
    }
    if (get_icons_missing()) {
        menu_insert_item_icon(menu, "Download icons", NULL, (void*)ACTION_DOWNLOAD_ICONS, -1,
                              get_icon(ICON_DOWNLOADING));
    }
    if (menu_sensors_available()) {
        menu_insert_item_icon(menu, "Sensors", NULL, (void*)ACTION_SENSORS, -1, get_icon(ICON_INFO));
    }
}

void menu_home(void) {
    home_state_t state = {0};
    is_provisioned(&state.provisioned, &state.name_match);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_MENU " Settings"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Select"}};
#elif defined(CONFIG_BSP_TARGET_CDC_BADGE)
    // Digit keys as function keys, the icons show the key labels
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_F2), "Tools"},
                                             {get_icon(ICON_F3), "Info"},
                                             {get_icon(ICON_F5), "Settings"}};
    gui_element_icontext_t footer_right[] = {{NULL, "2/8 Move  YES Select"}};
#elif defined(CONFIG_BSP_TARGET_HACKADAY2025)
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_F2), "Tools"},
                                             {get_icon(ICON_F3), "Info"},
                                             {get_icon(ICON_F5), "Settings"},
                                             {NULL, " Ctrl+"},
                                             {get_icon(ICON_F1), "USB"}};
    gui_element_icontext_t footer_right[] = {{NULL, "⏎ Select"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_F2), "Tools"},
                                             {get_icon(ICON_F3), FOOTER_TEXT("Information", "Info")},
                                             {get_icon(ICON_F5), "Settings"},
                                             {get_icon(ICON_F6), FOOTER_TEXT("USB mode", "USB")}};
    gui_element_icontext_t footer_right[] = {{NULL, FOOTER_TEXT("↑ / ↓ / ← / → | ⏎ Select", "⏎ Select")}};
#endif

    gui_screen_t screen = {
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_HOME), "Home"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
        .on_input           = on_input,
        .on_draw            = draw_status,
        .user_ctx           = &state,
    };
    state.screen = &screen;

    uintptr_t selected = ACTION_NONE;
    while (1) {  // Home never leaves; it only leaves the screen to build the menu again
        free_list_of_apps(state.favorites, state.favorite_count);
        state.favorite_count = menu_apps_get_favorites(state.favorites, MAX_HOME_FAVORITES);

        menu_t menu = {0};
        build_menu(&menu, &state);
        for (size_t i = 0; i < menu_get_length(&menu); i++) {
            if ((uintptr_t)menu_get_callback_args(&menu, i) == selected) {
                menu_set_position(&menu, i);  // Keep the selection on the same item
            }
        }
#if defined(CONFIG_BSP_TARGET_KAMI) || defined(CONFIG_BSP_TARGET_CDC_BADGE)
        pgui_elem_t* items = gui_menu_build(&menu, false);
        gui_list_set_horizontal_keys(items, true);  // Left/Right step through the list too, as before
#else
        pgui_elem_t* items = gui_menu_build(&menu, true);
#endif
        menu_free(&menu);
        pgui_set_callback(items, on_accept);
        pgui_set_userdata(items, &state);

        screen.root = items;
        gui_screen_run(&screen);

        selected = (uintptr_t)pgui_get_userdata(pgui_child_get(items, pgui_get_selection(items)));
        pgui_delete_recursive(items);  // Before the favorites are freed: the tiles use their icons
    }
}
