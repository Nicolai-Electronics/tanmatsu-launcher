#include "menu_radio_apps.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "badgelink.pb.h"
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "esp_wifi.h"
#include "fastopen.h"
#include "filesystem_utils.h"
#include "freertos/idf_additions.h"
#include "gui_elements.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/menu_filebrowser.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "pax_gfx.h"
#include "pax_types.h"
#include "radio_badgelink_protocol_client.h"
#include "sdkconfig.h"
#include "wifi_connection.h"
#include "wifi_remote.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)
#include "esp_hosted.h"
#endif

#define RADIO_APPS_MAX 64

static badgelink_AppfsMetadata s_apps[RADIO_APPS_MAX];

typedef struct {
    FILE*    file;
    uint32_t total_size;
    uint32_t last_position;
    int      last_percent;
    int      pass;
} radio_app_upload_ctx_t;

static esp_err_t upload_read_cb(void* ctx_ptr, uint32_t position, void* out_buf, uint32_t length) {
    radio_app_upload_ctx_t* ctx = (radio_app_upload_ctx_t*)ctx_ptr;
    if (fseek(ctx->file, position, SEEK_SET) != 0) {
        return ESP_FAIL;
    }
    if (fread(out_buf, 1, length, ctx->file) != length) {
        return ESP_FAIL;
    }

    if (position <= ctx->last_position) {
        ctx->pass++;
        ctx->last_percent = -1;
    }
    ctx->last_position = position;

    int percent = ctx->total_size ? (int)(((uint64_t)position * 100) / ctx->total_size) : 100;
    if (percent != ctx->last_percent) {
        ctx->last_percent = percent;
        const char* message = ctx->pass <= 1 ? "Calculating checksum..." : "Uploading to radio...";
        progress_dialog(get_icon(ICON_USB), "Install app", message, (uint8_t)percent, true);
    }
    return ESP_OK;
}

static bool choose_filebrowser_root(const char** out_root) {
    while (true) {
        bsp_input_navigation_key_t key =
            adv_dialog(get_icon(ICON_USB), "Select source", "Choose where to browse for the app binary",
                      ((gui_element_icontext_t[]){
                          {get_icon(ICON_ESC), "/"},
                          {get_icon(ICON_F1), "Cancel"},
                          {get_icon(ICON_F2), "Internal"},
                          {get_icon(ICON_F3), "SD card"},
                      }),
                      4);
        switch (key) {
            case BSP_INPUT_NAVIGATION_KEY_F2:
                *out_root = "/int";
                return true;
            case BSP_INPUT_NAVIGATION_KEY_F3:
                *out_root = "/sd";
                return true;
            case BSP_INPUT_NAVIGATION_KEY_ESC:
            case BSP_INPUT_NAVIGATION_KEY_F1:
            case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
                return false;
            default:
                break;
        }
    }
}

#define GUI_SCREEN_RESULT_INSTALL 1

typedef struct {
    pgui_elem_t* slug;
    pgui_elem_t* title;
    pgui_elem_t* version;
} install_form_t;

static gui_element_icontext_t install_footer_inline[] = {{NULL, "Type to edit | ⏎ Save | Esc Undo"}};
static gui_element_icontext_t install_footer_edit[]   = {{NULL, "↑ / ↓ | ⏎ Edit"}};

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static pgui_elem_t* add_install_field(pgui_elem_t* list, char const* label, char const* text, size_t size) {
    pgui_elem_t* field = gui_text_field_new(label, label, text, size - 1, NULL);
    if (field != NULL) {
        pgui_child_append(list, field);
    }
    return field;
}

// F4: install, committing the field being edited first
static gui_screen_input_t install_form_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state ||
        event->args_navigation.key != BSP_INPUT_NAVIGATION_KEY_F4) {
        return GUI_SCREEN_INPUT_PASS;
    }
    install_form_t* form = screen->user_ctx;
    gui_screen_commit_text(screen);
    if (gui_text_field_get_text(form->slug)[0] == '\0') {
        message_dialog(get_icon(ICON_ERROR), "Error", "Please enter a name for the app", "Go back");
        return GUI_SCREEN_INPUT_REDRAW;
    }
    gui_screen_exit(screen, GUI_SCREEN_RESULT_INSTALL);
    return GUI_SCREEN_INPUT_HANDLED;
}

