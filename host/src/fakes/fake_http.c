// SPDX-License-Identifier: MIT
// HTTP client (main/http_download.c) for the PC build.
//
// Without a network (the default) every request times out. With "network on" in a test script, requests to any
// server are answered from the fixture repository in host/repository (HOST_REPOSITORY_DIR), as the app repository's
// API would:
//   <base uri>/projects?category=X  v1/projects.json, only the projects in category X (all without a category)
//   <base uri>/projects/<slug>      the "project" object of <slug> from v1/projects.json
//   any other path                  the file <path>.json, or else the file <path> (data files, icons)
// The server's host name, other query parameters and double slashes are ignored. A missing file is a 404.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "host.h"
#include "http_download.h"

static bool network_connected = false;

void host_network_set_connected(bool connected) {
    network_connected = connected;
}

bool host_network_connected(void) {
    return network_connected;
}

struct http_session {
    http_result_t       last_result;
    download_callback_t callback;
    const char*         callback_text;
};

static bool read_file(const char* path, uint8_t** out_data, size_t* out_size) {
    FILE* fd = fopen(path, "rb");
    if (fd == NULL) return false;
    fseek(fd, 0, SEEK_END);
    long size = ftell(fd);
    fseek(fd, 0, SEEK_SET);
    uint8_t* data = malloc(size > 0 ? size : 1);
    if (data == NULL || fread(data, 1, size, fd) != (size_t)size) {
        free(data);
        fclose(fd);
        return false;
    }
    fclose(fd);
    *out_data = data;
    *out_size = size;
    return true;
}

static bool json_response(cJSON* json, uint8_t** out_data, size_t* out_size) {
    char* text = cJSON_PrintUnformatted(json);
    if (text == NULL) return false;
    *out_data = (uint8_t*)text;
    *out_size = strlen(text);
    return true;
}

static bool in_category(cJSON* entry, const char* category) {
    cJSON* categories = cJSON_GetObjectItem(cJSON_GetObjectItem(entry, "project"), "categories");
    cJSON* item       = NULL;
    cJSON_ArrayForEach(item, categories) {
        if (cJSON_IsString(item) && strcmp(item->valuestring, category) == 0) return true;
    }
    return false;
}

// The API's answer for path (with a leading slash, without the query); category may be NULL.
static bool respond(const char* path, const char* category, uint8_t** out_data, size_t* out_size) {
    char file[1024];

    // <base uri>/projects/<slug>: look the project up in the project list
    const char* last_slash = strrchr(path, '/');
    if (last_slash > path) {
        const char* parent = last_slash - 1;
        while (parent > path && *parent != '/') parent--;
        if (strncmp(parent, "/projects/", strlen("/projects/")) == 0) {
            snprintf(file, sizeof(file), "%s%.*s/projects.json", HOST_REPOSITORY_DIR, (int)(parent - path), path);
            uint8_t* list_data = NULL;
            size_t   list_size = 0;
            if (!read_file(file, &list_data, &list_size)) return false;
            cJSON* list = cJSON_ParseWithLength((char*)list_data, list_size);
            free(list_data);
            bool   found = false;
            cJSON* entry = NULL;
            cJSON_ArrayForEach(entry, list) {
                cJSON* slug = cJSON_GetObjectItem(entry, "slug");
                if (cJSON_IsString(slug) && strcmp(slug->valuestring, last_slash + 1) == 0) {
                    found = json_response(cJSON_GetObjectItem(entry, "project"), out_data, out_size);
                    break;
                }
            }
            cJSON_Delete(list);
            return found;
        }
    }

    snprintf(file, sizeof(file), "%s%s.json", HOST_REPOSITORY_DIR, path);
    if (read_file(file, out_data, out_size)) {
        if (category == NULL || strcmp(last_slash, "/projects") != 0) return true;
        // <base uri>/projects?category=X: only the projects in that category
        cJSON* list = cJSON_ParseWithLength((char*)*out_data, *out_size);
        free(*out_data);
        *out_data = NULL;
        if (list == NULL) return false;
        cJSON* filtered = cJSON_CreateArray();
        cJSON* entry    = NULL;
        cJSON_ArrayForEach(entry, list) {
            if (in_category(entry, category)) cJSON_AddItemToArray(filtered, cJSON_Duplicate(entry, true));
        }
        bool result = json_response(filtered, out_data, out_size);
        cJSON_Delete(filtered);
        cJSON_Delete(list);
        return result;
    }

    snprintf(file, sizeof(file), "%s%s", HOST_REPOSITORY_DIR, path);
    return read_file(file, out_data, out_size);
}

