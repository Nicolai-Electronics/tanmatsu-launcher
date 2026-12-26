#include "http_download.h"
#include <unistd.h>
#include "device_settings.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_system.h"
#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "fastopen.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_settings.h"

static const char* TAG = "HTTP download";

typedef struct {
    FILE*     fd;      // For downloading directly to file on filesystem
    uint8_t** buffer;  // Dynamically allocated buffer for downloading to RAM (malloced in event handler, used if fd is
                       // not set)
    size_t    size;    // File size as indicated by content-length header (set in event handler)
    size_t    received;       // Amount of data received (set in event handler)
    bool      error;          // Indication that an error event happened (set in event handler)
    bool      connected;      // Indication that the HTTP client has connected to the server (set in event handler)
    bool      finished;       // Indication that the operation has completed (set in event handler)
    bool      disconnected;   // Indication that the HTTP client has disconnected from the server (set in event handler)
    bool      out_of_memory;  // Indication that malloc failed
    bool out_of_allocated;    // Indication that the server sent more data than indicated with the content-length header
    download_callback_t callback;
    const char*         callback_text;
} http_download_info_t;

static esp_err_t _event_handler(esp_http_client_event_t* evt) {
    http_download_info_t* info = (http_download_info_t*)evt->user_data;
    switch (evt->event_id) {
        case HTTP_EVENT_ERROR:
            info->error = true;
            break;
        case HTTP_EVENT_ON_CONNECTED:
            info->connected = true;
            break;
        case HTTP_EVENT_HEADERS_SENT:
            break;
        case HTTP_EVENT_ON_HEADER: {
            const char content_length_key[] = "Content-Length";
            if ((strlen(evt->header_key) == strlen(content_length_key)) &&
                (strncasecmp(content_length_key, evt->header_key, strlen(content_length_key)) == 0)) {
                // Header value is content length
                info->size = atoi(evt->header_value);
                ESP_LOGI(TAG, "Size is known: %u bytes", info->size);
                if ((info->size > 0) &&
                    (info->buffer != NULL)) {  // Buffer poiner is set, buffer pointer points to NULL
                    if (*info->buffer != NULL) {
                        free(*info->buffer);
                    }
                    *info->buffer = malloc(info->size);
                    ESP_LOGI(TAG, "Allocated buffer (%u bytes)", info->size);
                    if (*info->buffer == NULL) {
                        info->out_of_memory = true;
                        return ESP_ERR_NO_MEM;
                    }
                }
            } else {
                ESP_LOGD(TAG, "Header: key=%s, value=%s", evt->header_key, evt->header_value);
            }
            break;
        }
        case HTTP_EVENT_ON_HEADERS_COMPLETE:
            break;
        case HTTP_EVENT_ON_STATUS_CODE:
            break;
        case HTTP_EVENT_ON_DATA:
            if (info->callback != NULL) {
                info->callback(info->received + evt->data_len, info->size, info->callback_text);
            }
            if (info->fd != NULL) {  // Write directly to file on filesystem
                fwrite(evt->data, 1, evt->data_len, info->fd);
            } else if (info->buffer != NULL && *info->buffer != NULL) {
                if (info->received + evt->data_len <= info->size) {
                    uint8_t* dest = &((*info->buffer)[info->received]);
                    memcpy(dest, evt->data, evt->data_len);
                } else {
                    ESP_LOGE(TAG, "Downloaded too much?! %u with %u in content-length header",
                             info->received + evt->data_len, info->size);
                    info->out_of_allocated = true;
                    return ESP_ERR_NO_MEM;
                }
            } else {
                return ESP_FAIL;
            }
            info->received += evt->data_len;
            break;
        case HTTP_EVENT_ON_FINISH:
            info->finished = true;
            break;
        case HTTP_EVENT_DISCONNECTED:
            info->disconnected = true;
            break;
        case HTTP_EVENT_REDIRECT:
            break;
    }
    return ESP_OK;
}

static bool download_success(esp_err_t err, http_download_info_t* info) {
    return (err == ESP_OK) && (!(info->error || info->out_of_allocated || info->out_of_memory)) && info->finished &&
           (info->received == info->size);
}