static void install_form_footer(gui_screen_t* screen, bool full) {
    (void)full;
    screen->footer_right = gui_text_field_get_inline() ? install_footer_inline : install_footer_edit;
}

// The name, title and version of the app to install: edited in place with a keyboard, otherwise with the on-screen
// keyboard. Returns false if the user cancelled.
static bool edit_metadata(badgelink_AppfsMetadata* metadata) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return false;
    }
    install_form_t form = {
        .slug    = add_install_field(list, "App name", metadata->slug, sizeof(metadata->slug)),
        .title   = add_install_field(list, "App title", metadata->title, sizeof(metadata->title)),
        .version = add_install_field(list, "App version", "1", 6),
    };
    if (form.slug == NULL || form.title == NULL || form.version == NULL) {
        pgui_delete_recursive(list);
        return false;
    }
    gui_text_field_set_filter(form.version, is_digit);
    gui_container_select(list, 0);

    gui_element_icontext_t footer_left[] = {
        {get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Cancel"}, {get_icon(ICON_F4), "Install"}};
    gui_screen_t screen = {
        .root                 = list,
        .header               = ((gui_element_icontext_t[]){{get_icon(ICON_USB), "Install app"}}),
        .header_count         = 1,
        .footer_left          = footer_left,
        .footer_left_count    = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right         = install_footer_edit,
        .footer_right_count   = 1,
        .home_is_back         = true,
        .discard_text_on_exit = true,
        .on_input             = install_form_input,
        .on_before_draw       = install_form_footer,
        .user_ctx             = &form,
    };
    bool install = gui_screen_run(&screen) == GUI_SCREEN_RESULT_INSTALL;
    if (install) {
        strlcpy(metadata->slug, gui_text_field_get_text(form.slug), sizeof(metadata->slug));
        strlcpy(metadata->title, gui_text_field_get_text(form.title), sizeof(metadata->title));
        unsigned long version = strtoul(gui_text_field_get_text(form.version), NULL, 10);
        metadata->version     = (uint32_t)(version > 0xFFFF ? 0xFFFF : version);
    }
    pgui_delete_recursive(list);
    return install;
}

static bool install_app_flow(void) {
    const char* browse_root = NULL;
    if (!choose_filebrowser_root(&browse_root)) {
        return false;
    }

    char filename[260] = "";
    if (!menu_filebrowser(browse_root, (const char*[]){"bin"}, 1, filename, sizeof(filename), "Select app binary")) {
        return false;
    }

    FILE* file = fastopen(filename, "rb");
    if (file == NULL) {
        message_dialog(get_icon(ICON_ERROR), "Error", "Failed to open selected file", "OK");
        return false;
    }
    size_t file_size = fs_utils_get_file_size(file);
    if (file_size == 0) {
        fastclose(file);
        message_dialog(get_icon(ICON_ERROR), "Error", "Selected file is empty", "OK");
        return false;
    }

    badgelink_AppfsMetadata metadata = {0};

    const char* base_name = strrchr(filename, '/');
    base_name             = base_name ? base_name + 1 : filename;
    strlcpy(metadata.slug, base_name, sizeof(metadata.slug));
    char* dot = strrchr(metadata.slug, '.');
    if (dot != NULL) {
        *dot = '\0';
    }
    strlcpy(metadata.title, metadata.slug, sizeof(metadata.title));

    if (!edit_metadata(&metadata)) {
        fastclose(file);
        return false;
    }

    char summary[256];
    snprintf(summary, sizeof(summary), "Install '%s' (%s) version %" PRIu32 ",\n%u bytes, to the radio?",
             metadata.title, metadata.slug, metadata.version, (unsigned)file_size);
    if (adv_dialog_yes_no(get_icon(ICON_USB), "Install app", summary) != MSG_DIALOG_RETURN_OK) {
        fastclose(file);
        return false;
    }

    radio_app_upload_ctx_t ctx = {
        .file          = file,
        .total_size    = (uint32_t)file_size,
        .last_position = UINT32_MAX,
        .last_percent  = -1,
        .pass          = 0,
    };
    progress_dialog(get_icon(ICON_USB), "Install app", "Calculating checksum...", 0, true);
    esp_err_t res = radio_badgelink_protocol_client_appfs_upload(&metadata, (uint32_t)file_size, upload_read_cb, &ctx);
    fastclose(file);

    if (res != ESP_OK) {
        char message[128];
        snprintf(message, sizeof(message), "Failed to install app: %s", esp_err_to_name(res));
        message_dialog(get_icon(ICON_ERROR), "Failed", message, "OK");
        return false;
    }

    return true;
}

static void remove_selected_app(badgelink_AppfsMetadata* app) {
    if (app == NULL) {
        return;
    }
    char message[128];
    snprintf(message, sizeof(message), "Do you really want to remove '%s' from the radio?",
             app->title[0] ? app->title : app->slug);
    if (adv_dialog_yes_no(get_icon(ICON_HELP), "Remove app", message) != MSG_DIALOG_RETURN_OK) {
        return;
    }
    busy_dialog(get_icon(ICON_USB), "Removing", "Removing app from radio...", true);
    esp_err_t res = radio_badgelink_protocol_client_appfs_delete(app->slug);
    if (res != ESP_OK) {
        message_dialog(get_icon(ICON_ERROR), "Failed", "Failed to remove app from radio", "OK");
    }
}

static void start_selected_app(badgelink_AppfsMetadata* app) {
    if (app == NULL) {
        return;
    }
    busy_dialog(get_icon(ICON_USB), "Starting app", "Starting app on radio...", true);
    esp_wifi_stop();
    wifi_connection_deinit_driver();
    esp_err_t res = radio_badgelink_protocol_client_start_app(app->slug, "");

    if (res == ESP_OK) {
        wifi_remote_deinitialize();
        busy_dialog(get_icon(ICON_USB), "Starting app", "Waiting for app to start...", true);
        vTaskDelay(pdMS_TO_TICKS(2500));
        wifi_remote_initialize();
#if defined(CONFIG_IDF_TARGET_ESP32P4)
        if (esp_hosted_connect_to_slave() != 0) {
            res = ESP_FAIL;
        } else if (wifi_connection_reinit_driver() != ESP_OK) {
            res = ESP_FAIL;
        }
#endif
    }

    esp_wifi_start();

    if (res != ESP_OK) {
        message_dialog(get_icon(ICON_ERROR), "Failed", "Failed to start app on radio", "OK");
    }
}

#define RADIO_APPS_RESULT_RELOAD 1  // gui_screen_run() result: read the list of apps again

typedef struct {
    pax_vec2_t position;
} radio_apps_screen_t;

static badgelink_AppfsMetadata* selected_app(gui_screen_t* screen) {
    pgui_elem_t* item = pgui_child_get(screen->root, pgui_get_selection(screen->root));
    return item != NULL ? pgui_get_userdata(item) : NULL;
}

static void on_draw(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    radio_apps_screen_t* state = screen->user_ctx;
    if (full && selected_app(screen) == NULL) {
        gui_theme_t* theme = get_theme();
        pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font, theme->footer.text_height,
                      state->position.x0, state->position.y0, "No apps installed on radio");
    }
}

