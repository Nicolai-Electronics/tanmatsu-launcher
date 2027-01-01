#include "menu_repository_client.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "app_management.h"
#include "app_metadata_parser.h"
#include "bsp/device.h"
#include "bsp/input.h"
#include "cJSON.h"
#include "common/display.h"
#include "common/theme.h"
#include "device_settings.h"
#include "esp_log.h"
#include "filesystem_utils.h"
#include "gui_elements.h"
#include "gui_style.h"
#include "http_download.h"
#include "icons.h"
#include "mbedtls/base64.h"
#include "gui_background.h"
#include "menu/list_search.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "menu/screen_run.h"
#include "menu_repository_client_project.h"
#include "message_dialog.h"
#include "nvs_settings.h"
#include "nvs_settings_helpers.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "pax_types.h"
#include "repository_cache.h"
#include "repository_client.h"
#include "wifi_connection.h"


extern bool wifi_stack_get_initialized(void);

static const char* TAG = "Repository client";

repository_json_data_t projects = {0};

#define ICON_WIDTH  32
#define ICON_HEIGHT 32

typedef enum {
    INSTALL_STATUS_NOT_INSTALLED = 0,
    INSTALL_STATUS_INSTALLED,
    INSTALL_STATUS_UPDATE_AVAILABLE,
} install_status_t;

typedef struct {
    const char*         name;
    const char*         slug;
    int                 index;
    pax_buf_t*          icon;
    install_status_t    status;
    app_mgmt_location_t install_location;  // Where the app is installed (if applicable)
    int                 tier;              // How well it matches the search (list_search_match(); 4: description)
    uint64_t            marks;             // The bytes of the name that matched
} project_sort_entry_t;

// What was typed to search the list (kept while the list is read again, cleared when the repository is left), and how
// many projects the view has without it
static char search_query[LIST_SEARCH_SIZE] = "";
static int  view_total                     = 0;

#define DESCRIPTION_TIER 4  // Only the description matches
#define LOOSE_TIER       5  // Only the name's letters in order (list_search_match() LIST_SEARCH_LOOSE)

#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
typedef enum {
    VIEW_MODE_APPS = 0,
    VIEW_MODE_PLUGINS,
} view_mode_t;

static view_mode_t current_view_mode = VIEW_MODE_APPS;
#endif

// Check if a project's application type for the current device is "plugin".
// Always defined: even when plugins are disabled we use it to filter plugin
// projects out of the apps view so they aren't shown as installable.
static bool is_project_plugin(cJSON* project_obj) {
    cJSON* applications = cJSON_GetObjectItem(project_obj, "application");
    if (!applications || !cJSON_IsArray(applications)) return false;

    char device_name[32] = {0};
    bsp_device_get_name(device_name, sizeof(device_name));
    size_t device_name_len = strlen(device_name);

    cJSON* app = NULL;
    cJSON_ArrayForEach(app, applications) {
        cJSON* targets = cJSON_GetObjectItem(app, "targets");
        if (!targets) continue;
        cJSON* t = NULL;
        cJSON_ArrayForEach(t, targets) {
            if (cJSON_IsString(t) && strlen(t->valuestring) == device_name_len &&
                strncasecmp(t->valuestring, device_name, device_name_len) == 0) {
                cJSON* type = cJSON_GetObjectItem(app, "type");
                return (type && cJSON_IsString(type) && strcmp(type->valuestring, "plugin") == 0);
            }
        }
    }
    return false;
}

// Read the "version" field from an installed app's metadata.json.
// Returns a malloc'd string or NULL. Caller must free.
static char* get_installed_version(const char* base_path, const char* slug) {
    char path[256];
    snprintf(path, sizeof(path), "%s/%s/metadata.json", base_path, slug);

    FILE* fd = fopen(path, "r");
    if (fd == NULL) return NULL;

    fseek(fd, 0, SEEK_END);
    size_t fsize = ftell(fd);
    fseek(fd, 0, SEEK_SET);
    char* data = malloc(fsize + 1);
    if (data == NULL) {
        fclose(fd);
        return NULL;
    }
    fread(data, 1, fsize, fd);
    data[fsize] = '\0';
    fclose(fd);

    cJSON* root = cJSON_Parse(data);
    free(data);
    if (root == NULL) return NULL;

    char*  version     = NULL;
    cJSON* version_obj = cJSON_GetObjectItem(root, "version");
    if (version_obj != NULL && cJSON_IsString(version_obj)) {
        version = strdup(version_obj->valuestring);
    } else if (version_obj != NULL && cJSON_IsNumber(version_obj)) {
        size_t len = snprintf(NULL, 0, "%d", version_obj->valueint);
        version    = malloc(len + 1);
        if (version != NULL) {
            snprintf(version, len + 1, "%d", version_obj->valueint);
        }
    }

    cJSON_Delete(root);
    return version;
}

// Check install status of an app/plugin by slug. Compares version strings.
// Sets location if installed.
static install_status_t check_install_status(const char* slug, const char* repo_version,
                                             app_mgmt_location_t* out_location, bool is_plugin) {
    const char*         base_paths[2];
    app_mgmt_location_t locs[2];
    if (is_plugin) {
        base_paths[0] = "/sd/plugins";
        base_paths[1] = "/int/plugins";
        locs[0]       = APP_MGMT_LOCATION_SD_PLUGINS;
        locs[1]       = APP_MGMT_LOCATION_INTERNAL_PLUGINS;
    } else {
        base_paths[0] = "/sd/apps";
        base_paths[1] = "/int/apps";
        locs[0]       = APP_MGMT_LOCATION_SD;
        locs[1]       = APP_MGMT_LOCATION_INTERNAL;
    }

    for (int i = 0; i < 2; i++) {
        char check_path[256];
        snprintf(check_path, sizeof(check_path), "%s/%s", base_paths[i], slug);
        if (!fs_utils_exists(check_path)) continue;

        if (out_location != NULL) {
            *out_location = locs[i];
        }

        char* installed_version = get_installed_version(base_paths[i], slug);
        if (installed_version == NULL) {
            return INSTALL_STATUS_INSTALLED;  // Installed but can't read version
        }

        bool versions_match = (repo_version != NULL && strcmp(installed_version, repo_version) == 0);
        free(installed_version);

        return versions_match ? INSTALL_STATUS_INSTALLED : INSTALL_STATUS_UPDATE_AVAILABLE;
    }
    return INSTALL_STATUS_NOT_INSTALLED;
}

