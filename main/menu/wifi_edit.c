#include <string.h>
#include "bsp/input.h"
#include "common/display.h"
#include "esp_eap_client.h"
#include "esp_err.h"
#include "esp_wifi_types_generic.h"
#include "gui_element_footer.h"
#include "gui_elements.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "message_dialog.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"
#include "wifi.h"
#include "wifi_connection.h"
#include "wifi_settings.h"

typedef enum {
    ACTION_NONE,
    ACTION_SSID,
    ACTION_AUTHMODE,
    ACTION_PASSWORD,
    ACTION_IDENTITY,
    ACTION_USERNAME,
    ACTION_PHASE2,
    ACTION_LAST,
} menu_wifi_edit_action_t;

#define GUI_SCREEN_RESULT_SAVED 1

typedef struct {
    wifi_settings_t settings;  // Edited in memory; written by Save
    uint8_t         index;
    gui_screen_t*   screen;
    bool            rebuild;  // The security changed: rebuild the rows before the next draw
} wifi_edit_t;

static wifi_edit_t* edit = NULL;  // The form being shown (one at a time)

static gui_element_icontext_t footer_edit_inline[] = {
    {NULL, FOOTER_TEXT("Type to edit | ⏎ Save | Esc Undo", "⏎ Save | Esc Undo")}};
#if defined(GAMEPAD_UI)
static gui_element_icontext_t footer_edit[] = {{NULL, MCH2022_SYM_A " Edit"}};
#else
static gui_element_icontext_t footer_edit[] = {{NULL, "↑ / ↓ | ⏎ Edit setting"}};
#endif

const char* authmode_to_string(wifi_auth_mode_t authmode) {
    switch (authmode) {
        case WIFI_AUTH_OPEN:
            return "Open";
        case WIFI_AUTH_WEP:
            return "WEP";
        case WIFI_AUTH_WPA_PSK:
            return "WPA (PSK)";
        case WIFI_AUTH_WPA2_PSK:
            return "WPA2 (PSK)";
        case WIFI_AUTH_WPA_WPA2_PSK:
            return "WPA/WPA2 (PSK)";
        case WIFI_AUTH_ENTERPRISE:
            return "WPA2 (enterprise)";
        case WIFI_AUTH_WPA3_PSK:
            return "WPA3 (PSK)";
        case WIFI_AUTH_WPA2_WPA3_PSK:
            return "WPA2/WPA3 (PSK)";
        case WIFI_AUTH_WAPI_PSK:
            return "WAPI (PSK)";
        case WIFI_AUTH_OWE:
            return "Opportunistic Wireless Encryption";
        case WIFI_AUTH_WPA3_ENT_192:
            return "WPA3 (ENT-192)";
        case WIFI_AUTH_DPP:
            return "DPP";
        case WIFI_AUTH_WPA3_ENTERPRISE:
            return "WPA3 (enterprise)";
        case WIFI_AUTH_WPA2_WPA3_ENTERPRISE:
            return "WPA2/WPA3 (enterprise)";
        default:
            return "Unknown";
    }
}

const char* phase2_to_string(esp_eap_ttls_phase2_types phase2) {
    switch (phase2) {
        case ESP_EAP_TTLS_PHASE2_EAP:
            return "EAP";
        case ESP_EAP_TTLS_PHASE2_MSCHAPV2:
            return "MSCHAPV2";
        case ESP_EAP_TTLS_PHASE2_MSCHAP:
            return "MSCHAP";
        case ESP_EAP_TTLS_PHASE2_PAP:
            return "PAP";
        case ESP_EAP_TTLS_PHASE2_CHAP:
            return "CHAP";
        default:
            return "Unknown";
    }
}


static bool is_enterprise(wifi_auth_mode_t authmode) {
    return authmode == WIFI_AUTH_ENTERPRISE || authmode == WIFI_AUTH_WPA3_ENTERPRISE ||
           authmode == WIFI_AUTH_WPA2_WPA3_ENTERPRISE;
}

// The settings field a text row edits
static char* field_buffer(menu_wifi_edit_action_t action, size_t* size) {
    switch (action) {
        case ACTION_SSID:
            *size = sizeof(edit->settings.ssid);
            return edit->settings.ssid;
        case ACTION_PASSWORD:
            *size = sizeof(edit->settings.password);
            return edit->settings.password;
        case ACTION_IDENTITY:
            *size = sizeof(edit->settings.identity);
            return edit->settings.identity;
        case ACTION_USERNAME:
            *size = sizeof(edit->settings.username);
            return edit->settings.username;
        default:
            *size = 0;
            return NULL;
    }
}

// A text field committed (Return, leaving the row, the on-screen keyboard, or Save): into the in-memory settings
static void commit_field(pgui_elem_t* field, char const* text) {
    size_t size   = 0;
    char*  target = field_buffer((menu_wifi_edit_action_t)pgui_get_userdata(field), &size);
    if (target != NULL) {
        memset(target, 0, size);
        strncpy(target, text, size);  // As before: a value of the full size has no terminator
    }
}