static bool request(http_session_t session, const char* url, uint8_t** out_data, size_t* out_size) {
    *out_data = NULL;
    *out_size = 0;
    if (!network_connected) {
        if (session) session->last_result = HTTP_RESULT_TIMEOUT;
        return false;
    }

    // Path without the scheme, host and query, with double slashes collapsed
    const char* start  = strstr(url, "://");
    start              = start != NULL ? strchr(start + 3, '/') : url;
    char path[512]     = "";
    char category[128] = "";
    if (start != NULL) {
        size_t length = 0;
        for (const char* c = start; *c != '\0' && *c != '?' && length + 1 < sizeof(path); c++) {
            if (*c == '/' && length > 0 && path[length - 1] == '/') continue;
            path[length++] = *c;
        }
        path[length]        = '\0';
        const char* query   = strchr(start, '?');
        const char* setting = query != NULL ? strstr(query, "category=") : NULL;
        if (setting != NULL && (setting[-1] == '?' || setting[-1] == '&')) {
            setting += strlen("category=");
            snprintf(category, sizeof(category), "%.*s", (int)strcspn(setting, "&"), setting);
        }
    }

    bool found = path[0] == '/' && strstr(path, "..") == NULL &&
                 respond(path, category[0] != '\0' ? category : NULL, out_data, out_size);
    if (session) session->last_result = found ? HTTP_RESULT_OK : HTTP_RESULT_CLIENT_ERROR;
    if (found && session && session->callback) session->callback(*out_size, *out_size, session->callback_text);
    return found;
}

http_session_t http_session_begin(const char* initial_url) {
    (void)initial_url;
    http_session_t session = calloc(1, sizeof(struct http_session));
    if (session != NULL) {
        session->last_result = HTTP_RESULT_OK;
    }
    return session;
}

void http_session_set_callback(http_session_t session, download_callback_t callback, const char* text) {
    if (session == NULL) return;
    session->callback      = callback;
    session->callback_text = text;
}

bool http_session_download_ram(http_session_t session, const char* url, uint8_t** ptr, size_t* size) {
    return request(session, url, ptr, size);
}

bool http_session_post_ram(http_session_t session, const char* url, const char* content_type, const char* body,
                           size_t body_length, uint8_t** ptr, size_t* size) {
    (void)content_type;
    (void)body;
    (void)body_length;
    (void)url;
    (void)ptr;
    (void)size;
    if (session) session->last_result = network_connected ? HTTP_RESULT_CLIENT_ERROR : HTTP_RESULT_TIMEOUT;
    return false;
}

bool http_session_download_file(http_session_t session, const char* url, const char* path) {
    uint8_t* data = NULL;
    size_t   size = 0;
    if (!request(session, url, &data, &size)) return false;
    FILE* fd = fopen(path, "wb");
    bool  ok = fd != NULL && fwrite(data, 1, size, fd) == size;
    if (fd != NULL) fclose(fd);
    free(data);
    return ok;
}

http_result_t http_session_get_last_result(http_session_t session) {
    return session ? session->last_result : HTTP_RESULT_OTHER;
}

void http_session_end(http_session_t session) {
    free(session);
}