struct http_session {
    esp_http_client_handle_t client;
    http_download_info_t     info;
    esp_err_t                last_err;          // Result of the most recent esp_http_client_perform call
    int                      last_status_code;  // HTTP status code of the most recent request (0 if none received)
};

static esp_http_client_handle_t create_http_client(const char* url, http_download_info_t* info) {
    char user_agent[128] = {0};
    device_settings_get_default_http_user_agent(user_agent, sizeof(user_agent));

    esp_http_client_config_t config = {.url                 = url,
                                       .use_global_ca_store = true,
                                       .keep_alive_enable   = true,
                                       .timeout_ms          = 15000,
                                       .buffer_size         = 4096,
                                       .user_data           = info,
                                       .event_handler       = _event_handler,
                                       .user_agent          = user_agent};
    return esp_http_client_init(&config);
}

http_session_t http_session_begin(const char* initial_url) {
    struct http_session* session = calloc(1, sizeof(struct http_session));
    if (session == NULL) return NULL;

    session->client = create_http_client(initial_url, &session->info);
    if (session->client == NULL) {
        free(session);
        return NULL;
    }
    return (http_session_t)session;
}

void http_session_set_callback(http_session_t session, download_callback_t callback, const char* text) {
    if (session == NULL) return;
    session->info.callback      = callback;
    session->info.callback_text = text;
}

bool http_session_download_ram(http_session_t session, const char* url, uint8_t** ptr, size_t* size) {
    if (session == NULL || ptr == NULL) return false;
    *ptr = NULL;

    download_callback_t saved_callback      = session->info.callback;
    const char*         saved_callback_text = session->info.callback_text;

    // Two-shot reconnect: a slow caller-side operation between downloads (e.g. a
    // multi-second AppFS flash write) can let the keep-alive TLS session time
    // out server-side. If an attempt fails, drop the client, recreate it, and
    // retry up to two more times.
    for (int attempt = 0; attempt < 3; attempt++) {
        // Free any buffer the event handler malloc'd on a previous failed attempt.
        if (*ptr != NULL) {
            free(*ptr);
            *ptr = NULL;
        }

        memset(&session->info, 0, sizeof(http_download_info_t));
        session->info.buffer        = ptr;
        session->info.callback      = saved_callback;
        session->info.callback_text = saved_callback_text;

        esp_http_client_set_url(session->client, url);
        esp_err_t err             = esp_http_client_perform(session->client);
        int       status_code     = esp_http_client_get_status_code(session->client);
        session->last_err         = err;
        session->last_status_code = status_code;

        if (download_success(err, &session->info) && (status_code == 200)) {
            if (size != NULL) {
                *size = session->info.size;
            }
            return true;
        }

        if (attempt < 2) {
            ESP_LOGW(TAG, "Download failed (err=%s, status=%d), reconnecting and retrying (attempt %d/2)",
                     esp_err_to_name(err), status_code, attempt + 1);
            esp_http_client_cleanup(session->client);
            session->client = create_http_client(url, &session->info);
            if (session->client == NULL) {
                ESP_LOGE(TAG, "Failed to recreate HTTP client");
                if (*ptr != NULL) {
                    free(*ptr);
                    *ptr = NULL;
                }
                return false;
            }
        }
    }

    if (*ptr != NULL) {
        free(*ptr);
        *ptr = NULL;
    }
    return false;
}