static void add_field(pgui_elem_t* list, char const* label, menu_wifi_edit_action_t action) {
    size_t size   = 0;
    char*  source = field_buffer(action, &size);
    char   temp[129] = {0};
    memcpy(temp, source, size);
    pgui_elem_t* field = gui_text_field_new(label, label, temp, size - 1, commit_field);
    if (field != NULL) {
        pgui_set_userdata(field, (void*)action);
        pgui_child_append(list, field);
    }
}

static void add_value(pgui_elem_t* list, char const* label, char const* value, menu_wifi_edit_action_t action) {
    pgui_elem_t* item = gui_list_item_new(label, NULL);
    if (item != NULL) {
        pgui_set_userdata(item, (void*)action);
        gui_item_set_value(item, value);
        pgui_child_append(list, item);
    }
}

static void on_accept(pgui_elem_t* list);

// The rows for the current security mode (as menu_populate() did)
static pgui_elem_t* build_form(size_t position) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return NULL;
    }
    add_field(list, "SSID", ACTION_SSID);
    add_value(list, "Security", authmode_to_string(edit->settings.authmode), ACTION_AUTHMODE);
    if (edit->settings.authmode != WIFI_AUTH_OPEN) {
        add_field(list, "Password", ACTION_PASSWORD);
    }
    if (is_enterprise(edit->settings.authmode)) {
        add_field(list, "Identity", ACTION_IDENTITY);
        add_field(list, "Username", ACTION_USERNAME);
        add_value(list, "Phase 2", phase2_to_string(edit->settings.phase2), ACTION_PHASE2);
    }
    gui_container_select(list, position);  // Clamped to the last row
    pgui_set_callback(list, on_accept);
    return list;
}

// ---- Security and Phase 2 pickers ----

// Return / A: choose the selected entry (pick() reads the selection)
static void picker_accept(pgui_elem_t* list) {
    gui_screen_exit(pgui_get_userdata(list), 0);
}

typedef struct {
    char const* label;
    int         value;
} choice_t;

// A list of choices with the current one selected; returns the chosen value, or -1 when the user went back
static int pick(char const* title, choice_t const* choices, size_t count, int current) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return -1;
    }
    size_t selected = 0;
    for (size_t i = 0; i < count; i++) {
        pgui_elem_t* item = gui_list_item_new(choices[i].label, NULL);
        if (item != NULL) {
            pgui_set_userdata(item, (void*)(intptr_t)choices[i].value);
            pgui_child_append(list, item);
        }
        if (choices[i].value == current) {
            selected = i;
        }
    }
    gui_container_select(list, selected);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Select"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Go back"}};
    gui_element_icontext_t footer_right[] = {{NULL, "↑ / ↓ | ⏎ Select"}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_WIFI), (char*)title}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = 1,
        .home_is_back       = true,
    };
    pgui_set_userdata(list, &screen);
    pgui_set_callback(list, picker_accept);
    int          result = gui_screen_run(&screen);
    pgui_elem_t* chosen = pgui_child_get(list, pgui_get_selection(list));
    int          value  = chosen != NULL ? (int)(intptr_t)pgui_get_userdata(chosen) : -1;
    pgui_delete_recursive(list);
    return result == GUI_SCREEN_RESULT_BACK ? -1 : value;
}

static choice_t const authmodes[] = {
    {"Open", WIFI_AUTH_OPEN},
    {"WEP", WIFI_AUTH_WEP},
    {"WPA (PSK)", WIFI_AUTH_WPA_PSK},
    {"WPA2 (PSK)", WIFI_AUTH_WPA2_PSK},
    {"WPA/WPA2 (PSK)", WIFI_AUTH_WPA_WPA2_PSK},
    {"WPA2 (enterprise)", WIFI_AUTH_ENTERPRISE},
    {"WPA3 (PSK)", WIFI_AUTH_WPA3_PSK},
    {"WPA2/WPA3 (PSK)", WIFI_AUTH_WPA2_WPA3_PSK},
    {"WAPI (PSK)", WIFI_AUTH_WAPI_PSK},
    {"Opportunistic Wireless Encryption", WIFI_AUTH_OWE},
    {"WPA3 (ENT-192)", WIFI_AUTH_WPA3_ENT_192},
    {"DPP", WIFI_AUTH_DPP},
    {"WPA3 (enterprise)", WIFI_AUTH_WPA3_ENTERPRISE},
    {"WPA2/WPA3 (enterprise)", WIFI_AUTH_WPA2_WPA3_ENTERPRISE},
};

static choice_t const phase2s[] = {
    {"EAP", ESP_EAP_TTLS_PHASE2_EAP},           {"MSCHAPV2", ESP_EAP_TTLS_PHASE2_MSCHAPV2},
    {"MSCHAP", ESP_EAP_TTLS_PHASE2_MSCHAP},     {"PAP", ESP_EAP_TTLS_PHASE2_PAP},
    {"CHAP", ESP_EAP_TTLS_PHASE2_CHAP},
};

