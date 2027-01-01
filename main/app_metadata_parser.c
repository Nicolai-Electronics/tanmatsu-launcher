#include "app_metadata_parser.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "app_favorite.h"
#include "bsp/device.h"
#include "cJSON.h"
#include "common/display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "fastopen.h"
#include "filesystem_utils.h"
#include "icons.h"
#include "pax_gfx.h"
#include "pax_types.h"
#include "sys/unistd.h"

// The list of apps can hold hundreds of apps: their data goes into PSRAM (malloc() puts small blocks into internal RAM,
// which the WiFi and other drivers need), or internal RAM if there is no PSRAM
static void* meta_malloc(size_t size) {
    void* memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    return memory != NULL ? memory : malloc(size);
}

static void* meta_calloc(size_t count, size_t size) {
    void* memory = heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM);
    return memory != NULL ? memory : calloc(count, size);
}

static char* meta_strdup(char const* text) {
    size_t length = strlen(text) + 1;
    char*  copy   = meta_malloc(length);
    if (copy != NULL) {
        memcpy(copy, text, length);
    }
    return copy;
}

static const char* TAG = "App metadata";

appfs_handle_t find_appfs_handle_for_slug(const char* search_slug) {
    appfs_handle_t appfs_fd = appfsNextEntry(APPFS_INVALID_FD);
    while (appfs_fd != APPFS_INVALID_FD) {
        const char* slug = NULL;
        appfsEntryInfoExt(appfs_fd, &slug, NULL, NULL, NULL);
        if (slug != NULL && (strlen(search_slug) == strlen(slug)) && (strcmp(search_slug, slug) == 0)) {
            return appfs_fd;
        }
        appfs_fd = appfsNextEntry(appfs_fd);
    }

    return APPFS_INVALID_FD;
}

