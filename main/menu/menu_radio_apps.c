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
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/menu_filebrowser.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "menu/textedit.h"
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

static bool install_app_flow(pax_buf_t* buffer, gui_theme_t* theme) {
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

    bool accepted = false;
    menu_textedit(buffer, theme, "App name", metadata.slug, sizeof(metadata.slug), false, &accepted);
    if (!accepted || metadata.slug[0] == '\0') {
        fastclose(file);
        return false;
    }

    menu_textedit(buffer, theme, "App title", metadata.title, sizeof(metadata.title), false, &accepted);
    if (!accepted) {
        fastclose(file);
        return false;
    }

    char version_str[16] = "1";
    menu_textedit(buffer, theme, "App version", version_str, sizeof(version_str), false, &accepted);
    if (!accepted) {
        fastclose(file);
        return false;
    }
    unsigned long version = strtoul(version_str, NULL, 10);
    if (version > 0xFFFF) {
        version = 0xFFFF;
    }
    metadata.version = (uint32_t)version;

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

static void render(pax_buf_t* buffer, gui_theme_t* theme, menu_t* menu, pax_vec2_t position, bool partial,
                   bool icons) {
    if (!partial || icons) {
        char              footer_right_text[32] = "Radio AppFS";
        badgelink_FsUsage usage                 = {0};
        if (radio_badgelink_protocol_client_appfs_usage(&usage) == ESP_OK && usage.size > 0) {
            snprintf(footer_right_text, sizeof(footer_right_text), "Radio AppFS: %u%%",
                     (unsigned)(100 - ((usage.size - usage.used) * 100 / usage.size)));
        }
        gui_element_icontext_t footer_right[] = {{NULL, footer_right_text}};
        gui_element_icontext_t footer_left[]  = {
            {get_icon(ICON_ESC), "/"},
            {get_icon(ICON_F1), "Back"},
            {get_icon(ICON_F2), "Install"},
            {get_icon(ICON_F5), "Remove"},
        };

        render_base_screen_statusbar(buffer, theme, !partial, !partial || icons, !partial,
                                     ((gui_element_icontext_t[]){{get_icon(ICON_USB), "Radio apps"}}), 1, footer_left,
                                     4, footer_right, 1);
    }
    menu_render(buffer, menu, position, theme, partial);

    if (menu_get_length(menu) == 0) {
        pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font, theme->footer.text_height,
                      position.x0, position.y0, "No apps installed on radio");
    }
    display_blit_buffer(buffer);
}

void menu_radio_apps(void) {
    gui_theme_t* theme  = get_theme();
    pax_buf_t*   buffer = display_get_buffer();

    QueueHandle_t input_event_queue = NULL;
    ESP_ERROR_CHECK(bsp_input_get_queue(&input_event_queue));

    if (radio_badgelink_protocol_client_connect() != ESP_OK) {
        message_dialog(get_icon(ICON_ERROR), "Error", "Failed to connect to radio", "OK");
        return;
    }

    bool   exit           = false;
    size_t saved_position = 0;
    while (!exit) {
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

        pax_vec2_t position = menu_calc_position(buffer, theme);

        render(buffer, theme, &menu, position, false, true);
        bool refresh = false;
        while (!refresh) {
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
                                case BSP_INPUT_NAVIGATION_KEY_RETURN:
                                case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
                                case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS: {
                                    void* arg = menu_get_callback_args(&menu, menu_get_position(&menu));
                                    start_selected_app((badgelink_AppfsMetadata*)arg);
                                    refresh = true;
                                    break;
                                }
                                case BSP_INPUT_NAVIGATION_KEY_F2: {
                                    bool installed = install_app_flow(buffer, theme);
                                    if (installed) {
                                        message_dialog(get_icon(ICON_USB), "Success", "App installed on radio", "OK");
                                    }
                                    refresh = true;
                                    break;
                                }
                                case BSP_INPUT_NAVIGATION_KEY_SELECT:
                                case BSP_INPUT_NAVIGATION_KEY_F5:
                                case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_Y: {
                                    void* arg = menu_get_callback_args(&menu, menu_get_position(&menu));
                                    remove_selected_app((badgelink_AppfsMetadata*)arg);
                                    refresh = true;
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
        saved_position = menu_get_position(&menu);
        menu_free(&menu);
    }
}