// Decode a base64-encoded PNG into a pax_buf_t. Returns NULL on failure.
static pax_buf_t* decode_base64_icon(const char* base64_data) {
    size_t b64_len     = strlen(base64_data);
    size_t decoded_len = 0;

    // Get decoded size
    if (mbedtls_base64_decode(NULL, 0, &decoded_len, (const unsigned char*)base64_data, b64_len) !=
        MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL) {
        return NULL;
    }

    uint8_t* png_data = malloc(decoded_len);
    if (png_data == NULL) {
        return NULL;
    }

    size_t actual_len = 0;
    if (mbedtls_base64_decode(png_data, decoded_len, &actual_len, (const unsigned char*)base64_data, b64_len) != 0) {
        free(png_data);
        return NULL;
    }

    pax_buf_t* icon = calloc(1, sizeof(pax_buf_t));
    if (icon == NULL) {
        free(png_data);
        return NULL;
    }

    if (!display_image_decode_png_buf(icon, png_data, actual_len)) {
        free(icon);
        free(png_data);
        return NULL;
    }
    display_image_move_to_spiram(icon);

    free(png_data);
    return icon;
}

// Create a transparent 32x32 placeholder icon for alignment
static pax_buf_t* create_placeholder_icon(void) {
    pax_buf_t* icon = calloc(1, sizeof(pax_buf_t));
    if (icon == NULL) return NULL;
    display_image_init(icon, ICON_WIDTH, ICON_HEIGHT);
    display_image_move_to_spiram(icon);
    return icon;
}

// Parallel array of install status, indexed by list position (after sorting).
// Allocated in create_project_list, freed by caller.
static install_status_t*    project_statuses  = NULL;
static app_mgmt_location_t* project_locations = NULL;
static int*                 project_indices   = NULL;
static int                  project_count     = 0;
static bool                 has_updates       = false;

static cJSON* get_project_by_index(cJSON* json_projects, int index) {
    return cJSON_GetArrayItem(json_projects, index);
}

static void free_project_info(void) {
    free(project_statuses);
    free(project_locations);
    free(project_indices);
    project_statuses  = NULL;
    project_locations = NULL;
    project_indices   = NULL;
    project_count     = 0;
    has_updates       = false;
}

static int compare_projects_by_name(const void* a, const void* b) {
    const project_sort_entry_t* ea = (const project_sort_entry_t*)a;
    const project_sort_entry_t* eb = (const project_sort_entry_t*)b;
    if (ea->tier != eb->tier) {
        return ea->tier - eb->tier;  // The best matches of a search first
    }
    return strcasecmp(ea->name, eb->name);
}

// Install status cache: per JSON array entry, filled as collect_projects() reads it, so a search (which builds the list
// again on every key) doesn't read the file systems again. Cleared on every pass of the list screen, after an action.
static install_status_t*    status_cache        = NULL;
static app_mgmt_location_t* location_cache      = NULL;
static bool*                status_cache_valid  = NULL;
static int                  status_cache_size   = 0;
static bool                 status_cache_plugins = false;

static void status_cache_clear(void) {
    free(status_cache);
    free(location_cache);
    free(status_cache_valid);
    status_cache       = NULL;
    location_cache     = NULL;
    status_cache_valid = NULL;
    status_cache_size  = 0;
}

static void status_cache_prepare(int size, bool plugins) {
    if (status_cache != NULL && status_cache_size == size && status_cache_plugins == plugins) {
        return;
    }
    status_cache_clear();
    status_cache       = calloc(size > 0 ? size : 1, sizeof(install_status_t));
    location_cache     = calloc(size > 0 ? size : 1, sizeof(app_mgmt_location_t));
    status_cache_valid = calloc(size > 0 ? size : 1, sizeof(bool));
    if (status_cache == NULL || location_cache == NULL || status_cache_valid == NULL) {
        status_cache_clear();  // Works without, only slower
        return;
    }
    status_cache_size    = size;
    status_cache_plugins = plugins;
}

// Icon cache: one pax_buf_t* per JSON array entry, populated once after loading projects.
static pax_buf_t** icon_cache      = NULL;
static int         icon_cache_size = 0;

static void free_icon_cache(void) {
    if (icon_cache == NULL) return;
    for (int j = 0; j < icon_cache_size; j++) {
        if (icon_cache[j] != NULL) {
            pax_buf_destroy(icon_cache[j]);
            free(icon_cache[j]);
        }
    }
    free(icon_cache);
    icon_cache      = NULL;
    icon_cache_size = 0;
}

// Tear down all module-level state owned by menu_repository_client.
// Safe to call multiple times; leaves everything in a {0} state.
static void free_repository_menu_state(void) {
    free_repository_data_json(&projects);
    free_project_info();
    free_icon_cache();
    status_cache_clear();
}

static pax_buf_t* decode_png_icon(const uint8_t* png_data, size_t png_size) {
    pax_buf_t* icon = calloc(1, sizeof(pax_buf_t));
    if (icon == NULL) return NULL;
    if (!display_image_decode_png_buf(icon, png_data, png_size)) {
        free(icon);
        return NULL;
    }
    display_image_move_to_spiram(icon);
    return icon;
}

// The 32x32 icon file name of a project entry, and the key its cached copy is stored under: the icon is downloaded
// again when the project's version or icon file name changes
static const char* get_icon_file(cJSON* entry_obj, char* out_key, size_t key_len) {
    cJSON* project_obj = cJSON_GetObjectItem(entry_obj, "project");
    cJSON* icon_obj    = project_obj ? cJSON_GetObjectItem(project_obj, "icon") : NULL;
    cJSON* icon_32     = icon_obj ? cJSON_GetObjectItem(icon_obj, "32x32") : NULL;
    if (icon_32 == NULL || !cJSON_IsString(icon_32)) return NULL;
    cJSON* version_obj = cJSON_GetObjectItem(project_obj, "version");
    if (cJSON_IsString(version_obj)) {
        snprintf(out_key, key_len, "%s/%s", version_obj->valuestring, icon_32->valuestring);
    } else if (cJSON_IsNumber(version_obj)) {
        snprintf(out_key, key_len, "%d/%s", version_obj->valueint, icon_32->valuestring);
    } else {
        snprintf(out_key, key_len, "/%s", icon_32->valuestring);
    }
    return icon_32->valuestring;
}

