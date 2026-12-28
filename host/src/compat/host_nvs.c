// SPDX-License-Identifier: MIT
// NVS on the host: an in-memory key/value store, optionally saved to a text file on every commit.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host.h"
#include "nvs.h"
#include "nvs_flash.h"

#define MAX_NAMESPACES 64
#define MAX_NAME_LEN   16  // NVS limits names to 15 characters

typedef enum {
    TYPE_U8,
    TYPE_I8,
    TYPE_U16,
    TYPE_I16,
    TYPE_U32,
    TYPE_I32,
    TYPE_U64,
    TYPE_I64,
    TYPE_STR,
    TYPE_BLOB,
} entry_type_t;

static const char* const type_names[] = {"u8", "i8", "u16", "i16", "u32", "i32", "u64", "i64", "str", "blob"};

typedef struct entry {
    char          namespace_name[MAX_NAME_LEN];
    char          key[MAX_NAME_LEN];
    entry_type_t  type;
    size_t        length;
    uint8_t*      data;
    struct entry* next;
} entry_t;

static entry_t*    entries                                    = NULL;
static char        namespaces[MAX_NAMESPACES][MAX_NAME_LEN]   = {0};
static bool        namespace_writable[MAX_NAMESPACES]         = {0};
static const char* storage_path                               = NULL;

static entry_t* find_entry(const char* namespace_name, const char* key) {
    for (entry_t* entry = entries; entry != NULL; entry = entry->next) {
        if (strcmp(entry->namespace_name, namespace_name) == 0 && strcmp(entry->key, key) == 0) {
            return entry;
        }
    }
    return NULL;
}

static bool namespace_exists(const char* namespace_name) {
    for (entry_t* entry = entries; entry != NULL; entry = entry->next) {
        if (strcmp(entry->namespace_name, namespace_name) == 0) {
            return true;
        }
    }
    return false;
}

