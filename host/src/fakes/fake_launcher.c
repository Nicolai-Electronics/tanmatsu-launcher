// SPDX-License-Identifier: MIT
// Fakes for launcher parts that need hardware or the network: plugins, ELF apps, HTTP, OTA, ECDSA signing, audio.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "http_download.h"
#include "icon_provisioning.h"
#include "ntp.h"
#include "pax_gfx.h"
#include "sdkconfig.h"
#include "signature.h"
#include "usb_device.h"
#include "wifi_ota.h"

#if CONFIG_ENABLE_LAUNCHERPLUGINS
#include "badge_elf.h"
#include "host.h"
#include "plugin_manager.h"
#endif

// ---- Plugins: none, or three fake ones ---------------------------------------------------------------------------------------

#if CONFIG_ENABLE_LAUNCHERPLUGINS
// Set by display_init() for the app API (badge-elf-api's display.c on the device).
uint8_t*   asp_disp_fb      = NULL;
pax_buf_t* asp_disp_pax_buf = NULL;

bool badge_elf_start(char const* elf_path) {
    (void)elf_path;
    return false;
}

// Three fake plugins, one of each type, after "plugins on" in a test script. Loading and auto-start only change these
// flags: nothing runs.
typedef struct {
    char const*   slug;
    char const*   name;
    plugin_type_t type;
    bool          loaded;
    bool          autostart;
} fake_plugin_t;

static bool          plugins_installed = false;
static fake_plugin_t fake_plugins[]    = {
    {"clock_widget", "Clock widget", PLUGIN_TYPE_SERVICE, false, false},
    {"quick_notes", "Quick notes", PLUGIN_TYPE_MENU, false, false},
    {"key_sounds", "Key sounds", PLUGIN_TYPE_HOOK, false, false},
};
#define FAKE_PLUGIN_COUNT (sizeof(fake_plugins) / sizeof(fake_plugins[0]))

void host_plugins_set_installed(bool installed) {
    plugins_installed = installed;
    for (size_t i = 0; i < FAKE_PLUGIN_COUNT; i++) {
        fake_plugins[i].loaded    = false;
        fake_plugins[i].autostart = false;
    }
}

static char* plugin_path(fake_plugin_t const* plugin) {
    char path[64];
    snprintf(path, sizeof(path), "/int/plugins/%s", plugin->slug);
    return strdup(path);
}

static fake_plugin_t* find_plugin(char const* slug) {
    for (size_t i = 0; plugins_installed && slug != NULL && i < FAKE_PLUGIN_COUNT; i++) {
        if (strcmp(fake_plugins[i].slug, slug) == 0) {
            return &fake_plugins[i];
        }
    }
    return NULL;
}

// The menu only passes these handles back: they're never dereferenced
static plugin_context_t* plugin_handle(fake_plugin_t* plugin) {
    return (plugin_context_t*)plugin;
}

size_t plugin_manager_discover(plugin_discovery_info_t** out_plugins) {
    *out_plugins = NULL;
    if (!plugins_installed) {
        return 0;
    }
    plugin_discovery_info_t* plugins = calloc(FAKE_PLUGIN_COUNT, sizeof(plugin_discovery_info_t));
    if (plugins == NULL) {
        return 0;
    }
    for (size_t i = 0; i < FAKE_PLUGIN_COUNT; i++) {
        plugins[i].path      = plugin_path(&fake_plugins[i]);
        plugins[i].slug      = strdup(fake_plugins[i].slug);
        plugins[i].name      = strdup(fake_plugins[i].name);
        plugins[i].version   = strdup("1.0.0");
        plugins[i].type      = fake_plugins[i].type;
        plugins[i].is_loaded = fake_plugins[i].loaded;
    }
    *out_plugins = plugins;
    return FAKE_PLUGIN_COUNT;
}

void plugin_manager_free_discovery(plugin_discovery_info_t* plugins, size_t count) {
    if (plugins == NULL) {
        return;
    }
    for (size_t i = 0; i < count; i++) {
        free(plugins[i].path);
        free(plugins[i].slug);
        free(plugins[i].name);
        free(plugins[i].version);
    }
    free(plugins);
}

bool plugin_manager_get_autostart(const char* slug) {
    fake_plugin_t* plugin = find_plugin(slug);
    return plugin != NULL && plugin->autostart;
}

bool plugin_manager_set_autostart(const char* slug, bool enabled) {
    fake_plugin_t* plugin = find_plugin(slug);
    if (plugin == NULL) {
        return false;
    }
    plugin->autostart = enabled;
    return true;
}