// Decode base64 icons, load cached icons from the SD card and download missing ones into the icon cache.
// Called once after loading the project list.
static void load_all_icons(cJSON* json_projects) {
    int total = cJSON_GetArraySize(json_projects);
    if (total <= 0) return;

    icon_cache      = calloc(total, sizeof(pax_buf_t*));
    icon_cache_size = total;
    if (icon_cache == NULL) return;

    uint8_t download_icons = DEFAULT_REPO_DOWNLOAD_ICONS;
    nvs_settings_get_u8(NVS_KEY_REPO_DOWNLOAD_ICONS, DEFAULT_REPO_DOWNLOAD_ICONS, &download_icons);

    char server[128] = {0};
    nvs_settings_get_repo_server(server, sizeof(server), DEFAULT_REPO_SERVER);
    bool use_cache = false;
    if (download_icons) {
        char source[192];
        repository_client_get_source(server, source, sizeof(source));
        use_cache = repository_cache_begin(source);
    }

    // First pass: decode base64 icons from the JSON and load cached icons
    int    missing_count = 0;
    int    idx           = 0;
    cJSON* entry_obj;
    cJSON_ArrayForEach(entry_obj, json_projects) {
        cJSON* icon_str = cJSON_GetObjectItem(entry_obj, "icon");
        if (icon_str != NULL && cJSON_IsString(icon_str)) {
            icon_cache[idx] = decode_base64_icon(icon_str->valuestring);
        }
        char icon_key[96];
        if (icon_cache[idx] == NULL && get_icon_file(entry_obj, icon_key, sizeof(icon_key)) != NULL) {
            cJSON*   slug_obj = cJSON_GetObjectItem(entry_obj, "slug");
            uint8_t* png_data = NULL;
            size_t   png_size = 0;
            if (use_cache && cJSON_IsString(slug_obj) &&
                repository_cache_load_icon(slug_obj->valuestring, icon_key, &png_data, &png_size)) {
                icon_cache[idx] = decode_png_icon(png_data, png_size);
                free(png_data);
            }
            if (icon_cache[idx] == NULL) missing_count++;
        }
        idx++;
    }

    // Second pass: download missing icons using a single keepalive connection
    if (missing_count > 0 && download_icons) {
        repository_json_data_t info           = {0};
        char                   data_path[128] = {0};
        bool                   have_data_path = false;
        if (load_information(server, &info)) {
            cJSON* dp = cJSON_GetObjectItem(info.json, "data_path");
            if (dp != NULL && cJSON_IsString(dp)) {
                snprintf(data_path, sizeof(data_path), "%s", dp->valuestring);
                have_data_path = true;
            }
            free_repository_data_json(&info);
        }

        if (have_data_path) {
            char url[384];
            snprintf(url, sizeof(url), "%s%s", server, data_path);
            http_session_t session = http_session_begin(url);
            if (session != NULL) {
                int download_num = 0;
                idx              = 0;
                cJSON_ArrayForEach(entry_obj, json_projects) {
                    if (icon_cache[idx] != NULL) {
                        idx++;
                        continue;
                    }

                    cJSON*      slug_obj = cJSON_GetObjectItem(entry_obj, "slug");
                    char        icon_key[96];
                    const char* icon_32 = get_icon_file(entry_obj, icon_key, sizeof(icon_key));
                    if (!cJSON_IsString(slug_obj) || icon_32 == NULL) {
                        idx++;
                        continue;
                    }

                    download_num++;
                    char busy_msg[64];
                    snprintf(busy_msg, sizeof(busy_msg), "Downloading icons (%d/%d)...", download_num, missing_count);
                    progress_dialog(get_icon(ICON_STOREFRONT), "Repository", busy_msg,
                                    (download_num * 100) / missing_count, true);

                    snprintf(url, sizeof(url), "%s%s/%s/%s", server, data_path, slug_obj->valuestring, icon_32);
                    uint8_t* png_data = NULL;
                    size_t   png_size = 0;
                    if (http_session_download_ram(session, url, &png_data, &png_size) && png_data != NULL) {
                        icon_cache[idx] = decode_png_icon(png_data, png_size);
                        if (icon_cache[idx] != NULL && use_cache) {
                            repository_cache_store_icon(slug_obj->valuestring, icon_key, png_data, png_size);
                        }
                        free(png_data);
                    }
                    idx++;
                }
                http_session_end(session);
            }
        }
    }
    if (use_cache) {
        repository_cache_commit();
    }

    // Fill remaining NULLs with placeholder icons
    if (download_icons) {
        for (int j = 0; j < total; j++) {
            if (icon_cache[j] == NULL) {
                icon_cache[j] = create_placeholder_icon();
            }
        }
    }
}

