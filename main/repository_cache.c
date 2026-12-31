#include "repository_cache.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "bsp/storage.h"
#include "cJSON.h"
#include "esp_log.h"
#include "fastopen.h"
#include "filesystem_utils.h"

// /sd/repository/cache.json:      {"format": 1, "source": "<server><base uri>", "version": <metadata version>,
//                                  "icons": {slug: {"key", "offset", "size", "hash"}}}
// /sd/repository/metadata/*.json: responses, named by a hash of the repository version and the request URL
// /sd/repository/icons.bin:       the icons' PNG files one after another, at the offsets in the index
#define CACHE_ROOT     "/sd/repository"
#define CACHE_INDEX    CACHE_ROOT "/cache.json"
#define CACHE_METADATA CACHE_ROOT "/metadata"
#define CACHE_ICONS    CACHE_ROOT "/icons.bin"
#define CACHE_FORMAT   1

// icons.bin is rewritten without the icons that were replaced once they take up more than half of it, and this much
#define ICONS_GARBAGE_LIMIT (64 * 1024)

static const char* TAG = "Repository cache";

static cJSON* cache_index    = NULL;
static bool   index_dirty    = false;
static FILE*  icons_file     = NULL;
static bool   icons_writable = false;

static uint64_t fnv1a64(uint64_t hash, const char* text) {
    for (const char* c = text; *c != '\0'; c++) {
        hash ^= (uint8_t)*c;
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

static uint32_t fnv1a32(const uint8_t* data, size_t size) {
    uint32_t hash = 0x811c9dc5;
    for (size_t i = 0; i < size; i++) {
        hash ^= data[i];
        hash *= 0x01000193;
    }
    return hash;
}

static bool make_directory(const char* path) {
    return fs_utils_is_directory(path) || mkdir(path, 0777) == 0;
}

static bool read_file(const char* path, uint8_t** out_data, size_t* out_size) {
    FILE* fd = fastopen(path, "rb");
    if (fd == NULL) return false;
    size_t   size = fs_utils_get_file_size(fd);
    uint8_t* data = fs_utils_load_file_to_ram(fd, true);
    fastclose(fd);
    if (data == NULL) return false;
    *out_data = data;
    *out_size = size;
    return true;
}

static bool write_file(const char* path, const void* data, size_t size) {
    FILE* fd = fastopen(path, "wb");
    if (fd == NULL) return false;
    bool success = (size == 0 || fwrite(data, size, 1, fd) == 1) && fflush(fd) == 0;
    fastclose(fd);
    if (!success) {
        unlink(path);
    }
    return success;
}

static void metadata_path(int64_t version, const char* url, char* out, size_t out_len) {
    char version_text[24];
    snprintf(version_text, sizeof(version_text), "%" PRId64 "\n", version);
    uint64_t hash = fnv1a64(fnv1a64(0xcbf29ce484222325ULL, version_text), url);
    snprintf(out, out_len, CACHE_METADATA "/%016" PRIx64 ".json", hash);
}

static void close_icons_file(void) {
    if (icons_file != NULL) {
        fastclose(icons_file);
        icons_file = NULL;
    }
}

static bool open_icons_file(bool writable) {
    if (icons_file != NULL && (icons_writable || !writable)) return true;
    close_icons_file();
    icons_file = fastopen(CACHE_ICONS, writable ? "r+b" : "rb");
    if (icons_file == NULL && writable && make_directory(CACHE_ROOT)) {
        icons_file = fastopen(CACHE_ICONS, "w+b");
    }
    icons_writable = writable;
    return icons_file != NULL;
}

// The PNG file of an index entry, checked against its hash
static bool read_icon(cJSON* entry, uint8_t** out_data, size_t* out_size) {
    cJSON* offset = cJSON_GetObjectItemCaseSensitive(entry, "offset");
    cJSON* size   = cJSON_GetObjectItemCaseSensitive(entry, "size");
    cJSON* hash   = cJSON_GetObjectItemCaseSensitive(entry, "hash");
    if (!cJSON_IsNumber(offset) || !cJSON_IsNumber(size) || !cJSON_IsNumber(hash) || size->valuedouble < 1 ||
        !open_icons_file(false)) {
        return false;
    }
    size_t   length = (size_t)size->valuedouble;
    uint8_t* data   = malloc(length);
    if (data == NULL) return false;
    if (fseek(icons_file, (long)offset->valuedouble, SEEK_SET) != 0 || fread(data, length, 1, icons_file) != 1 ||
        fnv1a32(data, length) != (uint32_t)hash->valuedouble) {
        free(data);
        return false;
    }
    *out_data = data;
    *out_size = length;
    return true;
}

// Rewrites icons.bin without the icons that were replaced, if they take up too much of it
static void compact_icons(void) {
    cJSON* icons = cJSON_GetObjectItemCaseSensitive(cache_index, "icons");
    if (!open_icons_file(false) || fseek(icons_file, 0, SEEK_END) != 0) return;
    long   file_size = ftell(icons_file);
    double used      = 0;
    cJSON* entry     = NULL;
    cJSON_ArrayForEach(entry, icons) {
        cJSON* size = cJSON_GetObjectItemCaseSensitive(entry, "size");
        if (cJSON_IsNumber(size)) used += size->valuedouble;
    }
    if (file_size - used <= used || file_size - used <= ICONS_GARBAGE_LIMIT) return;

    ESP_LOGI(TAG, "Compacting the icon cache (%ld bytes, %.0f in use)", file_size, used);
    cJSON* compacted = cJSON_CreateObject();
    FILE*  fd        = fastopen(CACHE_ICONS ".tmp", "wb");
    bool   success   = compacted != NULL && fd != NULL;
    long   offset    = 0;
    cJSON_ArrayForEach(entry, icons) {
        if (!success) break;
        uint8_t* data = NULL;
        size_t   size = 0;
        if (!read_icon(entry, &data, &size)) continue;
        success     = fwrite(data, size, 1, fd) == 1;
        cJSON* copy = cJSON_Duplicate(entry, true);
        if (copy != NULL) {
            cJSON_ReplaceItemInObjectCaseSensitive(copy, "offset", cJSON_CreateNumber(offset));
            cJSON_AddItemToObject(compacted, entry->string, copy);
        }
        offset += size;
        free(data);
    }
    if (fd != NULL) {
        success = success && fflush(fd) == 0;
        fastclose(fd);
    }
    close_icons_file();
    if (success) {
        unlink(CACHE_ICONS);
        success = rename(CACHE_ICONS ".tmp", CACHE_ICONS) == 0;
    }
    if (success) {
        cJSON_ReplaceItemInObjectCaseSensitive(cache_index, "icons", compacted);
        index_dirty = true;
    } else {
        ESP_LOGW(TAG, "Failed to compact the icon cache");
        unlink(CACHE_ICONS ".tmp");
        cJSON_Delete(compacted);
    }
}

void repository_cache_commit(void) {
    if (cache_index == NULL) return;
    if (index_dirty) {
        compact_icons();
    }
    close_icons_file();
    if (!index_dirty) return;
    char* text = cJSON_PrintUnformatted(cache_index);
    if (text == NULL) return;
    if (make_directory(CACHE_ROOT) && write_file(CACHE_INDEX ".tmp", text, strlen(text))) {
        unlink(CACHE_INDEX);
        if (rename(CACHE_INDEX ".tmp", CACHE_INDEX) == 0) {
            index_dirty = false;
        } else {
            ESP_LOGW(TAG, "Failed to write the cache index");
        }
    }
    cJSON_free(text);
}

bool repository_cache_begin(const char* source) {
    repository_cache_commit();
    cJSON_Delete(cache_index);
    cache_index = NULL;
    index_dirty = false;

    if (bsp_storage_get_status(BSP_STORAGE_TYPE_SDCARD) != BSP_STORAGE_STATUS_MOUNTED) {
        return false;
    }

    uint8_t* data = NULL;
    size_t   size = 0;
    if (read_file(CACHE_INDEX, &data, &size)) {
        cache_index = cJSON_ParseWithLength((char*)data, size);
        free(data);
    }

    cJSON* format        = cJSON_GetObjectItemCaseSensitive(cache_index, "format");
    cJSON* stored_source = cJSON_GetObjectItemCaseSensitive(cache_index, "source");
    if (!cJSON_IsNumber(format) || format->valueint != CACHE_FORMAT || !cJSON_IsString(stored_source) ||
        strcmp(stored_source->valuestring, source) != 0 ||
        !cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(cache_index, "icons"))) {
        if (fs_utils_exists(CACHE_ROOT)) {
            ESP_LOGI(TAG, "Clearing the cache of another repository");
            fs_utils_remove(CACHE_ROOT);
        }
        cJSON_Delete(cache_index);
        cache_index = cJSON_CreateObject();
        if (cache_index == NULL || cJSON_AddNumberToObject(cache_index, "format", CACHE_FORMAT) == NULL ||
            cJSON_AddStringToObject(cache_index, "source", source) == NULL ||
            cJSON_AddObjectToObject(cache_index, "icons") == NULL) {
            cJSON_Delete(cache_index);
            cache_index = NULL;
            return false;
        }
        index_dirty = true;
    }
    return true;
}

bool repository_cache_load_json(int64_t version, const char* url, char** out_data, size_t* out_size) {
    if (cache_index == NULL) return false;
    char path[64];
    metadata_path(version, url, path, sizeof(path));
    return read_file(path, (uint8_t**)out_data, out_size);
}

void repository_cache_store_json(int64_t version, const char* url, const char* data, size_t size) {
    if (cache_index == NULL || data == NULL) return;

    cJSON* stored_version = cJSON_GetObjectItemCaseSensitive(cache_index, "version");
    if (!cJSON_IsNumber(stored_version) || (int64_t)stored_version->valuedouble != version) {
        ESP_LOGI(TAG, "Repository version changed to %" PRId64 ", clearing cached metadata", version);
        fs_utils_remove(CACHE_METADATA);
        cJSON_DeleteItemFromObjectCaseSensitive(cache_index, "version");
        cJSON_AddNumberToObject(cache_index, "version", (double)version);
        index_dirty = true;
        repository_cache_commit();
    }

    char path[64];
    metadata_path(version, url, path, sizeof(path));
    if (!make_directory(CACHE_ROOT) || !make_directory(CACHE_METADATA) || !write_file(path, data, size)) {
        ESP_LOGW(TAG, "Failed to cache %s", url);
    }
}

bool repository_cache_load_icon(const char* slug, const char* key, uint8_t** out_data, size_t* out_size) {
    if (cache_index == NULL) return false;
    cJSON* entry      = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cache_index, "icons"), slug);
    cJSON* stored_key = cJSON_GetObjectItemCaseSensitive(entry, "key");
    if (!cJSON_IsString(stored_key) || strcmp(stored_key->valuestring, key) != 0) return false;
    return read_icon(entry, out_data, out_size);
}

void repository_cache_store_icon(const char* slug, const char* key, const uint8_t* data, size_t size) {
    if (cache_index == NULL || data == NULL || size == 0) return;
    cJSON* icons = cJSON_GetObjectItemCaseSensitive(cache_index, "icons");
    cJSON_DeleteItemFromObjectCaseSensitive(icons, slug);
    index_dirty = true;

    long offset = -1;
    if (open_icons_file(true) && fseek(icons_file, 0, SEEK_END) == 0) {
        offset = ftell(icons_file);
    }
    if (offset < 0 || fwrite(data, size, 1, icons_file) != 1 || fflush(icons_file) != 0) {
        ESP_LOGW(TAG, "Failed to cache the icon of %s", slug);
        close_icons_file();
        return;
    }

    cJSON* entry = cJSON_CreateObject();
    if (entry == NULL) return;
    cJSON_AddStringToObject(entry, "key", key);
    cJSON_AddNumberToObject(entry, "offset", offset);
    cJSON_AddNumberToObject(entry, "size", size);
    cJSON_AddNumberToObject(entry, "hash", fnv1a32(data, size));
    cJSON_AddItemToObject(icons, slug, entry);
}
