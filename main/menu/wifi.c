#include "wifi.h"
#include <string.h>
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "gui_elements.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "menu_wifi_info.h"
#include "message_dialog.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"
#include "wifi_connection.h"
#include "wifi_edit.h"
#include "wifi_scan.h"
#include "wifi_settings.h"

extern bool wifi_stack_get_initialized(void);

static wifi_ap_record_t connected_ap = {0};

static const char* get_current_connection_ssid(void) {
    bool        radio_initialized = wifi_stack_get_initialized();
    wifi_mode_t mode              = WIFI_MODE_NULL;
    if (radio_initialized && esp_wifi_get_mode(&mode) == ESP_OK) {
        if (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA) {
            if (wifi_connection_is_connected() && esp_wifi_sta_get_ap_info(&connected_ap) == ESP_OK) {
                return (char*)connected_ap.ssid;
            }
        }
    }
    return "";
}

// Whether we're connected to the network in this slot: there must be a connection, and both names must be set (when
// not connected the current name is empty, which must not match a network without a name)
static bool update_connected(uint8_t index) {
    bool            connected = false;
    wifi_settings_t settings  = {0};
    if (wifi_settings_get(index, &settings) == ESP_OK) {
        char const* current = get_current_connection_ssid();
        connected = current[0] != '\0' && settings.ssid[0] != '\0' && strncmp(current, settings.ssid, 32) == 0;
    }
    return connected;
}

// A network saved without a name (no longer possible, but it may be in storage) gets a visible row
static char const* network_label(wifi_settings_t const* settings) {
    return settings->ssid[0] != '\0' ? (char const*)settings->ssid : "(network without a name)";
}

typedef enum {
    WIFI_LIST_SCAN = 1,
    WIFI_LIST_ADD,
    WIFI_LIST_CONNECT,
    WIFI_LIST_REMOVE,
    WIFI_LIST_INFO,
} wifi_list_action_t;

#if defined(GAMEPAD_UI)
static gui_element_icontext_t footer_left[]             = {{NULL, MCH2022_SYM_START " Scan"}};
static gui_element_icontext_t footer_right_connect[]    = {{NULL, MCH2022_SYM_A " Edit"},
                                                           {NULL, MCH2022_SYM_HOME " Connect"}};
static gui_element_icontext_t footer_right_disconnect[] = {{NULL, MCH2022_SYM_A " Edit"},
                                                           {NULL, MCH2022_SYM_HOME " Disconnect"}};
#else
static gui_element_icontext_t footer_left_connect[]    = {{NULL, "/"},
                                                          {NULL, "Back"},
                                                          {NULL, "Scan"},
                                                          {NULL, FOOTER_TEXT("Add manually", "Add")},
                                                          {NULL, FOOTER_TEXT("Connect", "Conn")},
                                                          {NULL, FOOTER_TEXT("Remove", "Del")},
                                                          {NULL, "Info"}};
static gui_element_icontext_t footer_left_disconnect[] = {{NULL, "/"},
                                                          {NULL, "Back"},
                                                          {NULL, "Scan"},
                                                          {NULL, FOOTER_TEXT("Add manually", "Add")},
                                                          {NULL, FOOTER_TEXT("Disconnect", "Disc")},
                                                          {NULL, FOOTER_TEXT("Remove", "Del")},
                                                          {NULL, "Info"}};
static gui_element_icontext_t footer_right[]           = {{NULL, FOOTER_TEXT("↑ / ↓ | ⏎ Edit", "")}};
#endif

typedef struct {
    pax_vec2_t position;
    bool       connected;
} wifi_list_t;

// The stored networks: one row per settings slot in use, the slot index as userdata
static void populate(pgui_elem_t* list) {
    for (uint32_t index = 0; index < WIFI_SETTINGS_MAX; index++) {
        wifi_settings_t settings;
        if (wifi_settings_get(index, &settings) == ESP_OK) {
            pgui_elem_t* item = gui_list_item_new(network_label(&settings), NULL);
            if (item != NULL) {
                pgui_set_userdata(item, (void*)index);
                pgui_child_append(list, item);
            }
        }
    }
}