// Fill project_statuses, project_locations and project_indices with the apps or the plugins of the project list that
// match query (NULL or "": all), the best matches first and otherwise by name. Returns the sorted entries (the caller
// frees them), or NULL when there are none.
static project_sort_entry_t* collect_projects(cJSON* json_projects, bool want_plugins, char const* query) {
    free_project_info();

    // Count valid entries matching the view
    int    total = 0;
    cJSON* entry_obj;
    cJSON_ArrayForEach(entry_obj, json_projects) {
        cJSON* project_obj = cJSON_GetObjectItem(entry_obj, "project");
        if (project_obj != NULL && cJSON_GetObjectItem(project_obj, "name") != NULL) {
            if (is_project_plugin(project_obj) == want_plugins) {
                total++;
            }
        }
    }

    if (total == 0) {
        return NULL;
    }

    // Collect entries for sorting
    project_sort_entry_t* sorted = malloc(sizeof(project_sort_entry_t) * total);
    if (sorted == NULL) {
        return NULL;
    }

    int  i          = 0;
    int  idx        = 0;
    bool any_update = false;
    status_cache_prepare(cJSON_GetArraySize(json_projects), want_plugins);
    cJSON_ArrayForEach(entry_obj, json_projects) {
        cJSON* slug_obj = cJSON_GetObjectItem(entry_obj, "slug");
        if (slug_obj == NULL) {
            ESP_LOGE(TAG, "Slug object is NULL for entry %d", idx);
            idx++;
            continue;
        }
        cJSON* project_obj = cJSON_GetObjectItem(entry_obj, "project");
        if (project_obj == NULL) {
            ESP_LOGE(TAG, "Project object is NULL for entry %d", idx);
            idx++;
            continue;
        }
        cJSON* name_obj = cJSON_GetObjectItem(project_obj, "name");
        if (name_obj == NULL) {
            ESP_LOGE(TAG, "Name object is NULL for entry %d", idx);
            idx++;
            continue;
        }
        // Filter by current view mode
        if (is_project_plugin(project_obj) != want_plugins) {
            idx++;
            continue;
        }
        sorted[i].name  = name_obj->valuestring;
        sorted[i].slug  = slug_obj->valuestring;
        sorted[i].index = idx;
        sorted[i].icon  = NULL;
        sorted[i].tier  = 0;
        sorted[i].marks = 0;
        // Check install status by comparing version strings (once per pass: it reads the file systems)
        if (idx < status_cache_size && status_cache_valid[idx]) {
            sorted[i].status           = status_cache[idx];
            sorted[i].install_location = location_cache[idx];
        } else {
            sorted[i].install_location = want_plugins ? APP_MGMT_LOCATION_INTERNAL_PLUGINS : APP_MGMT_LOCATION_INTERNAL;
            cJSON*      version_obj    = cJSON_GetObjectItem(project_obj, "version");
            char        repo_version_buf[32] = {0};
            const char* repo_version         = NULL;
            if (version_obj != NULL && cJSON_IsString(version_obj)) {
                repo_version = version_obj->valuestring;
            } else if (version_obj != NULL && cJSON_IsNumber(version_obj)) {
                snprintf(repo_version_buf, sizeof(repo_version_buf), "%d", version_obj->valueint);
                repo_version = repo_version_buf;
            }
            sorted[i].status =
                check_install_status(slug_obj->valuestring, repo_version, &sorted[i].install_location, want_plugins);
            if (idx < status_cache_size) {
                status_cache[idx]       = sorted[i].status;
                location_cache[idx]     = sorted[i].install_location;
                status_cache_valid[idx] = true;
            }
        }
        if (sorted[i].status == INSTALL_STATUS_UPDATE_AVAILABLE) {
            any_update = true;  // Of the whole view, not only what the search finds
        }
        if (query != NULL && query[0] != '\0') {
            sorted[i].tier = list_search_match(name_obj->valuestring, query, &sorted[i].marks);
            if (sorted[i].tier < 0 || sorted[i].tier == LIST_SEARCH_LOOSE) {
                cJSON* description_obj = cJSON_GetObjectItem(project_obj, "description");
                if (cJSON_IsString(description_obj) && list_search_in_text(description_obj->valuestring, query)) {
                    sorted[i].tier  = DESCRIPTION_TIER;
                    sorted[i].marks = 0;
                } else if (sorted[i].tier == LIST_SEARCH_LOOSE) {
                    sorted[i].tier = LOOSE_TIER;
                } else {
                    idx++;
                    continue;
                }
            }
        }


        // Look up icon from the pre-populated cache (indexed by JSON array position)
        sorted[i].icon = (idx < icon_cache_size) ? icon_cache[idx] : NULL;

        i++;
        idx++;
    }

    qsort(sorted, i, sizeof(project_sort_entry_t), compare_projects_by_name);
    if (i > 0 && sorted[0].tier < LOOSE_TIER) {
        while (i > 0 && sorted[i - 1].tier == LOOSE_TIER) {
            i--;  // Letters in order only count when nothing matches better
        }
    }
    view_total = total;

    // Save status info in parallel arrays (indexed by list position after sort)
    if (i == 0) {
        free(sorted);
        has_updates = any_update;
        return NULL;  // Nothing matches the search
    }
    project_statuses  = malloc(sizeof(install_status_t) * i);
    project_locations = malloc(sizeof(app_mgmt_location_t) * i);
    project_indices   = malloc(sizeof(int) * i);
    if (project_statuses == NULL || project_locations == NULL || project_indices == NULL) {
        free_project_info();
        free(sorted);
        return NULL;
    }
    project_count = i;
    has_updates   = any_update;

    for (int j = 0; j < i; j++) {
        project_statuses[j]  = sorted[j].status;
        project_locations[j] = sorted[j].install_location;
        project_indices[j]   = sorted[j].index;
    }
    return sorted;
}

static pgui_elem_t* create_project_list(cJSON* json_projects) {
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
    bool want_plugins = (current_view_mode == VIEW_MODE_PLUGINS);
#else
    // When plugin support is disabled, never list plugins.
    bool want_plugins = false;
#endif

    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return NULL;
    }

    project_sort_entry_t* sorted = collect_projects(json_projects, want_plugins, search_query);
    if (sorted == NULL) {
        return list;
    }

    for (int j = 0; j < project_count; j++) {
        const char* prefix;
        switch (sorted[j].status) {
            case INSTALL_STATUS_UPDATE_AVAILABLE:
                prefix = "[U]";
                break;
            case INSTALL_STATUS_INSTALLED:
                prefix = "[I]";
                break;
            default:
                prefix = "   ";
                break;
        }
        char label[128];
        int  offset = snprintf(label, sizeof(label), "%s ", prefix);
        snprintf(label + offset, sizeof(label) - offset, "%s", sorted[j].name);
        pgui_elem_t* item = gui_list_item_new(label, sorted[j].icon);
        if (item != NULL) {
            gui_item_set_marks(item, sorted[j].marks << offset);
            if (sorted[j].tier == DESCRIPTION_TIER) {
                gui_item_set_right_text(item, "in description");
            }
            pgui_child_append(list, item);
        }
    }

    free(sorted);
    return list;
}

static void download_callback(size_t download_position, size_t file_size, const char* status_text) {
    if (file_size == 0) return;
    uint8_t        percentage      = 100 * download_position / file_size;
    static uint8_t last_percentage = 0;
    if (percentage == last_percentage) return;
    last_percentage = percentage;
    char text[64];
    snprintf(text, sizeof(text), "%s (%u%%)", status_text ? status_text : "Downloading", percentage);
    progress_dialog(get_icon(ICON_DOWNLOADING), "Downloading", text, percentage, true);
}