bool http_session_post_ram(http_session_t session, const char* url, const char* content_type, const char* body,
                           size_t body_length, uint8_t** ptr, size_t* size) {
    if (session == NULL || ptr == NULL || body == NULL) return false;
    *ptr = NULL;

    download_callback_t saved_callback      = session->info.callback;
    const char*         saved_callback_text = session->info.callback_text;

    memset(&session->info, 0, sizeof(http_download_info_t));
    session->info.buffer        = ptr;
    session->info.callback      = saved_callback;
    session->info.callback_text = saved_callback_text;

    // POST requests are not retried as they might not be idempotent
    esp_http_client_set_url(session->client, url);
    esp_http_client_set_method(session->client, HTTP_METHOD_POST);
    esp_http_client_set_header(session->client, "Content-Type", content_type);
    esp_http_client_set_post_field(session->client, body, body_length);
    esp_err_t err             = esp_http_client_perform(session->client);
    int       status_code     = esp_http_client_get_status_code(session->client);
    session->last_err         = err;
    session->last_status_code = status_code;

    // Restore the session to its default state so it can be re-used for downloads
    esp_http_client_set_post_field(session->client, NULL, 0);
    esp_http_client_delete_header(session->client, "Content-Type");
    esp_http_client_set_method(session->client, HTTP_METHOD_GET);

    if (download_success(err, &session->info) && (status_code == 200)) {
        if (size != NULL) {
            *size = session->info.size;
        }
        return true;
    }

    ESP_LOGE(TAG, "POST request failed (err=%s, status=%d)", esp_err_to_name(err), status_code);
    if (*ptr != NULL) {
        free(*ptr);
        *ptr = NULL;
    }
    return false;
}

bool http_session_download_file(http_session_t session, const char* url, const char* path) {
    if (session == NULL || path == NULL) return false;

    download_callback_t saved_callback      = session->info.callback;
    const char*         saved_callback_text = session->info.callback_text;

    // Two-shot reconnect: a slow caller-side operation between downloads (e.g. a
    // multi-second AppFS flash write) can let the keep-alive TLS session time
    // out server-side. If an attempt fails, drop the client, recreate it, and
    // retry this single file up to two more times.
    for (int attempt = 0; attempt < 3; attempt++) {
        FILE* fd = fastopen(path, "w");
        if (fd == NULL) {
            ESP_LOGE(TAG, "Failed to open file");
            return false;
        }

        memset(&session->info, 0, sizeof(http_download_info_t));
        session->info.fd            = fd;
        session->info.callback      = saved_callback;
        session->info.callback_text = saved_callback_text;

        esp_http_client_set_url(session->client, url);
        esp_err_t err             = esp_http_client_perform(session->client);
        int       status_code     = esp_http_client_get_status_code(session->client);
        session->last_err         = err;
        session->last_status_code = status_code;
        fastclose(fd);

        if (download_success(err, &session->info) && (status_code == 200)) {
            return true;
        }

        if (attempt < 2) {
            ESP_LOGW(TAG, "Download failed (err=%s, status=%d), reconnecting and retrying (attempt %d/2)",
                     esp_err_to_name(err), status_code, attempt + 1);
            esp_http_client_cleanup(session->client);
            session->client = create_http_client(url, &session->info);
            if (session->client == NULL) {
                ESP_LOGE(TAG, "Failed to recreate HTTP client");
                unlink(path);
                return false;
            }
        }
    }

    // All attempts failed: remove the (possibly empty or partial) file so callers
    // don't have to know about this side effect of opening with mode "w".
    unlink(path);
    return false;
}

http_result_t http_session_get_last_result(http_session_t session) {
    if (session == NULL) return HTTP_RESULT_OTHER;

    int status = session->last_status_code;
    if (status >= 400 && status < 500) return HTTP_RESULT_CLIENT_ERROR;
    if (status >= 500 && status < 600) return HTTP_RESULT_SERVER_ERROR;
    if (status == 200) return HTTP_RESULT_OK;

    // No (usable) status code was received: the connection could not be established, or it
    // dropped/timed out before a response arrived.
    switch (session->last_err) {
        case ESP_ERR_HTTP_CONNECT:
        case ESP_ERR_HTTP_CONNECTING:
        case ESP_ERR_HTTP_EAGAIN:
        case ESP_ERR_HTTP_READ_TIMEOUT:
        case ESP_ERR_HTTP_CONNECTION_CLOSED:
        case ESP_ERR_HTTP_INCOMPLETE_DATA:
            return HTTP_RESULT_TIMEOUT;
        default:
            return HTTP_RESULT_OTHER;
    }
}

void http_session_end(http_session_t session) {
    if (session == NULL) return;
    if (session->client != NULL) {
        esp_http_client_cleanup(session->client);
    }
    free(session);
}