// ---- The form ----

// Return / A on the Security and Phase 2 rows (the text fields handle their own)
static void on_accept(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item == NULL) {
        return;
    }
    switch ((menu_wifi_edit_action_t)pgui_get_userdata(item)) {
        case ACTION_AUTHMODE: {
            int value = pick("Security", authmodes, sizeof(authmodes) / sizeof(authmodes[0]),
                             edit->settings.authmode);
            if (value >= 0) {
                edit->settings.authmode = (wifi_auth_mode_t)value;
                gui_item_set_value(item, authmode_to_string(edit->settings.authmode));
            }
            edit->rebuild = true;  // Show or hide the password and enterprise rows (after this event)
            break;
        }
        case ACTION_PHASE2: {
            int value = pick("Phase 2", phase2s, sizeof(phase2s) / sizeof(phase2s[0]), edit->settings.phase2);
            if (value >= 0) {
                edit->settings.phase2 = (esp_eap_ttls_phase2_types)value;
                gui_item_set_value(item, phase2_to_string(edit->settings.phase2));
            }
            break;
        }
        default:
            break;
    }
}

// F4 / Start: save (committing the field being edited first) and leave
static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_F4:
        case BSP_INPUT_NAVIGATION_KEY_START: {
            gui_screen_commit_text(screen);
            if (edit->settings.ssid[0] == '\0') {
                message_dialog(get_icon(ICON_ERROR), "Error", "Please enter the name (SSID) of the network",
                               "Go back");
                return GUI_SCREEN_INPUT_REDRAW;
            }
            esp_err_t res = wifi_settings_set(edit->index, &edit->settings);
            if (res == ESP_OK) {
                gui_screen_exit(screen, GUI_SCREEN_RESULT_SAVED);
                return GUI_SCREEN_INPUT_HANDLED;
            }
            message_dialog(get_icon(ICON_ERROR), "Error", "Failed to save WiFi settings", "Go back");
            return GUI_SCREEN_INPUT_REDRAW;
        }
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
}

// Rebuilds the rows after a security change, and picks the footer for the selected row
static void on_before_draw(gui_screen_t* screen, bool full) {
    (void)full;
    if (edit->rebuild) {
        edit->rebuild         = false;
        ptrdiff_t    position = pgui_get_selection(screen->root);
        pgui_elem_t* list     = build_form(position < 0 ? 0 : (size_t)position);
        if (list != NULL) {
            pgui_delete_recursive(screen->root);
            screen->root = list;
        }
    }
    bool text            = gui_text_field_selected(screen->root) != NULL;
    screen->footer_right = text && gui_text_field_get_inline() ? footer_edit_inline : footer_edit;
}

bool menu_wifi_edit(pax_buf_t* buffer, gui_theme_t* theme, uint8_t index, bool new_entry, char* new_ssid,
                    wifi_auth_mode_t authmode) {
    (void)buffer;
    (void)theme;
    wifi_edit_t form = {.index = index};
    if (new_entry) {
        strncpy(form.settings.ssid, new_ssid, sizeof(form.settings.ssid));
        form.settings.authmode = authmode;
    } else {
        esp_err_t res = wifi_settings_get(index, &form.settings);
        if (res != ESP_OK) {
            char message[128];
            snprintf(message, sizeof(message), "%s, failed to read WiFi settings at index %u", esp_err_to_name(res),
                     index);
            printf("%s\r\n", message);
            message_dialog(get_icon(ICON_ERROR), "An error occurred", message, "Go back");
            return false;
        }
    }

    wifi_edit_t* previous = edit;
    edit                  = &form;
    pgui_elem_t* list     = build_form(0);
    if (list == NULL) {
        edit = previous;
        return false;
    }

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[] = {{NULL, MCH2022_SYM_B " Exit"}, {NULL, MCH2022_SYM_START " Save"}};
#else
    gui_element_icontext_t footer_left[] = {{get_icon(ICON_ESC), "/"},
                                            {get_icon(ICON_F1), FOOTER_TEXT("Exit without saving", "Exit")},
                                            {get_icon(ICON_F4), FOOTER_TEXT("Save and exit", "Save")}};
#endif
    gui_screen_t screen = {
        .root                 = list,
        .header               = ((gui_element_icontext_t[]){{get_icon(ICON_WIFI), "Edit WiFi network"}}),
        .header_count         = 1,
        .footer_left          = footer_left,
        .footer_left_count    = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right         = footer_edit,
        .footer_right_count   = 1,
        .home_is_back         = true,
        .discard_text_on_exit = true,  // Only Save writes the settings
        .on_input             = on_input,
        .on_before_draw       = on_before_draw,
    };
    form.screen = &screen;
    int result  = gui_screen_run(&screen);
    pgui_delete_recursive(screen.root);
    edit = previous;
    return result == GUI_SCREEN_RESULT_SAVED;
}