// What the list screen leaves for: the action runs after the screen loop has returned, at a shallow stack depth (an
// install has its own HTTPS/TLS handshake; see menu_repository_client_project.h)
typedef enum {
    LIST_RESULT_OPEN = 1,     // Accept: install, update or re-install the selected project
    LIST_RESULT_DELETE,       // F5 / Select: delete the selected project
    LIST_RESULT_UPDATE_ALL,   // F6 / Start: update every project with an update
    LIST_RESULT_TOGGLE_VIEW,  // F2: switch between apps and plugins
} list_result_t;

typedef struct {
    // The footer for the selected project, in two copies: a changed footer goes into the other copy, and pointing the
    // screen at it redraws the whole screen (as the old code did when the selected project's status changed)
    gui_element_icontext_t footer_left[2][5];
    size_t                 footer_left_count[2];
    char                   footer_right_text[2][64];
    gui_element_icontext_t footer_right[2][1];
    int                    footer_current;
    int                    panel_drawn;  // The list position the details panel shows (-1: none yet)
} list_screen_t;

static install_status_t selected_status(gui_screen_t* screen) {
    size_t pos = pgui_get_selection(screen->root);
    if (pos < (size_t)project_count && project_statuses != NULL) {
        return project_statuses[pos];
    }
    return INSTALL_STATUS_NOT_INSTALLED;
}

static void build_footer(list_screen_t* state, int slot, install_status_t status) {
    bool is_installed             = status == INSTALL_STATUS_INSTALLED || status == INSTALL_STATUS_UPDATE_AVAILABLE;
    gui_element_icontext_t* left  = state->footer_left[slot];
    size_t                  count = 0;
    const char*             action_text;
#if defined(GAMEPAD_UI)
    left[count++] = (gui_element_icontext_t){NULL, MCH2022_SYM_B " Back"};
    if (is_installed) {
        left[count++] = (gui_element_icontext_t){NULL, MCH2022_SYM_SELECT " Remove"};
    }
    switch (status) {
        case INSTALL_STATUS_UPDATE_AVAILABLE:
            action_text = MCH2022_SYM_A " Update";
            break;
        case INSTALL_STATUS_INSTALLED:
            action_text = MCH2022_SYM_A " Re-Install";
            break;
        default:
            action_text = MCH2022_SYM_A " Install";
            break;
    }
    snprintf(state->footer_right_text[slot], sizeof(state->footer_right_text[slot]), "%s", action_text);
#else
    left[count++] = (gui_element_icontext_t){get_icon(ICON_ESC), "/"};
    left[count++] = (gui_element_icontext_t){get_icon(ICON_F1), "Back"};
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
    left[count++] =
        (gui_element_icontext_t){get_icon(ICON_F2), current_view_mode == VIEW_MODE_APPS ? "Plugins" : "Apps"};
#endif
    if (is_installed) {
        left[count++] = (gui_element_icontext_t){get_icon(ICON_F5), FOOTER_TEXT("Remove", "Del")};
    }
    if (has_updates) {
        left[count++] = (gui_element_icontext_t){get_icon(ICON_F6), "Update all"};
    }
    switch (status) {
        case INSTALL_STATUS_UPDATE_AVAILABLE:
            action_text = "⏎ Update";
            break;
        case INSTALL_STATUS_INSTALLED:
            action_text = "⏎ Re-Install";
            break;
        default:
            action_text = "⏎ Install";
            break;
    }
    snprintf(state->footer_right_text[slot], sizeof(state->footer_right_text[slot]), FOOTER_TEXT("↑ / ↓ | %s", "%s"),
             action_text);
#endif
    state->footer_left_count[slot] = count;
    state->footer_right[slot][0]   = (gui_element_icontext_t){NULL, state->footer_right_text[slot]};
}

static bool footer_equal(list_screen_t const* state) {
    int    a     = state->footer_current;
    int    b     = 1 - a;
    size_t count = state->footer_left_count[a];
    if (count != state->footer_left_count[b] || strcmp(state->footer_right_text[a], state->footer_right_text[b]) != 0) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (state->footer_left[a][i].icon != state->footer_left[b][i].icon ||
            strcmp(state->footer_left[a][i].text, state->footer_left[b][i].text) != 0) {
            return false;
        }
    }
    return true;
}

static void on_before_draw(gui_screen_t* screen, bool full) {
    (void)full;
    list_screen_t* state = screen->user_ctx;
    int            next  = 1 - state->footer_current;
    build_footer(state, next, selected_status(screen));
    if (screen->footer_left == NULL || !footer_equal(state)) {
        state->footer_current      = next;
        screen->footer_left        = state->footer_left[next];
        screen->footer_left_count  = state->footer_left_count[next];
        screen->footer_right       = state->footer_right[next];
        screen->footer_right_count = 1;
    }
}

// ---- The details panel: the selected project's icon, name, version, author, category, status and description, right
// of the list on wide displays and below it on tall ones; small displays have none

typedef enum {
    PANEL_NONE,
    PANEL_RIGHT,
    PANEL_BELOW,
} panel_place_t;

static panel_place_t panel_place(pax_buf_t* buffer) {
    int width = pax_buf_get_width(buffer), height = pax_buf_get_height(buffer);
    if (FOOTER_TEXT(false, true) || width < 600) {
        return PANEL_NONE;
    }
    return height >= width ? PANEL_BELOW : PANEL_RIGHT;
}

// The space the panel takes from the content area
static void panel_reserve(gui_screen_t* screen, pax_buf_t* buffer) {
    pax_vec2_t area = menu_calc_position(buffer, get_theme());
    switch (panel_place(buffer)) {
        case PANEL_RIGHT:
            screen->reserve_right = (int)((area.x1 - area.x0) * 0.44f);
            break;
        case PANEL_BELOW:
            screen->reserve_bottom = (int)((area.y1 - area.y0) * 0.36f);
            break;
        default:
            break;
    }
}