// Every action changes the radio's apps (or may have), so the list is read again afterwards
static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_ESC:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
        case BSP_INPUT_NAVIGATION_KEY_HOME:
            gui_screen_exit(screen, GUI_SCREEN_RESULT_BACK);
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_RETURN:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
        case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS:
            start_selected_app(selected_app(screen));
            break;
        case BSP_INPUT_NAVIGATION_KEY_F2:
            if (install_app_flow()) {
                message_dialog(get_icon(ICON_USB), "Success", "App installed on radio", "OK");
            }
            break;
        case BSP_INPUT_NAVIGATION_KEY_SELECT:
        case BSP_INPUT_NAVIGATION_KEY_F5:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_Y:
            remove_selected_app(selected_app(screen));
            break;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
    gui_screen_exit(screen, RADIO_APPS_RESULT_RELOAD);
    return GUI_SCREEN_INPUT_REDRAW;
}

void menu_radio_apps(void) {
    gui_theme_t* theme  = get_theme();
    pax_buf_t*   buffer = display_get_buffer();

    if (radio_badgelink_protocol_client_connect() != ESP_OK) {
        message_dialog(get_icon(ICON_ERROR), "Error", "Failed to connect to radio", "OK");
        return;
    }

    gui_element_icontext_t footer_left[] = {
        {get_icon(ICON_ESC), "/"},
        {get_icon(ICON_F1), "Back"},
        {get_icon(ICON_F2), "Install"},
        {get_icon(ICON_F5), "Remove"},
    };

    size_t saved_position = 0;
    int    result         = RADIO_APPS_RESULT_RELOAD;
    while (result == RADIO_APPS_RESULT_RELOAD) {
        uint32_t  app_count = 0;
        esp_err_t res       = radio_badgelink_protocol_client_appfs_list(s_apps, RADIO_APPS_MAX, &app_count);
        if (res != ESP_OK) {
            message_dialog(get_icon(ICON_ERROR), "Error", "Failed to list apps on radio", "OK");
            return;
        }

        menu_t menu = {0};
        menu_initialize(&menu);
        for (uint32_t i = 0; i < app_count; i++) {
            const char* label = s_apps[i].title[0] ? s_apps[i].title : s_apps[i].slug;
            char        right_text[32];
            snprintf(right_text, sizeof(right_text), "v%" PRIu32 " | %" PRIu32 "K", s_apps[i].version,
                     s_apps[i].size / 1024);
            ssize_t item_position = menu_insert_item(&menu, label, NULL, (void*)&s_apps[i], -1);
            if (item_position >= 0) {
                menu_set_right_aligned_text(&menu, item_position, right_text);
            }
        }
        if (saved_position >= menu_get_length(&menu) && menu_get_length(&menu) > 0) {
            saved_position = menu_get_length(&menu) - 1;
        }
        menu_set_position(&menu, saved_position);
        pgui_elem_t* list = gui_menu_build(&menu, false);
        menu_free(&menu);
        if (list == NULL) {
            return;
        }

        // The usage is read once per list (the old screen read it from the radio every second)
        char              footer_right_text[32] = "Radio AppFS";
        badgelink_FsUsage usage                 = {0};
        if (radio_badgelink_protocol_client_appfs_usage(&usage) == ESP_OK && usage.size > 0) {
            snprintf(footer_right_text, sizeof(footer_right_text), "Radio AppFS: %u%%",
                     (unsigned)(100 - ((usage.size - usage.used) * 100 / usage.size)));
        }
        gui_element_icontext_t footer_right[] = {{NULL, footer_right_text}};

        radio_apps_screen_t state = {
            .position = menu_calc_position(buffer, theme),
        };
        gui_screen_t screen = {
            .root               = list,
            .header             = ((gui_element_icontext_t[]){{get_icon(ICON_USB), "Radio apps"}}),
            .header_count       = 1,
            .footer_left        = footer_left,
            .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
            .footer_right       = footer_right,
            .footer_right_count = 1,
            .home_is_back       = true,
            .on_input           = on_input,
            .on_draw            = on_draw,
            .user_ctx           = &state,
        };
        result = gui_screen_run(&screen);

        saved_position = app_count > 0 ? (size_t)pgui_get_selection(list) : 0;
        pgui_delete_recursive(list);
    }
}