bool get_executable_revision(const char* path, const char* slug, uint32_t* out_revision, char** out_executable) {
    bool result = false;

    char path_buffer[256] = {0};
    snprintf(path_buffer, sizeof(path_buffer), "%s/%s/metadata.json", path, slug);
    FILE* fd = fastopen(path_buffer, "r");
    if (fd == NULL) {
        return false;
    }

    char* json_data = (char*)fs_utils_load_file_to_ram(fd, true);
    fastclose(fd);

    if (json_data == NULL) {
        ESP_LOGE(TAG, "Failed to read from metadata file %s", path_buffer);
        return false;
    }

    cJSON* root = cJSON_Parse(json_data);
    if (root == NULL) {
        free(json_data);
        ESP_LOGE(TAG, "Failed to parse metadata file %s", path_buffer);
        return false;
    }

    char device_name[32] = {0};
    bsp_device_get_name(device_name, sizeof(device_name));
    size_t device_name_len = strlen(device_name);

    cJSON* matched_executable = NULL;
    cJSON* executable_obj     = cJSON_GetObjectItem(root, "application");
    if (executable_obj) {
        cJSON* executable_entry_obj = NULL;
        cJSON_ArrayForEach(executable_entry_obj, executable_obj) {
            cJSON* targets_obj = cJSON_GetObjectItem(executable_entry_obj, "targets");
            if (targets_obj) {
                cJSON* target_obj = NULL;
                cJSON_ArrayForEach(target_obj, targets_obj) {
                    if (target_obj && (target_obj->valuestring != NULL) &&
                        strlen(target_obj->valuestring) == device_name_len &&
                        strncasecmp(target_obj->valuestring, device_name, device_name_len) == 0) {
                        matched_executable = executable_entry_obj;
                        break;
                    }
                }
            }
            if (matched_executable != NULL) {
                break;
            }
        }
    }

    if (matched_executable != NULL) {
        cJSON* type_obj = cJSON_GetObjectItem(matched_executable, "type");
        if (type_obj && (type_obj->valuestring != NULL)) {
            if (strcmp(type_obj->valuestring, "appfs") == 0) {
                cJSON* revision_obj = cJSON_GetObjectItem(matched_executable, "revision");
                if (revision_obj) {
                    *out_revision = revision_obj->valueint;
                    if (out_executable != NULL) {
                        cJSON* exec_name_obj = cJSON_GetObjectItem(matched_executable, "executable");
                        if (exec_name_obj != NULL && cJSON_IsString(exec_name_obj)) {
                            size_t length = snprintf(NULL, 0, "%s/%s/%s", path, slug, exec_name_obj->valuestring);
                            if (length > 0) {
                                *out_executable = meta_malloc(length + 1);
                                if (*out_executable) {
                                    snprintf(*out_executable, length + 1, "%s/%s/%s", path, slug,
                                             exec_name_obj->valuestring);
                                    result = true;
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    cJSON_Delete(root);
    free(json_data);

    return result;
}

static void parse_app_metadata(app_t* app, const char* path, const char* slug) {
    char path_buffer[256] = {0};
    snprintf(path_buffer, sizeof(path_buffer), "%s/%s/metadata.json", path, slug);

    FILE* fd = fastopen(path_buffer, "r");
    if (fd == NULL) {
        ESP_LOGE(TAG, "Failed to open metadata file %s", path_buffer);
        return;
    }

    char* json_data = (char*)fs_utils_load_file_to_ram(fd, true);
    fastclose(fd);

    if (json_data == NULL) {
        ESP_LOGE(TAG, "Failed to read from metadata file %s", path_buffer);
        return;
    }

    cJSON* root = cJSON_Parse(json_data);
    if (root == NULL) {
        free(json_data);
        ESP_LOGE(TAG, "Failed to parse metadata file %s", path_buffer);
        return;
    }

    cJSON* name_obj = cJSON_GetObjectItem(root, "name");
    if (name_obj && (name_obj->valuestring != NULL)) {
        app->name = meta_strdup(name_obj->valuestring);
    }

    cJSON* description_obj = cJSON_GetObjectItem(root, "description");
    if (description_obj && (description_obj->valuestring != NULL)) {
        app->description = meta_strdup(description_obj->valuestring);
    }

    cJSON* categories_obj = cJSON_GetObjectItem(root, "categories");
    if (categories_obj) {
        cJSON* entry_obj = NULL;
        int    index     = 0;
        cJSON_ArrayForEach(entry_obj, categories_obj) {
            if (index >= APP_MAX_NUM_CATEGORIES) {
                ESP_LOGW(TAG, "Maximum number of categories reached for app %s", slug);
                break;
            }
            if (!cJSON_IsString(entry_obj)) {
                ESP_LOGW(TAG, "Category %d is not a string for app %s", index, slug);
                continue;
            }
            app->categories[index] = meta_strdup(entry_obj->valuestring);
        }
    }

    cJSON* version_obj = cJSON_GetObjectItem(root, "version");
    if (version_obj && cJSON_IsString(version_obj)) {
        app->version = meta_strdup(version_obj->valuestring);
    } else if (version_obj && cJSON_IsNumber(version_obj)) {
        size_t length = snprintf(NULL, 0, "%d", version_obj->valueint);
        app->version  = meta_malloc(length + 1);
        if (app->version != NULL) {
            snprintf(app->version, length + 1, "%d", version_obj->valueint);
        }
    }

    cJSON* icon_obj = cJSON_GetObjectItem(root, "icon");
    if (icon_obj && cJSON_IsObject(icon_obj)) {
        cJSON* icon32_obj = cJSON_GetObjectItem(icon_obj, "32x32");
        if (icon32_obj && cJSON_IsString(icon32_obj)) {
            snprintf(path_buffer, sizeof(path_buffer), "%s/%s/%s", path, slug, icon32_obj->valuestring);
            FILE* icon_fd = fastopen(path_buffer, "rb");
            app->icon     = meta_calloc(1, sizeof(pax_buf_t));
            if (app->icon != NULL && icon_fd != NULL) {
                if (!display_image_decode_png_fd(app->icon, icon_fd)) {
                    free(app->icon);
                    app->icon = NULL;
                    ESP_LOGE(TAG, "Failed to decode icon for app %s", slug);
                } else {
                    display_image_move_to_spiram(app->icon);  // 4 KB each would go into internal RAM
                }
            } else {
                ESP_LOGE(TAG, "Failed to open icon file for app %s", slug);
            }
            fastclose(icon_fd);
        } else {
            ESP_LOGE(TAG, "No 32x32 icon object for app %s", slug);
        }
    } else {
        ESP_LOGE(TAG, "No icon object for app %s", slug);
    }

    cJSON* author_obj = cJSON_GetObjectItem(root, "author");
    if (author_obj && (author_obj->valuestring != NULL)) {
        app->author = meta_strdup(author_obj->valuestring);
    }

    cJSON* license_type_obj = cJSON_GetObjectItem(root, "license_type");
    if (license_type_obj && (license_type_obj->valuestring != NULL)) {
        app->license_type = meta_strdup(license_type_obj->valuestring);
    }

    cJSON* license_file_obj = cJSON_GetObjectItem(root, "license_file");
    if (license_file_obj && (license_file_obj->valuestring != NULL)) {
        app->license_file = meta_strdup(license_file_obj->valuestring);
    }

    cJSON* repository_obj = cJSON_GetObjectItem(root, "repository");
    if (repository_obj && (repository_obj->valuestring != NULL)) {
        app->repository = meta_strdup(repository_obj->valuestring);
    }

    char device_name[32] = {0};
    bsp_device_get_name(device_name, sizeof(device_name));
    size_t device_name_len = strlen(device_name);

    cJSON* matched_executable = NULL;
    cJSON* executable_obj     = cJSON_GetObjectItem(root, "application");
    if (executable_obj) {
        cJSON* executable_entry_obj = NULL;
        cJSON_ArrayForEach(executable_entry_obj, executable_obj) {
            cJSON* targets_obj = cJSON_GetObjectItem(executable_entry_obj, "targets");
            if (targets_obj) {
                cJSON* target_obj = NULL;
                cJSON_ArrayForEach(target_obj, targets_obj) {
                    if (target_obj && (target_obj->valuestring != NULL) &&
                        strlen(target_obj->valuestring) == device_name_len &&
                        strncasecmp(target_obj->valuestring, device_name, device_name_len) == 0) {
                        matched_executable = executable_entry_obj;
                        break;
                    }
                }
            }
            if (matched_executable != NULL) {
                break;
            }
        }
    }

    if (matched_executable == NULL) {
        ESP_LOGW(TAG, "No matching executable found for device %s in app %s", device_name, slug);
        app->executable_appfs_fd = find_appfs_handle_for_slug(app->slug);  // Try to find appfs entry anyway
    } else {
        // Parse application
        cJSON* type_obj = cJSON_GetObjectItem(matched_executable, "type");
        if (type_obj && (type_obj->valuestring != NULL)) {
            if (strcmp(type_obj->valuestring, "appfs") == 0) {
                app->executable_type     = EXECUTABLE_TYPE_APPFS;
                app->executable_appfs_fd = find_appfs_handle_for_slug(app->slug);
            } else if (strcmp(type_obj->valuestring, "elf") == 0) {
                app->executable_type = EXECUTABLE_TYPE_ELF;
            } else if (strcmp(type_obj->valuestring, "script") == 0) {
                app->executable_type = EXECUTABLE_TYPE_SCRIPT;
            } else {
                app->executable_type = EXECUTABLE_TYPE_UNKNOWN;
            }

            cJSON* revision_obj = cJSON_GetObjectItem(matched_executable, "revision");
            if (revision_obj) {
                app->executable_revision = revision_obj->valueint;
            } else {
                app->executable_revision = 0;
            }

            cJSON* filename_obj = cJSON_GetObjectItem(matched_executable, "executable");
            if (filename_obj && (filename_obj->valuestring != NULL)) {
                app->executable_filename = meta_strdup(filename_obj->valuestring);

                if (app->executable_type == EXECUTABLE_TYPE_APPFS) {
                    // Check for executable binary in install directory
                    size_t length = snprintf(NULL, 0, "%s/%s/%s", path, slug, app->executable_filename);
                    if (length > 0) {
                        char* fs_path = meta_malloc(length + 1);
                        if (fs_path) {
                            snprintf(fs_path, length + 1, "%s/%s/%s", path, slug, app->executable_filename);
                            struct stat fs_stat;
                            if (stat(fs_path, &fs_stat) == 0) {
                                free(app->executable_on_fs_filename);
                                app->executable_on_fs_filename  = fs_path;
                                app->executable_on_fs_revision  = app->executable_revision;
                                app->executable_on_fs_filesize  = (int)fs_stat.st_size;
                                app->executable_on_fs_available = true;
                            } else {
                                free(fs_path);
                            }
                        }
                    }
                }
            }

            cJSON* interpreter_obj = cJSON_GetObjectItem(matched_executable, "interpreter");
            if (interpreter_obj && (interpreter_obj->valuestring != NULL)) {
                app->executable_interpreter_slug = meta_strdup(interpreter_obj->valuestring);
            }
        } else {
            ESP_LOGW(TAG, "No type found for executable in app %s", slug);
        }
    }

    cJSON_Delete(root);
    free(json_data);
}

app_t* create_app(const char* path, const char* slug) {
    app_t* app = meta_calloc(1, sizeof(app_t));
    if (app == NULL) {
        ESP_LOGE(TAG, "Failed to allocate app_t for app %s", slug);
        return NULL;
    }
    app->path = meta_strdup(path);
    app->slug = meta_strdup(slug);

    parse_app_metadata(app, path, slug);

    if (app->icon == NULL) {
        ESP_LOGE(TAG, "No icon found for app %s, using default icon", slug);
        app->icon = meta_calloc(1, sizeof(pax_buf_t));
        if (app->icon != NULL) {
            display_image_init(app->icon, 32, 32);
            display_image_move_to_spiram(app->icon);
            pax_draw_image(app->icon, get_icon(ICON_HELP), 0, 0);
        }
    }

    return app;
}

void free_app(app_t* app) {
    if (app == NULL) return;
    if (app->path != NULL) free(app->path);
    if (app->slug != NULL) free(app->slug);
    if (app->name != NULL) free(app->name);
    if (app->description != NULL) free(app->description);
    if (app->version != NULL) free(app->version);
    for (int i = 0; i < APP_MAX_NUM_CATEGORIES; i++) {
        if (app->categories[i] != NULL) {
            free(app->categories[i]);
        }
    }
    if (app->author != NULL) free(app->author);
    if (app->license_type != NULL) free(app->license_type);
    if (app->license_file != NULL) free(app->license_file);
    if (app->repository != NULL) free(app->repository);
    if (app->executable_filename != NULL) free(app->executable_filename);
    if (app->executable_interpreter_slug != NULL) free(app->executable_interpreter_slug);
    if (app->icon != NULL) {
        pax_buf_destroy(app->icon);
        free(app->icon);
    }
    if (app->executable_on_fs_filename != NULL) free(app->executable_on_fs_filename);
    free(app);
}

size_t create_list_of_apps_from_directory(app_t** out_list, size_t list_size, const char* path, app_t** full_list,
                                          size_t full_list_size) {
    DIR* dir = opendir(path);
    if (dir == NULL) {
        return 0;
    }
    struct dirent* entry;
    size_t         count = 0;
    while ((entry = readdir(dir)) != NULL) {
        if (count >= list_size) {
            break;
        }
        if (entry->d_type == DT_DIR) {
            bool already_in_list = false;
            for (size_t i = 0; i < full_list_size; i++) {
                if (full_list[i] != NULL && full_list[i]->slug != NULL &&
                    strcmp(full_list[i]->slug, entry->d_name) == 0) {
                    already_in_list = true;

                    // Update filesystem executable info (SD overrides internal due to scan order)
                    {
                        uint32_t rev       = 0;
                        char*    exec_path = NULL;
                        if (get_executable_revision(path, entry->d_name, &rev, &exec_path)) {
                            struct stat fs_stat;
                            if (exec_path != NULL && stat(exec_path, &fs_stat) == 0) {
                                free(full_list[i]->executable_on_fs_filename);
                                full_list[i]->executable_on_fs_filename  = exec_path;
                                full_list[i]->executable_on_fs_revision  = rev;
                                full_list[i]->executable_on_fs_filesize  = (int)fs_stat.st_size;
                                full_list[i]->executable_on_fs_available = true;
                            } else {
                                free(exec_path);
                            }
                        }
                    }
                    break;
                }
            }
            if (!already_in_list) {
                app_t* app = create_app(path, entry->d_name);
                if (app != NULL && app->name == NULL) {
                    free_app(app);  // No metadata: must not hide the same app in the next location
                    continue;
                }
                if (app != NULL && count < list_size) {
                    out_list[count++] = app;
                }
            }
        }
    }
    closedir(dir);
    return count;
}

size_t create_list_of_apps_from_other_appfs_entries(app_t** out_list, size_t list_size, app_t** full_list,
                                                    size_t full_list_size) {
    size_t         count    = 0;
    appfs_handle_t appfs_fd = appfsNextEntry(APPFS_INVALID_FD);
    while (appfs_fd != APPFS_INVALID_FD) {
        if (count >= list_size) {
            break;
        }
        const char* slug    = NULL;
        const char* name    = NULL;
        uint16_t    version = 0xFFFF;
        appfsEntryInfoExt(appfs_fd, &slug, &name, &version, NULL);

        if (slug == NULL || name == NULL) {
            ESP_LOGW(TAG, "Skipping AppFS entry with missing slug/name");
        } else {
            bool already_in_list = false;
            for (size_t i = 0; i < full_list_size; i++) {
                if (full_list[i] != NULL && full_list[i]->slug != NULL && strcmp(full_list[i]->slug, slug) == 0) {
                    already_in_list = true;
                    break;
                }
            }

            if (!already_in_list) {
                app_t* app = meta_calloc(1, sizeof(app_t));
                if (app != NULL) {
                    app->slug                = meta_strdup(slug);
                    app->name                = (strcmp(name, "main.bin") == 0) ? meta_strdup(slug) : meta_strdup(name);
                    app->path                = meta_strdup("");
                    app->version             = meta_strdup("Unknown");
                    app->icon                = meta_calloc(1, sizeof(pax_buf_t));
                    app->executable_type     = EXECUTABLE_TYPE_APPFS;
                    app->executable_revision = version;
                    if (app->icon != NULL) {
                        display_image_init(app->icon, 32, 32);
                        display_image_move_to_spiram(app->icon);
                        pax_draw_image(app->icon, get_icon(ICON_APP), 0, 0);
                    }
                    app->executable_appfs_fd = appfs_fd;
                    out_list[count++]        = app;
                } else {
                    ESP_LOGE(TAG, "Failed to allocate app_t for app %s", slug);
                }
            }
        }

        appfs_fd = appfsNextEntry(appfs_fd);
    }
    return count;
}

// ---- The list of apps, kept between calls: reading the metadata and icons of a few hundred apps takes seconds, while
// the Apps menu and the home screen (favorites) ask for the list every time they open.

static volatile uint32_t list_generation = 1;  // Raised by app_list_invalidate()
static app_t**           list_cache      = NULL;
static size_t            list_cache_count;
static uint32_t          list_cache_generation;
static uint32_t          list_cache_signature;

void app_list_invalidate(void) {
    list_generation++;
}

static uint32_t hash_text(uint32_t hash, char const* text) {
    for (; text != NULL && *text != '\0'; text++) {
        hash = (hash ^ (unsigned char)*text) * 16777619u;  // FNV-1a
    }
    return (hash ^ 0xFF) * 16777619u;  // Separator
}

// Which apps there are: the folder names in the app directories and the AppFS entries (name, version, size). Cheap
// compared to reading the apps, and it notices an SD card with other apps.
static uint32_t list_signature(void) {
    uint32_t    hash    = 2166136261u;
    char const* paths[] = {"/int/apps", "/sd/apps"};
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        hash     = hash_text(hash, paths[i]);
        DIR* dir = opendir(paths[i]);
        if (dir == NULL) {
            continue;
        }
        struct dirent* entry;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_type == DT_DIR) {
                hash = hash_text(hash, entry->d_name);
            }
        }
        closedir(dir);
    }
    for (appfs_handle_t fd = appfsNextEntry(APPFS_INVALID_FD); fd != APPFS_INVALID_FD; fd = appfsNextEntry(fd)) {
        char const* slug    = NULL;
        uint16_t    version = 0;
        int         size    = 0;
        appfsEntryInfoExt(fd, &slug, NULL, &version, &size);
        char numbers[32];
        snprintf(numbers, sizeof(numbers), "%u/%d/%d", version, size, (int)fd);
        hash = hash_text(hash_text(hash, slug), numbers);
    }
    return hash;
}

static char* copy_text(char const* text) {
    return text != NULL ? meta_strdup(text) : NULL;
}

static pax_buf_t* copy_icon(pax_buf_t* icon) {
    if (icon == NULL) {
        return NULL;
    }
    pax_buf_t* copy   = meta_calloc(1, sizeof(pax_buf_t));
    int        width  = pax_buf_get_width_raw(icon);
    int        height = pax_buf_get_height_raw(icon);
    if (copy == NULL || !display_image_init(copy, width, height)) {
        free(copy);
        return NULL;
    }
    display_image_move_to_spiram(copy);
    memcpy(pax_buf_get_pixels_rw(copy), pax_buf_get_pixels(icon),
           pax_buf_calc_size_dynamic(width, height, pax_buf_get_type(icon)));
    return copy;
}

// A copy with its own memory, for the caller to change and free
static app_t* copy_app(app_t const* app) {
    app_t* copy = meta_calloc(1, sizeof(app_t));
    if (copy == NULL) {
        return NULL;
    }
    *copy                             = *app;
    copy->path                        = copy_text(app->path);
    copy->slug                        = copy_text(app->slug);
    copy->name                        = copy_text(app->name);
    copy->description                 = copy_text(app->description);
    copy->version                     = copy_text(app->version);
    copy->author                      = copy_text(app->author);
    copy->license_type                = copy_text(app->license_type);
    copy->license_file                = copy_text(app->license_file);
    copy->repository                  = copy_text(app->repository);
    copy->executable_filename         = copy_text(app->executable_filename);
    copy->executable_interpreter_slug = copy_text(app->executable_interpreter_slug);
    copy->executable_on_fs_filename   = copy_text(app->executable_on_fs_filename);
    for (int i = 0; i < APP_MAX_NUM_CATEGORIES; i++) {
        copy->categories[i] = copy_text(app->categories[i]);
    }
    copy->icon      = copy_icon(app->icon);
    copy->favorite  = false;
    copy->autostart = false;
    return copy;
}

static void list_cache_free(void) {
    if (list_cache != NULL) {
        free_list_of_apps(list_cache, list_cache_count);
        free(list_cache);
    }
    list_cache       = NULL;
    list_cache_count = 0;
}

// Reads all apps from the file systems and AppFS
static size_t read_list_of_apps(app_t** out_list, size_t list_size) {
    size_t count = 0;

    count += create_list_of_apps_from_directory(&out_list[count], list_size - count, "/int/apps", out_list, list_size);
    count += create_list_of_apps_from_directory(&out_list[count], list_size - count, "/sd/apps", out_list, list_size);
    count += create_list_of_apps_from_other_appfs_entries(&out_list[count], list_size - count, out_list, list_size);
    return count;
}

size_t create_list_of_apps(app_t** out_list, size_t list_size) {
    uint32_t generation = list_generation;
    uint32_t signature  = list_signature();
    size_t   count      = 0;
    if (list_cache != NULL && list_cache_generation == generation && list_cache_signature == signature &&
        list_cache_count <= list_size) {
        for (size_t i = 0; i < list_cache_count; i++) {
            app_t* app = copy_app(list_cache[i]);
            if (app != NULL) {
                out_list[count++] = app;
            }
        }
    } else {
        count = read_list_of_apps(out_list, list_size);
        list_cache_free();
        list_cache = meta_calloc(count > 0 ? count : 1, sizeof(app_t*));
        if (list_cache != NULL) {
            for (size_t i = 0; i < count; i++) {
                list_cache[i] = copy_app(out_list[i]);
            }
            list_cache_count      = count;
            list_cache_generation = generation;
            list_cache_signature  = signature;
        }
    }

    for (size_t position = 0; position < count; position++) {
        if (app_favorite_get(out_list[position]->slug)) {
            out_list[position]->favorite = true;
        }
    }

    char autostart_slug[APP_MAX_SLUG_SIZE] = {0};
    if (app_autostart_get(autostart_slug) == ESP_OK && strlen(autostart_slug) > 0) {
        for (size_t position = 0; position < count; position++) {
            if (strncmp(out_list[position]->slug, autostart_slug, APP_MAX_SLUG_SIZE) == 0) {
                out_list[position]->autostart = true;
                break;
            }
        }
    }

    return count;
}

void free_list_of_apps(app_t** out_list, size_t list_size) {
    for (size_t i = 0; i < list_size; i++) {
        free_app(out_list[i]);
    }
}