static esp_err_t store(const char* namespace_name, const char* key, entry_type_t type, const void* data, size_t length) {
    entry_t* entry = find_entry(namespace_name, key);
    if (entry == NULL) {
        entry = calloc(1, sizeof(entry_t));
        if (entry == NULL) {
            return ESP_ERR_NO_MEM;
        }
        snprintf(entry->namespace_name, sizeof(entry->namespace_name), "%s", namespace_name);
        snprintf(entry->key, sizeof(entry->key), "%s", key);
        entry->next = entries;
        entries     = entry;
    }
    uint8_t* copy = malloc(length ? length : 1);
    if (copy == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memcpy(copy, data, length);
    free(entry->data);
    entry->type   = type;
    entry->length = length;
    entry->data   = copy;
    return ESP_OK;
}

static void save(void) {
    if (storage_path == NULL) {
        return;
    }
    FILE* f = fopen(storage_path, "w");
    if (f == NULL) {
        return;
    }
    for (entry_t* entry = entries; entry != NULL; entry = entry->next) {
        fprintf(f, "%s\t%s\t%s\t", entry->namespace_name, entry->key, type_names[entry->type]);
        for (size_t i = 0; i < entry->length; i++) {
            fprintf(f, "%02x", entry->data[i]);
        }
        fputc('\n', f);
    }
    fclose(f);
}

static void load(void) {
    FILE* f = fopen(storage_path, "r");
    if (f == NULL) {
        return;
    }
    char line[8192];
    while (fgets(line, sizeof(line), f) != NULL) {
        char* namespace_name = strtok(line, "\t");
        char* key            = strtok(NULL, "\t");
        char* type_name      = strtok(NULL, "\t");
        char* hex            = strtok(NULL, "\n");
        if (namespace_name == NULL || key == NULL || type_name == NULL) {
            continue;
        }
        if (hex == NULL) {
            hex = "";
        }
        for (size_t type = 0; type < sizeof(type_names) / sizeof(type_names[0]); type++) {
            if (strcmp(type_name, type_names[type]) == 0) {
                size_t   length = strlen(hex) / 2;
                uint8_t* data   = malloc(length ? length : 1);
                for (size_t i = 0; i < length; i++) {
                    unsigned value;
                    sscanf(hex + 2 * i, "%2x", &value);
                    data[i] = value;
                }
                store(namespace_name, key, type, data, length);
                free(data);
            }
        }
    }
    fclose(f);
}

void host_nvs_init(const char* path) {
    storage_path = path;
    if (path != NULL) {
        load();
    }
}

esp_err_t nvs_flash_init(void) {
    return ESP_OK;
}

esp_err_t nvs_flash_erase(void) {
    while (entries != NULL) {
        entry_t* next = entries->next;
        free(entries->data);
        free(entries);
        entries = next;
    }
    save();
    return ESP_OK;
}

// Handles are 1 + an index into the namespace table.
static const char* handle_namespace(nvs_handle_t handle) {
    if (handle == 0 || handle > MAX_NAMESPACES || namespaces[handle - 1][0] == '\0') {
        return NULL;
    }
    return namespaces[handle - 1];
}

esp_err_t nvs_open(const char* namespace_name, nvs_open_mode_t open_mode, nvs_handle_t* out_handle) {
    if (namespace_name == NULL || out_handle == NULL || strlen(namespace_name) >= MAX_NAME_LEN) {
        return ESP_ERR_INVALID_ARG;
    }
    if (open_mode == NVS_READONLY && !namespace_exists(namespace_name)) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    for (size_t i = 0; i < MAX_NAMESPACES; i++) {
        if (namespaces[i][0] == '\0') {
            snprintf(namespaces[i], MAX_NAME_LEN, "%s", namespace_name);
            namespace_writable[i] = open_mode == NVS_READWRITE;
            *out_handle           = i + 1;
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

void nvs_close(nvs_handle_t handle) {
    if (handle_namespace(handle) != NULL) {
        namespaces[handle - 1][0] = '\0';
    }
}

esp_err_t nvs_commit(nvs_handle_t handle) {
    if (handle_namespace(handle) == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    save();
    return ESP_OK;
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char* key) {
    const char* namespace_name = handle_namespace(handle);
    if (namespace_name == NULL || !namespace_writable[handle - 1]) {
        return ESP_ERR_INVALID_ARG;
    }
    for (entry_t** link = &entries; *link != NULL; link = &(*link)->next) {
        entry_t* entry = *link;
        if (strcmp(entry->namespace_name, namespace_name) == 0 && strcmp(entry->key, key) == 0) {
            *link = entry->next;
            free(entry->data);
            free(entry);
            return ESP_OK;
        }
    }
    return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_erase_all(nvs_handle_t handle) {
    const char* namespace_name = handle_namespace(handle);
    if (namespace_name == NULL || !namespace_writable[handle - 1]) {
        return ESP_ERR_INVALID_ARG;
    }
    for (entry_t** link = &entries; *link != NULL;) {
        entry_t* entry = *link;
        if (strcmp(entry->namespace_name, namespace_name) == 0) {
            *link = entry->next;
            free(entry->data);
            free(entry);
        } else {
            link = &entry->next;
        }
    }
    return ESP_OK;
}

static esp_err_t set_value(nvs_handle_t handle, const char* key, entry_type_t type, const void* data, size_t length) {
    const char* namespace_name = handle_namespace(handle);
    if (namespace_name == NULL || key == NULL || strlen(key) >= MAX_NAME_LEN) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!namespace_writable[handle - 1]) {
        return ESP_ERR_NOT_ALLOWED;
    }
    return store(namespace_name, key, type, data, length);
}

static esp_err_t get_value(nvs_handle_t handle, const char* key, entry_type_t type, void* out, size_t length) {
    const char* namespace_name = handle_namespace(handle);
    if (namespace_name == NULL || key == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    entry_t* entry = find_entry(namespace_name, key);
    if (entry == NULL || entry->type != type) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (out != NULL) {
        memcpy(out, entry->data, length);
    }
    return ESP_OK;
}

#define NVS_INTEGER(suffix, ctype, entry_type)                                                \
    esp_err_t nvs_set_##suffix(nvs_handle_t handle, const char* key, ctype value) {           \
        return set_value(handle, key, entry_type, &value, sizeof(value));                     \
    }                                                                                         \
    esp_err_t nvs_get_##suffix(nvs_handle_t handle, const char* key, ctype* out_value) {      \
        return get_value(handle, key, entry_type, out_value, sizeof(*out_value));             \
    }

NVS_INTEGER(u8, uint8_t, TYPE_U8)
NVS_INTEGER(i8, int8_t, TYPE_I8)
NVS_INTEGER(u16, uint16_t, TYPE_U16)
NVS_INTEGER(i16, int16_t, TYPE_I16)
NVS_INTEGER(u32, uint32_t, TYPE_U32)
NVS_INTEGER(i32, int32_t, TYPE_I32)
NVS_INTEGER(u64, uint64_t, TYPE_U64)
NVS_INTEGER(i64, int64_t, TYPE_I64)

esp_err_t nvs_set_str(nvs_handle_t handle, const char* key, const char* value) {
    if (value == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return set_value(handle, key, TYPE_STR, value, strlen(value) + 1);
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char* key, const void* value, size_t length) {
    return set_value(handle, key, TYPE_BLOB, value, length);
}

static esp_err_t get_variable(nvs_handle_t handle, const char* key, entry_type_t type, void* out_value,
                              size_t* length) {
    const char* namespace_name = handle_namespace(handle);
    if (namespace_name == NULL || key == NULL || length == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    entry_t* entry = find_entry(namespace_name, key);
    if (entry == NULL || entry->type != type) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (out_value == NULL) {
        *length = entry->length;
        return ESP_OK;
    }
    if (*length < entry->length) {
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    memcpy(out_value, entry->data, entry->length);
    *length = entry->length;
    return ESP_OK;
}

esp_err_t nvs_get_str(nvs_handle_t handle, const char* key, char* out_value, size_t* length) {
    return get_variable(handle, key, TYPE_STR, out_value, length);
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char* key, void* out_value, size_t* length) {
    return get_variable(handle, key, TYPE_BLOB, out_value, length);
}