static bool list_empty(pgui_elem_t* list) {
    return pgui_child_get(list, 0) == NULL;
}

static uint8_t selected_index(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    return item != NULL ? (uint32_t)pgui_get_userdata(item) : 0;
}

// The F4 / Home hint says Connect or Disconnect for the selected network. Checked before every draw (so it follows the
// selection) and every refresh (the connection can change meanwhile); a changed footer redraws the screen.
static void choose_footer(gui_screen_t* screen) {
    wifi_list_t* state = screen->user_ctx;
    state->connected   = update_connected(selected_index(screen->root));
#if defined(GAMEPAD_UI)
    screen->footer_right = state->connected ? footer_right_disconnect : footer_right_connect;
#else
    screen->footer_left = state->connected ? footer_left_disconnect : footer_left_connect;
#endif
}

static void on_refresh(gui_screen_t* screen) {
    choose_footer(screen);
}

static void on_before_draw(gui_screen_t* screen, bool full) {
    (void)full;
    choose_footer(screen);
}

static void on_draw(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    wifi_list_t* state = screen->user_ctx;
    if (full && list_empty(screen->root)) {
        gui_theme_t* theme = get_theme();
        pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font,
                      theme->footer.text_font->default_size, state->position.x0, state->position.y0,
                      "No WiFi networks stored");
    }
}

// Return / A: edit the selected network, then show its (possibly new) name
static void on_accept(pgui_elem_t* list) {
    if (list_empty(list)) {
        return;
    }
    menu_wifi_edit(display_get_buffer(), get_theme(), selected_index(list), false, NULL, 0);
    for (ptrdiff_t i = 0; pgui_child_get(list, i) != NULL; i++) {
        pgui_elem_t*    item     = pgui_child_get(list, i);
        wifi_settings_t settings = {0};
        if (wifi_settings_get((uint32_t)pgui_get_userdata(item), &settings) == ESP_OK) {
            gui_item_set_label(item, network_label(&settings));
        }
    }
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_F2:
        case BSP_INPUT_NAVIGATION_KEY_START:
            gui_screen_exit(screen, WIFI_LIST_SCAN);
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_F3:
            gui_screen_exit(screen, WIFI_LIST_ADD);
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_F4:
        case BSP_INPUT_NAVIGATION_KEY_HOME:
            gui_screen_exit(screen, WIFI_LIST_CONNECT);
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_F5:
        case BSP_INPUT_NAVIGATION_KEY_SELECT:
            gui_screen_exit(screen, WIFI_LIST_REMOVE);
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_F6:
        case BSP_INPUT_NAVIGATION_KEY_MENU:
            gui_screen_exit(screen, WIFI_LIST_INFO);
            return GUI_SCREEN_INPUT_HANDLED;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
}

static void add_manually(pax_buf_t* buffer, gui_theme_t* theme) {
    int index = wifi_settings_find_empty_slot();
    if (index == -1) {
        message_dialog(get_icon(ICON_ERROR), "Error", "No empty slot, can not add another network", "Go back");
        return;
    }
    menu_wifi_edit(buffer, theme, index, true, "", 0);
}

static void connect_or_disconnect(uint8_t index) {
    char message_buffer[128] = {0};
    if (!update_connected(index)) {
        wifi_settings_t settings = {0};
        bool            stored   = wifi_settings_get(index, &settings) == ESP_OK;
        if (stored && settings.ssid[0] == '\0') {
            message_dialog(get_icon(ICON_ERROR), "WiFi", "This network has no name: edit it to add one, or remove it",
                           "OK");
        } else if (stored) {
            snprintf(message_buffer, sizeof(message_buffer), "Connecting to WiFi network %s...", settings.ssid);
            busy_dialog(get_icon(ICON_WIFI), "WiFi", message_buffer, true);
            if (wifi_connection_connect(index, 1) == ESP_OK) {
                if (wifi_connection_await(1000)) {
                    message_dialog(get_icon(ICON_WIFI), "WiFi", "Connected successfully", "OK");
                } else {
                    message_dialog(get_icon(ICON_ERROR), "WiFi", "Failed to connect to network", "OK");
                }
            }
        } else {
            message_dialog(get_icon(ICON_ERROR), "WiFi", "Please create or scan for a network first", "OK");
        }
    } else {
        wifi_connection_disconnect();
        message_dialog(get_icon(ICON_WIFI), "WiFi", "Disconnected from WiFi network", "OK");
    }
}