plugin_context_t* plugin_manager_get_by_slug(const char* slug) {
    fake_plugin_t* plugin = find_plugin(slug);
    return plugin != NULL && plugin->loaded ? plugin_handle(plugin) : NULL;
}

bool plugin_manager_has_running_services(void) {
    for (size_t i = 0; plugins_installed && i < FAKE_PLUGIN_COUNT; i++) {
        if (fake_plugins[i].loaded && fake_plugins[i].type == PLUGIN_TYPE_SERVICE) {
            return true;
        }
    }
    return false;
}

plugin_context_t* plugin_manager_load(const char* path) {
    char const* slash = path != NULL ? strrchr(path, '/') : NULL;
    fake_plugin_t* plugin = find_plugin(slash != NULL ? slash + 1 : path);
    if (plugin == NULL) {
        return NULL;
    }
    plugin->loaded = true;
    return plugin_handle(plugin);
}

bool plugin_manager_unload(plugin_context_t* ctx) {
    for (size_t i = 0; i < FAKE_PLUGIN_COUNT; i++) {
        if (ctx == plugin_handle(&fake_plugins[i])) {
            fake_plugins[i].loaded = false;
            return true;
        }
    }
    return false;
}

bool plugin_manager_start_service(plugin_context_t* ctx) {
    return ctx != NULL;
}

bool plugin_manager_stop_service(plugin_context_t* ctx) {
    return ctx != NULL;
}

void plugin_manager_shutdown(void) {
}

int plugin_api_render_status_widgets(pax_buf_t* buffer, int x_right, int y, int height) {
    (void)buffer;
    (void)x_right;
    (void)y;
    (void)height;
    return 0;
}
#endif  // CONFIG_ENABLE_LAUNCHERPLUGINS

#if CONFIG_ENABLE_LAUNCHERPLUGINS
bool host_plugins_supported(void) {
    return true;
}
#else
bool host_plugins_supported(void) {
    return false;
}

void host_plugins_set_installed(bool installed) {
    (void)installed;
}
#endif

// ---- Network: there is none ----------------------------------------------------------------------------------------

struct http_session {
    http_result_t last_result;
};

http_session_t http_session_begin(const char* initial_url) {
    (void)initial_url;
    http_session_t session = calloc(1, sizeof(struct http_session));
    if (session != NULL) {
        session->last_result = HTTP_RESULT_OK;
    }
    return session;
}

void http_session_set_callback(http_session_t session, download_callback_t callback, const char* text) {
    (void)session;
    (void)callback;
    (void)text;
}

bool http_session_download_ram(http_session_t session, const char* url, uint8_t** ptr, size_t* size) {
    (void)url;
    (void)ptr;
    (void)size;
    if (session) session->last_result = HTTP_RESULT_TIMEOUT;
    return false;
}

bool http_session_post_ram(http_session_t session, const char* url, const char* content_type, const char* body,
                           size_t body_length, uint8_t** ptr, size_t* size) {
    (void)content_type;
    (void)body;
    (void)body_length;
    return http_session_download_ram(session, url, ptr, size);
}

bool http_session_download_file(http_session_t session, const char* url, const char* path) {
    (void)url;
    (void)path;
    if (session) session->last_result = HTTP_RESULT_TIMEOUT;
    return false;
}

http_result_t http_session_get_last_result(http_session_t session) {
    return session ? session->last_result : HTTP_RESULT_OTHER;
}

void http_session_end(http_session_t session) {
    free(session);
}

esp_err_t download_icons(bool delete_old_files) {
    (void)delete_old_files;
    return ESP_FAIL;
}

void ota_update(char* ota_url, ota_status_cb_t status_cb) {
    (void)ota_url;
    if (status_cb) status_cb("Not available in the simulator", 0);
}

static bool ntp_enabled = true;

bool ntp_get_enabled(void) {
    return ntp_enabled;
}

void ntp_set_enabled(bool enabled) {
    ntp_enabled = enabled;
}

// ---- Other hardware ------------------------------------------------------------------------------------------------

esp_err_t signature_sign(uint8_t* data, size_t data_length, uint8_t* signature) {
    (void)data;
    (void)data_length;
    (void)signature;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t signature_read_public_key(uint8_t* public_key) {
    (void)public_key;
    return ESP_ERR_NOT_SUPPORTED;
}

void usb_resume_log_output(void) {
}

void test_audio(void) {
}