static char const* json_string(cJSON* object, char const* key) {
    cJSON* item = cJSON_GetObjectItem(object, key);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

// Draws text shortened with "..." to fit width
static void draw_fitted(pax_buf_t* buffer, pax_col_t color, pax_font_t const* font, float size, float x, float y,
                        float width, char const* text) {
    char fitted[160];
    snprintf(fitted, sizeof(fitted), "%s", text);
    size_t length = strlen(fitted);
    if (pax_text_size(font, size, fitted).x > width) {
        while (length > 0) {
            length--;
            while (length > 0 && ((unsigned char)fitted[length] & 0xC0) == 0x80) length--;  // Whole UTF-8 characters
            snprintf(fitted + length, sizeof(fitted) - length, "...");
            if (pax_text_size(font, size, fitted).x <= width) break;
        }
    }
    pax_draw_text(buffer, color, font, size, x, y, fitted);
}

static void draw_panel(gui_screen_t* screen, pax_buf_t* buffer, int pos) {
    gui_theme_t* theme = get_theme();
    pax_vec2_t   area  = menu_calc_position(buffer, theme);
    float        x0, y0, x1 = area.x1, y1 = area.y1;
    if (screen->reserve_right > 0) {
        x0 = area.x1 - screen->reserve_right + 10;
        y0 = area.y0;
    } else {
        x0 = area.x0;
        y0 = area.y1 - screen->reserve_bottom + 8;
    }
    gui_background_fill(buffer, theme, x0, y0, x1 - x0, y1 - y0);
    if (pos < 0 || pos >= project_count) {
        return;
    }
    cJSON* wrapper = get_project_by_index(projects.json, project_indices[pos]);
    cJSON* project = wrapper ? cJSON_GetObjectItem(wrapper, "project") : NULL;
    if (project == NULL) {
        return;
    }
    pax_col_t fg     = theme->palette.color_foreground;
    pax_col_t dim    = pax_col_lerp(150, theme->palette.color_background, fg);
    pax_col_t accent = theme->palette.color_highlight_primary;
    float     size   = theme->menu.text_height;  // The font's own size everywhere: scaled bitmap fonts blur
    float     pad    = 12;
    pax_simple_rect(buffer, theme->palette.color_background, x0, y0, x1 - x0, y1 - y0);  // Text reads better on a plain area
    pax_outline_rect(buffer, dim, x0, y0, x1 - x0 - 1, y1 - y0 - 1);

    int        index = project_indices[pos];
    pax_buf_t* icon  = index < icon_cache_size ? icon_cache[index] : NULL;
    float      tx    = x0 + pad;
    if (icon != NULL) {
        pax_draw_image_sized(buffer, icon, x0 + pad, y0 + pad, 64, 64);
        tx += 64 + pad;
    }
    char const* name = json_string(project, "name");
    float text_width = x1 - pad - tx;
    draw_fitted(buffer, fg, theme->menu.text_font, size, tx, y0 + pad, text_width, name ? name : "");

    char        meta[128];
    char const* version  = json_string(project, "version");
    char const* author   = json_string(project, "author");
    cJSON*      cats     = cJSON_GetObjectItem(project, "categories");
    cJSON*      category = cJSON_IsArray(cats) ? cJSON_GetArrayItem(cats, 0) : NULL;
    char        category_label[48] = "";
    if (cJSON_IsString(category)) {
        snprintf(category_label, sizeof(category_label), "%s", category->valuestring);
        category_label[0] = toupper((unsigned char)category_label[0]);
        for (char* c = category_label; *c; c++) {
            if (*c == '_') *c = ' ';
        }
    }
    snprintf(meta, sizeof(meta), "%s%s%s%s%s", version ? version : "", version && author ? "  ·  " : "",
             author ? author : "", category_label[0] && (version || author) ? "  ·  " : "", category_label);
    draw_fitted(buffer, dim, theme->menu.text_font, size, tx, y0 + pad + size * 1.4f, text_width, meta);

    char const* status = NULL;
    bool        on_sd  = project_locations[pos] == APP_MGMT_LOCATION_SD || project_locations[pos] == APP_MGMT_LOCATION_SD_PLUGINS;
    if (project_statuses[pos] == INSTALL_STATUS_UPDATE_AVAILABLE) {
        status = "Update available";
    } else if (project_statuses[pos] == INSTALL_STATUS_INSTALLED) {
        status = on_sd ? "Installed (SD card)" : "Installed";
    }
    if (status != NULL) {
        pax_draw_text(buffer, accent, theme->menu.text_font, size, tx, y0 + pad + size * 2.8f, status);
    }

    float       top    = y0 + pad + (icon != NULL ? 64 : size * 3.6f) + pad;
    float       bottom = y1 - pad - size;
    char const* description = json_string(project, "description");
    if (description != NULL) {
        gui_draw_text_wrapped(buffer, fg, theme->menu.text_font, size, size * 1.25f,
                              (pax_vec2_t){x0 + pad, top, x1 - pad, bottom - 4}, description);
    }
    char        footer[160];
    char const* license = json_string(project, "license_type");
    char const* url     = json_string(project, "repository_url");
    if (url != NULL && strncmp(url, "https://", 8) == 0) url += 8;
    snprintf(footer, sizeof(footer), "%s%s%s", license ? license : "", license && url ? "  ·  " : "", url ? url : "");
    draw_fitted(buffer, dim, theme->menu.text_font, size, x0 + pad, bottom, x1 - x0 - 2 * pad, footer);
}

// ---- Search

static int search_bar_height(void) {
    return search_query[0] != '\0' ? (int)get_theme()->menu.list_entry_height + 6 : 0;
}

// Shows the list for the current search in place of the old one
static void apply_search(gui_screen_t* screen) {
    pgui_elem_t* list = create_project_list(projects.json);
    if (list == NULL) {
        return;
    }
    pgui_delete_recursive(screen->root);
    screen->root        = list;
    screen->reserve_top = search_bar_height();
    if (pgui_child_get(list, 0) != NULL) {
        gui_container_select(list, 0);
    }
    ((list_screen_t*)screen->user_ctx)->panel_drawn = -1;
}

static void on_draw(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    list_screen_t* state = screen->user_ctx;
    gui_theme_t*   theme = get_theme();
    pax_vec2_t     area  = menu_calc_position(buffer, theme);
    if (full && search_query[0] != '\0') {
        list_search_draw_bar(buffer, theme, area.x0 + 1, area.y0, area.x1 - area.x0 - screen->reserve_right - 2, NULL,
                             search_query, project_count, view_total);
    }
    if (full && project_count == 0) {
        char text[64];
        snprintf(text, sizeof(text), search_query[0] != '\0' ? "No projects match \"%s\"" : "No projects",
                 search_query);
        pax_draw_text(buffer, theme->palette.color_foreground, theme->footer.text_font, theme->footer.text_height,
                      area.x0 + 8, area.y0 + search_bar_height() + 8, text);
    }
    if (screen->reserve_right > 0 || screen->reserve_bottom > 0) {
        int pos = project_count > 0 ? (int)pgui_get_selection(screen->root) : -1;
        if (full || pos != state->panel_drawn) {
            draw_panel(screen, buffer, pos);
            state->panel_drawn = pos;
        }
    }
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (list_search_type(search_query, sizeof(search_query), event)) {
        apply_search(screen);
        return GUI_SCREEN_INPUT_REDRAW;
    }
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    bool selected = pgui_child_get(screen->root, pgui_get_selection(screen->root)) != NULL;
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_BACKSPACE: {
            size_t length = strlen(search_query);
            if (length > 0) {
                search_query[length - 1] = '\0';
                apply_search(screen);
                return GUI_SCREEN_INPUT_REDRAW;
            }
            return GUI_SCREEN_INPUT_HANDLED;
        }
        case BSP_INPUT_NAVIGATION_KEY_ESC:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
            if (search_query[0] != '\0') {  // Esc clears the search first
                search_query[0] = '\0';
                apply_search(screen);
                return GUI_SCREEN_INPUT_REDRAW;
            }
            gui_screen_exit(screen, GUI_SCREEN_RESULT_BACK);
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_RETURN:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
        case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS:
            if (selected) {
                gui_screen_exit(screen, LIST_RESULT_OPEN);
            }
            return GUI_SCREEN_INPUT_HANDLED;
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
        case BSP_INPUT_NAVIGATION_KEY_F2:
            gui_screen_exit(screen, LIST_RESULT_TOGGLE_VIEW);
            return GUI_SCREEN_INPUT_HANDLED;
#endif
        case BSP_INPUT_NAVIGATION_KEY_F5:
        case BSP_INPUT_NAVIGATION_KEY_SELECT:
            if (selected && selected_status(screen) != INSTALL_STATUS_NOT_INSTALLED) {
                gui_screen_exit(screen, LIST_RESULT_DELETE);
            }
            return GUI_SCREEN_INPUT_HANDLED;
        case BSP_INPUT_NAVIGATION_KEY_F6:
        case BSP_INPUT_NAVIGATION_KEY_START:
            if (has_updates) {
                gui_screen_exit(screen, LIST_RESULT_UPDATE_ALL);
            }
            return GUI_SCREEN_INPUT_HANDLED;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
}

static const char* project_slug(size_t pos) {
    cJSON* wrapper  = get_project_by_index(projects.json, project_indices[pos]);
    cJSON* slug_obj = wrapper ? cJSON_GetObjectItem(wrapper, "slug") : NULL;
    return slug_obj != NULL ? slug_obj->valuestring : NULL;
}

// Accept on a project: update or re-install it where it is (after a question), or open its details to install it
static void open_project(const char* server, size_t pos) {
    if (project_statuses[pos] != INSTALL_STATUS_NOT_INSTALLED) {
        // Update or re-install: confirm, use existing location
        const char* action_name = (project_statuses[pos] == INSTALL_STATUS_UPDATE_AVAILABLE) ? "Update" : "Re-install";
        const char* slug        = project_slug(pos);
        char        confirm_msg[128];
        snprintf(confirm_msg, sizeof(confirm_msg), "%s this app?", action_name);
        message_dialog_return_type_t msg_ret = adv_dialog_yes_no(get_icon(ICON_HELP), action_name, confirm_msg);
        if (msg_ret == MSG_DIALOG_RETURN_OK && slug != NULL) {
            busy_dialog(get_icon(ICON_STOREFRONT), "Repository", "Installing...", true);
            app_mgmt_install(server, slug, project_locations[pos], download_callback);
        }
        return;
    }

    // Not installed: open project detail with location picker
    cJSON* wrapper = get_project_by_index(projects.json, project_indices[pos]);
    if (wrapper == NULL) {
        ESP_LOGE(TAG, "Wrapper object is NULL");
        return;
    }
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
    const char* needed_interpreter = menu_repository_client_project(wrapper, current_view_mode == VIEW_MODE_PLUGINS);
#else
    const char* needed_interpreter = menu_repository_client_project(wrapper, false);
#endif
    // Installing the interpreter itself happens here, after menu_repository_client_project() has fully returned,
    // rather than nested inside it: it involves its own HTTPS/TLS handshake, and stacking that inside an already-deep
    // call chain overflowed the task's stack in practice.
    if (needed_interpreter != NULL) {
        menu_repository_client_prompt_install_interpreter(needed_interpreter);
    }
}

static void delete_project(size_t pos) {
    const char* slug = project_slug(pos);
    if (slug == NULL) return;

#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
    const char* delete_title = (current_view_mode == VIEW_MODE_PLUGINS) ? "Delete Plugin" : "Delete App";
    const char* delete_msg   = (current_view_mode == VIEW_MODE_PLUGINS) ? "Do you really want to delete the plugin?"
                                                                        : "Do you really want to delete the app?";
#else
    const char* delete_title = "Delete App";
    const char* delete_msg   = "Do you really want to delete the app?";
#endif
    message_dialog_return_type_t msg_ret = adv_dialog_yes_no(get_icon(ICON_HELP), delete_title, delete_msg);
    if (msg_ret != MSG_DIALOG_RETURN_OK) {
        return;
    }
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
    if (current_view_mode == VIEW_MODE_PLUGINS) {
        app_mgmt_uninstall(slug, APP_MGMT_LOCATION_INTERNAL_PLUGINS);
        app_mgmt_uninstall(slug, APP_MGMT_LOCATION_SD_PLUGINS);
        return;
    }
#endif
    app_mgmt_uninstall(slug, APP_MGMT_LOCATION_INTERNAL);
    app_mgmt_uninstall(slug, APP_MGMT_LOCATION_SD);
}

static int count_updates(void) {
    int total = 0;
    for (int j = 0; j < project_count; j++) {
        if (project_statuses[j] == INSTALL_STATUS_UPDATE_AVAILABLE) total++;
    }
    return total;
}

// Install every update of the collected projects; returns how many of the total failed
static int install_updates(const char* server, int total) {
    int failed = 0;
    int index  = 0;
    for (int j = 0; j < project_count; j++) {
        if (project_statuses[j] != INSTALL_STATUS_UPDATE_AVAILABLE) continue;
        index++;
        const char* slug = project_slug(j);
        if (slug == NULL) {
            failed++;
            continue;
        }
        char msg[64];
        snprintf(msg, sizeof(msg), "Updating %s (%d/%d)...", slug, index, total);
        busy_dialog(get_icon(ICON_STOREFRONT), "Updating", msg, true);
        if (app_mgmt_install(server, slug, project_locations[j], download_callback) != ESP_OK) {
            failed++;
        }
    }
    return failed;
}

static void update_all(const char* server) {
    message_dialog_return_type_t msg_ret =
        adv_dialog_yes_no(get_icon(ICON_HELP), "Update all", "Update all apps with available updates?");
    if (msg_ret != MSG_DIALOG_RETURN_OK) {
        return;
    }
    int total  = count_updates();
    int failed = install_updates(server, total);
    if (failed > 0) {
        char summary[64];
        snprintf(summary, sizeof(summary), "Updated %d/%d apps. %d failed.", total - failed, total, failed);
        message_dialog(get_icon(ICON_ERROR), "Update all", summary, "OK");
    }
}

// Connect to WiFi and download the projects of a category (NULL: all) into projects; tells the user what went wrong
static bool load_project_list(const char* server, char* category, const char* title, const char* loading_text) {
    busy_dialog(get_icon(ICON_STOREFRONT), title, "Connecting to WiFi...", true);

    if (!wifi_stack_get_initialized()) {
        ESP_LOGE(TAG, "WiFi stack not initialized");
        message_dialog(get_icon(ICON_STOREFRONT), HEADER_TITLE("Something went wrong", "Error"),
                       "WiFi stack not initialized", "Quit");
        return false;
    }

    if (!wifi_connection_is_connected()) {
        if (wifi_connect_try_all() != ESP_OK) {
            ESP_LOGE(TAG, "Not connected to WiFi");
            message_dialog(get_icon(ICON_STOREFRONT), HEADER_TITLE("Something went wrong", "Error"),
                           "Failed to connect to WiFi network", "Quit");
            return false;
        }
    }

    busy_dialog(get_icon(ICON_STOREFRONT), title, loading_text, true);

    http_result_t result  = HTTP_RESULT_OTHER;
    bool          success = load_projects(server, &projects, category, &result);
    if (!success) {
        ESP_LOGE(TAG, "Failed to load projects (result=%d)", result);
        char msg[192];
        repository_describe_load_failure(msg, sizeof(msg), "projects", result);
        message_dialog(get_icon(ICON_STOREFRONT), HEADER_TITLE("Something went wrong", "Error"), msg, "Quit");
        return false;
    }
    return true;
}

void menu_repository_update_apps(void) {
    free_repository_menu_state();

    char server[128] = {0};
    nvs_settings_get_repo_server(server, sizeof(server), DEFAULT_REPO_SERVER);
    if (!load_project_list(server, NULL, "Update apps", "Checking for updates...")) {
        free_repository_menu_state();
        return;
    }

    free(collect_projects(projects.json, false, NULL));
    int total = count_updates();
    if (total == 0) {
        message_dialog(get_icon(ICON_STOREFRONT), "Update apps", "All apps are up to date.", "OK");
        free_repository_menu_state();
        return;
    }

    int  failed = install_updates(server, total);
    char summary[64];
    if (failed > 0) {
        snprintf(summary, sizeof(summary), "Updated %d/%d apps. %d failed.", total - failed, total, failed);
        message_dialog(get_icon(ICON_ERROR), "Update apps", summary, "OK");
    } else {
        snprintf(summary, sizeof(summary), "Updated %d %s.", total, total == 1 ? "app" : "apps");
        message_dialog(get_icon(ICON_STOREFRONT), "Update apps", summary, "OK");
    }
    free_repository_menu_state();
}

void menu_repository_client(char* category, char const* query) {
    // Guard against any state left behind by a previous (early-returning) entry.
    free_repository_menu_state();
    snprintf(search_query, sizeof(search_query), "%s", query != NULL ? query : "");

    char server[128] = {0};
    nvs_settings_get_repo_server(server, sizeof(server), DEFAULT_REPO_SERVER);
    if (!load_project_list(server, category, "Repository", "Downloading list of projects...")) {
        return;
    }

    load_all_icons(projects.json);

    busy_dialog(get_icon(ICON_STOREFRONT), "Repository", "Rendering list of projects...", true);

    size_t position = 0;
    while (true) {
        // Read the install status again on every pass: an action may have changed it
        status_cache_clear();
        pgui_elem_t* list = create_project_list(projects.json);
        if (list == NULL) {
            break;
        }
        if (project_count > 0) {
            gui_container_select(list, position < (size_t)project_count ? position : (size_t)project_count - 1);
        }

#if defined(GAMEPAD_UI) || !defined(CONFIG_ENABLE_LAUNCHERPLUGINS)
        char* header_title = "Repository";
#else
        char* header_title = (current_view_mode == VIEW_MODE_PLUGINS) ? "Repository: Plugins" : "Repository: Apps";
#endif
        list_screen_t state  = {.panel_drawn = -1};
        gui_screen_t  screen = {
             .root           = list,
             .reserve_top    = search_bar_height(),
             .on_draw        = on_draw,
             .header         = ((gui_element_icontext_t[]){{get_icon(ICON_STOREFRONT), header_title}}),
             .header_count   = 1,
             .home_is_back   = true,
             .on_input       = on_input,
             .on_before_draw = on_before_draw,
             .user_ctx       = &state,
        };
        panel_reserve(&screen, display_get_buffer());
        int screen_result = gui_screen_run(&screen);
        list              = screen.root;  // A search puts a new list in place
        position          = pgui_get_selection(list);
        pgui_delete_recursive(list);

        switch (screen_result) {
            case LIST_RESULT_OPEN:
                open_project(server, position);
                break;
            case LIST_RESULT_DELETE:
                delete_project(position);
                break;
            case LIST_RESULT_UPDATE_ALL:
                free(collect_projects(projects.json, false, NULL));  // Every update, not only those of the search
                update_all(server);
                break;
#ifdef CONFIG_ENABLE_LAUNCHERPLUGINS
            case LIST_RESULT_TOGGLE_VIEW:
                current_view_mode = (current_view_mode == VIEW_MODE_APPS) ? VIEW_MODE_PLUGINS : VIEW_MODE_APPS;
                position          = 0;
                break;
#endif
            default:
                free_repository_menu_state();
                search_query[0] = '\0';
                return;
        }
    }
    free_repository_menu_state();
    search_query[0] = '\0';
}