static void remove_network(uint8_t index) {
    char            message_buffer[128] = {0};
    wifi_settings_t settings            = {0};
    if (wifi_settings_get(index, &settings) == ESP_OK) {
        snprintf(message_buffer, sizeof(message_buffer), "Do you really want to delete WiFi network %s?",
                 network_label(&settings));
    } else {
        snprintf(message_buffer, sizeof(message_buffer), "Do you really want to delete this network?");
    }
    if (adv_dialog_yes_no(get_icon(ICON_HELP), "Delete network", message_buffer) == MSG_DIALOG_RETURN_OK) {
        wifi_settings_erase(index);
    }
}

// The list, until the user leaves (false) or picks an action that reloads it afterwards (true)
static bool _menu_wifi(void) {
    pax_buf_t*   buffer = display_get_buffer();
    gui_theme_t* theme  = get_theme();
    wifi_list_t  state  = {.position = menu_calc_position(buffer, theme)};

#if !defined(GAMEPAD_UI)
    // The F-key icons can change with the theme: fill them in when the screen opens
    gui_element_icontext_t* footers[] = {footer_left_connect, footer_left_disconnect};
    icon_t const            icons[]   = {ICON_F1, ICON_F2, ICON_F3, ICON_F4, ICON_F5, ICON_F6};
    for (size_t f = 0; f < 2; f++) {
        footers[f][0] = (gui_element_icontext_t)FOOTER_ESC_ITEM;
        for (size_t i = 1; i < 7; i++) {
            footers[f][i].icon = get_icon(icons[i - 1]);
        }
    }
#endif

    // As before: the screen first says it's loading, then shows the list
    render_base_screen_statusbar(buffer, theme, true, true, true,
                                 ((gui_element_icontext_t[]){{get_icon(ICON_WIFI), "WiFi networks"}}), 1,
#if defined(GAMEPAD_UI)
                                 footer_left, sizeof(footer_left) / sizeof(footer_left[0]), footer_right_connect,
                                 sizeof(footer_right_connect) / sizeof(footer_right_connect[0]));
#else
                                 footer_left_connect, 7, footer_right, 1);
#endif
    pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font,
                  theme->footer.text_font->default_size, state.position.x0, state.position.y0,
                  "Loading list of stored WiFi networks...");
    display_blit_buffer(buffer);

    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return false;
    }
    populate(list);
    if (!list_empty(list)) {
        gui_container_select(list, 0);
    }
    pgui_set_callback(list, on_accept);
    gui_screen_t screen = {
        .root         = list,
        .header       = ((gui_element_icontext_t[]){{get_icon(ICON_WIFI), "WiFi networks"}}),
        .header_count = 1,
#if defined(GAMEPAD_UI)
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right_count = sizeof(footer_right_connect) / sizeof(footer_right_connect[0]),
#else
        .footer_left_count  = 7,
        .footer_right       = footer_right,
        .footer_right_count = 1,
#endif
        .on_input       = on_input,
        .on_refresh     = on_refresh,
        .on_before_draw = on_before_draw,
        .on_draw        = on_draw,
        .user_ctx   = &state,
    };
    choose_footer(&screen);
    int     action = gui_screen_run(&screen);
    uint8_t index  = selected_index(list);
    bool    empty  = list_empty(list);
    pgui_delete_recursive(list);

    switch (action) {
        case WIFI_LIST_SCAN:
            menu_wifi_scan(buffer, theme);
            return true;
        case WIFI_LIST_ADD:
            add_manually(buffer, theme);
            return true;
        case WIFI_LIST_CONNECT:
            connect_or_disconnect(empty ? 0 : index);
            return true;
        case WIFI_LIST_REMOVE:
            remove_network(empty ? 0 : index);
            return true;
        case WIFI_LIST_INFO:
            menu_wifi_info();
            return true;
        default:
            return false;
    }
}

void menu_settings_wifi(void) {
    while (_menu_wifi());
}
