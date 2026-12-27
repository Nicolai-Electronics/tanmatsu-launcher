#include "radio_badgelink_protocol_client.h"
#include <stdbool.h>
#include <string.h>
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)
#include "cobs.h"
#include "esp_crc.h"
#include "esp_hosted.h"
#include "freertos/semphr.h"
#include "pb_decode.h"
#include "pb_encode.h"

static const char TAG[] = "badgelink client";

#define BADGELINK_CLIENT_PROTOCOL_VERSION      3
#define BADGELINK_CLIENT_CHUNK_MAX_SIZE         4096
#define BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS     2000
#define BADGELINK_CLIENT_CHUNK_TIMEOUT_MS       2000
#define BADGELINK_CLIENT_XFER_TIMEOUT_MS         10000
#define BADGELINK_CLIENT_FRAME_CAP              COBS_ENCODED_MAX_LENGTH(badgelink_Packet_size + 4)

static SemaphoreHandle_t    client_mutex          = NULL;
static SemaphoreHandle_t    client_rx_semaphore    = NULL;
static uint8_t              client_tx_buffer[BADGELINK_CLIENT_FRAME_CAP];
static uint8_t               client_rx_buffer[BADGELINK_CLIENT_FRAME_CAP];
static size_t                client_rx_length      = 0;
static uint64_t               client_next_serial     = 0;
static bool                   client_connected       = false;
static uint32_t               client_negotiated_version = 1;
static badgelink_StatusCode   client_last_status     = badgelink_StatusCode_StatusOk;
static badgelink_Packet       g_packet;
static uint8_t                client_xfer_scratch[BADGELINK_CLIENT_CHUNK_MAX_SIZE];

static esp_err_t status_to_esp_err(badgelink_StatusCode code) {
    switch (code) {
        case badgelink_StatusCode_StatusOk: return ESP_OK;
        case badgelink_StatusCode_StatusNotSupported: return ESP_ERR_NOT_SUPPORTED;
        case badgelink_StatusCode_StatusNotFound: return ESP_ERR_NOT_FOUND;
        case badgelink_StatusCode_StatusMalformed: return ESP_ERR_INVALID_ARG;
        case badgelink_StatusCode_StatusIllegalState: return ESP_ERR_INVALID_STATE;
        case badgelink_StatusCode_StatusNoSpace: return ESP_ERR_NO_MEM;
        case badgelink_StatusCode_StatusInternalError:
        case badgelink_StatusCode_StatusNotEmpty:
        case badgelink_StatusCode_StatusIsFile:
        case badgelink_StatusCode_StatusIsDir:
        case badgelink_StatusCode_StatusExists:
        default: return ESP_FAIL;
    }
}

static esp_err_t copy_str(char* dst, size_t dst_size, const char* src) {
    if (src == NULL) {
        dst[0] = '\0';
        return ESP_OK;
    }
    size_t len = strlen(src);
    if (len >= dst_size) {
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(dst, src, len + 1);
    return ESP_OK;
}

static void client_rx_callback(uint32_t msg_id, const uint8_t* data, size_t length) {
    if (msg_id != 0x02) {
        ESP_LOGW(TAG, "Received badgelink message with unexpected ID: %u", msg_id);
        return;
    }
    if (!client_mutex || !client_rx_semaphore) {
        ESP_LOGW(TAG, "Received badgelink message but client not initialized");
        return;
    }
    if (length == 0 || length > sizeof(client_rx_buffer)) {
        ESP_LOGW(TAG, "Received badgelink message but size incorrect: %zu", length);
        return;
    }
    memcpy(client_rx_buffer, data, length);
    client_rx_length = length;
    xSemaphoreGive(client_rx_semaphore);
}

static esp_err_t send_packet(const badgelink_Packet* pkt) {
    size_t packed_len;
    if (!pb_get_encoded_size(&packed_len, &badgelink_Packet_msg, pkt)) {
        ESP_LOGE(TAG, "Packet is not encodable");
        return ESP_ERR_INVALID_SIZE;
    }
    size_t frame_len = packed_len + 4;
    if (COBS_ENCODED_MAX_LENGTH(frame_len) > sizeof(client_tx_buffer)) {
        ESP_LOGE(TAG, "Packet too large to send");
        return ESP_ERR_INVALID_SIZE;
    }

    size_t       offset = sizeof(client_tx_buffer) - frame_len;
    pb_ostream_t stream  = pb_ostream_from_buffer(client_tx_buffer + offset, packed_len);
    if (!pb_encode(&stream, &badgelink_Packet_msg, pkt)) {
        ESP_LOGE(TAG, "Failed to encode packet");
        return ESP_FAIL;
    }

    uint32_t crc                            = esp_crc32_le(0, client_tx_buffer + offset, packed_len);
    client_tx_buffer[offset + packed_len]     = (uint8_t)crc;
    client_tx_buffer[offset + packed_len + 1] = (uint8_t)(crc >> 8);
    client_tx_buffer[offset + packed_len + 2] = (uint8_t)(crc >> 16);
    client_tx_buffer[offset + packed_len + 3] = (uint8_t)(crc >> 24);

    size_t encoded_len = cobs_encode(client_tx_buffer, client_tx_buffer + offset, frame_len);
    return esp_hosted_send_custom_data(0x02, client_tx_buffer, encoded_len);
}

static esp_err_t recv_packet(badgelink_Packet* out_pkt, TickType_t timeout) {
    if (xSemaphoreTake(client_rx_semaphore, timeout) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    size_t len = client_rx_length;
    if (len < 6) {
        ESP_LOGE(TAG, "Frame too short: %zu bytes", len);
        return ESP_FAIL;
    }

    size_t decoded_len = cobs_decode(client_rx_buffer, client_rx_buffer, len);
    if (decoded_len < 4) {
        ESP_LOGE(TAG, "Decoded frame too short: %zu bytes", decoded_len);
        return ESP_FAIL;
    }

    uint32_t actual_crc = esp_crc32_le(0, client_rx_buffer, decoded_len - 4);
    uint32_t packet_crc = client_rx_buffer[decoded_len - 4] | (client_rx_buffer[decoded_len - 3] << 8) |
                         (client_rx_buffer[decoded_len - 2] << 16) | (client_rx_buffer[decoded_len - 1] << 24);
    if (actual_crc != packet_crc) {
        ESP_LOGE(TAG, "CRC32 mismatch: packet 0x%08x, actual 0x%08x", packet_crc, actual_crc);
        return ESP_ERR_INVALID_CRC;
    }

    pb_istream_t istream = pb_istream_from_buffer(client_rx_buffer, decoded_len - 4);
    if (!pb_decode(&istream, &badgelink_Packet_msg, out_pkt)) {
        ESP_LOGE(TAG, "Failed to decode packet");
        return ESP_FAIL;
    }
    return ESP_OK;
}

// Assumes client_mutex is held. Sends g_packet (already fully populated) and
// overwrites it in place with the decoded response.
static esp_err_t transact_locked(TickType_t timeout) {
    uint64_t sent_serial = g_packet.serial;
    xSemaphoreTake(client_rx_semaphore, 0);
    esp_err_t err = send_packet(&g_packet);
    if (err != ESP_OK) {
        return err;
    }
    err = recv_packet(&g_packet, timeout);
    if (err != ESP_OK) {
        return err;
    }
    if (g_packet.serial != sent_serial) {
        ESP_LOGE(TAG, "Serial mismatch: expected %llu, got %llu", sent_serial, g_packet.serial);
        return ESP_FAIL;
    }
    return ESP_OK;
}

// Assumes client_mutex is held and g_packet.packet.request has already been
// filled in by the caller (including which_req).
static esp_err_t do_request_locked(TickType_t timeout) {
    g_packet.serial       = client_next_serial++;
    g_packet.which_packet = badgelink_Packet_request_tag;

    esp_err_t err = transact_locked(timeout);
    if (err != ESP_OK) {
        if (err == ESP_ERR_TIMEOUT) {
            client_connected = false;
        }
        return err;
    }
    if (g_packet.which_packet != badgelink_Packet_response_tag) {
        ESP_LOGE(TAG, "Expected response packet, got %d", g_packet.which_packet);
        return ESP_FAIL;
    }
    client_last_status = g_packet.packet.response.status_code;
    return status_to_esp_err(client_last_status);
}

static esp_err_t ensure_connected(void) {
    if (client_connected) {
        return ESP_OK;
    }
    if (!client_mutex || !client_rx_semaphore) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    if (client_connected) {
        xSemaphoreGive(client_mutex);
        return ESP_OK;
    }

    g_packet.serial        = client_next_serial;
    g_packet.which_packet  = badgelink_Packet_sync_tag;
    g_packet.packet.sync   = true;
    esp_err_t err          = transact_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    client_next_serial++;
    if (err == ESP_OK && (g_packet.which_packet != badgelink_Packet_sync_tag || !g_packet.packet.sync)) {
        ESP_LOGE(TAG, "Invalid sync response");
        err = ESP_FAIL;
    }

    if (err == ESP_OK) {
        memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
        g_packet.packet.request.which_req                   = badgelink_Request_version_req_tag;
        g_packet.packet.request.req.version_req.client_version = BADGELINK_CLIENT_PROTOCOL_VERSION;
        err = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
        if (err == ESP_OK && g_packet.packet.response.which_resp == badgelink_Response_version_resp_tag) {
            client_negotiated_version = g_packet.packet.response.resp.version_resp.negotiated_version;
            ESP_LOGI(TAG, "Negotiated badgelink protocol version %u (server v%u)", client_negotiated_version,
                     g_packet.packet.response.resp.version_resp.server_version);
        } else {
            client_negotiated_version = 1;
            ESP_LOGW(TAG, "Version negotiation failed, assuming protocol v1");
        }
        client_connected = true;
        err              = ESP_OK;
    }

    xSemaphoreGive(client_mutex);
    return err;
}

static void xfer_abort_locked(void) {
    memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
    g_packet.packet.request.which_req     = badgelink_Request_xfer_ctrl_tag;
    g_packet.packet.request.req.xfer_ctrl = badgelink_XferReq_XferAbort;
    do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
}

esp_err_t radio_badgelink_protocol_client_init(void) {
    client_mutex       = xSemaphoreCreateMutex();
    client_rx_semaphore = xSemaphoreCreateBinary();
    if (client_mutex == NULL || client_rx_semaphore == NULL) {
        if (client_mutex != NULL) {
            vSemaphoreDelete(client_mutex);
            client_mutex = NULL;
        }
        if (client_rx_semaphore != NULL) {
            vSemaphoreDelete(client_rx_semaphore);
            client_rx_semaphore = NULL;
        }
        return ESP_ERR_NO_MEM;
    }

    client_next_serial         = 0;
    client_connected           = false;
    client_negotiated_version = 1;
    client_last_status         = badgelink_StatusCode_StatusOk;

    return esp_hosted_register_custom_callback(0x02, client_rx_callback);
}

esp_err_t radio_badgelink_protocol_client_connect(void) {
    client_connected = false;
    return ensure_connected();
}

uint32_t radio_badgelink_protocol_client_get_protocol_version(void) {
    return client_negotiated_version;
}

badgelink_StatusCode radio_badgelink_protocol_client_get_last_status(void) {
    return client_last_status;
}

// Misc

esp_err_t radio_badgelink_protocol_client_start_app(const char* slug, const char* arg) {
    if (slug == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_StartAppReq* req = &g_packet.packet.request.req.start_app;
    memset(req, 0, sizeof(*req));
    err = copy_str(req->slug, sizeof(req->slug), slug);
    if (err == ESP_OK) {
        err = copy_str(req->arg, sizeof(req->arg), arg);
    }
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_start_app_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_set_usb_mode(badgelink_UsbMode mode) {
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
    g_packet.packet.request.which_req              = badgelink_Request_set_usb_mode_tag;
    g_packet.packet.request.req.set_usb_mode.mode = mode;
    err                                             = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    xSemaphoreGive(client_mutex);
    return err;
}

// NVS

esp_err_t radio_badgelink_protocol_client_nvs_list(const char* namespace_filter, badgelink_NvsEntry* out_entries,
                                                   uint32_t max_entries, uint32_t* out_count) {
    if (out_entries == NULL || out_count == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    uint32_t received = 0;
    uint32_t offset   = 0;
    while (true) {
        badgelink_NvsActionReq* req = &g_packet.packet.request.req.nvs_action;
        memset(req, 0, sizeof(*req));
        req->type = badgelink_NvsActionType_NvsActionList;
        err       = copy_str(req->namespc, sizeof(req->namespc), namespace_filter);
        if (err != ESP_OK) {
            break;
        }
        req->list_offset                  = offset;
        g_packet.packet.request.which_req = badgelink_Request_nvs_action_tag;

        err = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_CHUNK_TIMEOUT_MS));
        if (err != ESP_OK) {
            break;
        }
        if (g_packet.packet.response.which_resp != badgelink_Response_nvs_resp_tag ||
            g_packet.packet.response.resp.nvs_resp.which_val != badgelink_NvsActionResp_entries_tag) {
            err = ESP_FAIL;
            break;
        }

        badgelink_NvsEntriesList* list = &g_packet.packet.response.resp.nvs_resp.val.entries;
        for (uint32_t i = 0; i < list->entries_count && received < max_entries; i++) {
            out_entries[received++] = list->entries[i];
        }
        offset += list->entries_count;
        if (list->entries_count == 0 || offset >= list->total_entries) {
            break;
        }
    }
    if (err == ESP_OK) {
        *out_count = received;
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_nvs_read(const char* namespace_name, const char* key,
                                                   badgelink_NvsValueType type, badgelink_NvsValue* out_value) {
    if (namespace_name == NULL || key == NULL || out_value == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_NvsActionReq* req = &g_packet.packet.request.req.nvs_action;
    memset(req, 0, sizeof(*req));
    req->type      = badgelink_NvsActionType_NvsActionRead;
    req->read_type = type;
    err            = copy_str(req->namespc, sizeof(req->namespc), namespace_name);
    if (err == ESP_OK) {
        err = copy_str(req->key, sizeof(req->key), key);
    }
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_nvs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    if (err == ESP_OK) {
        if (g_packet.packet.response.which_resp != badgelink_Response_nvs_resp_tag ||
            g_packet.packet.response.resp.nvs_resp.which_val != badgelink_NvsActionResp_rdata_tag) {
            err = ESP_FAIL;
        } else {
            *out_value = g_packet.packet.response.resp.nvs_resp.val.rdata;
        }
    }
    xSemaphoreGive(client_mutex);
    return err;
}

static esp_err_t nvs_write_common(const char* namespace_name, const char* key, badgelink_NvsValue* wdata) {
    if (namespace_name == NULL || key == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_NvsActionReq* req = &g_packet.packet.request.req.nvs_action;
    memset(req, 0, sizeof(*req));
    req->type      = badgelink_NvsActionType_NvsActionWrite;
    req->has_wdata = true;
    req->wdata     = *wdata;
    err            = copy_str(req->namespc, sizeof(req->namespc), namespace_name);
    if (err == ESP_OK) {
        err = copy_str(req->key, sizeof(req->key), key);
    }
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_nvs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_nvs_write_numeric(const char* namespace_name, const char* key,
                                                            badgelink_NvsValueType type, uint64_t value) {
    badgelink_NvsValue wdata = badgelink_NvsValue_init_zero;
    wdata.type               = type;
    wdata.which_val          = badgelink_NvsValue_numericval_tag;
    wdata.val.numericval     = value;
    return nvs_write_common(namespace_name, key, &wdata);
}

esp_err_t radio_badgelink_protocol_client_nvs_write_string(const char* namespace_name, const char* key,
                                                           const char* value) {
    if (value == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    badgelink_NvsValue wdata = badgelink_NvsValue_init_zero;
    wdata.type               = badgelink_NvsValueType_NvsValueString;
    wdata.which_val          = badgelink_NvsValue_stringval_tag;
    esp_err_t err            = copy_str(wdata.val.stringval, sizeof(wdata.val.stringval), value);
    if (err != ESP_OK) {
        return err;
    }
    return nvs_write_common(namespace_name, key, &wdata);
}

esp_err_t radio_badgelink_protocol_client_nvs_write_blob(const char* namespace_name, const char* key,
                                                         const void* data, size_t length) {
    if (data == NULL && length != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    badgelink_NvsValue wdata = badgelink_NvsValue_init_zero;
    wdata.type               = badgelink_NvsValueType_NvsValueBlob;
    wdata.which_val          = badgelink_NvsValue_blobval_tag;
    if (length > sizeof(wdata.val.blobval.bytes)) {
        return ESP_ERR_INVALID_SIZE;
    }
    wdata.val.blobval.size = length;
    memcpy(wdata.val.blobval.bytes, data, length);
    return nvs_write_common(namespace_name, key, &wdata);
}

esp_err_t radio_badgelink_protocol_client_nvs_delete(const char* namespace_name, const char* key) {
    if (namespace_name == NULL || key == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_NvsActionReq* req = &g_packet.packet.request.req.nvs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_NvsActionType_NvsActionDelete;
    err       = copy_str(req->namespc, sizeof(req->namespc), namespace_name);
    if (err == ESP_OK) {
        err = copy_str(req->key, sizeof(req->key), key);
    }
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_nvs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    xSemaphoreGive(client_mutex);
    return err;
}

// AppFS

esp_err_t radio_badgelink_protocol_client_appfs_list(badgelink_AppfsMetadata* out_entries, uint32_t max_entries,
                                                     uint32_t* out_count) {
    if (out_entries == NULL || out_count == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    uint32_t received = 0;
    uint32_t offset   = 0;
    while (true) {
        badgelink_AppfsActionReq* req = &g_packet.packet.request.req.appfs_action;
        memset(req, 0, sizeof(*req));
        req->type                         = badgelink_FsActionType_FsActionList;
        req->list_offset                  = offset;
        g_packet.packet.request.which_req = badgelink_Request_appfs_action_tag;

        err = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_CHUNK_TIMEOUT_MS));
        if (err != ESP_OK) {
            break;
        }
        if (g_packet.packet.response.which_resp != badgelink_Response_appfs_resp_tag ||
            g_packet.packet.response.resp.appfs_resp.which_val != badgelink_AppfsActionResp_list_tag) {
            err = ESP_FAIL;
            break;
        }

        badgelink_AppfsList* list = &g_packet.packet.response.resp.appfs_resp.val.list;
        for (uint32_t i = 0; i < list->list_count && received < max_entries; i++) {
            out_entries[received++] = list->list[i];
        }
        offset += list->list_count;
        if (list->list_count == 0 || offset >= list->total_size) {
            break;
        }
    }
    if (err == ESP_OK) {
        *out_count = received;
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_appfs_stat(const char* slug, badgelink_AppfsMetadata* out_metadata) {
    if (slug == NULL || out_metadata == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_AppfsActionReq* req = &g_packet.packet.request.req.appfs_action;
    memset(req, 0, sizeof(*req));
    req->type     = badgelink_FsActionType_FsActionStat;
    req->which_id = badgelink_AppfsActionReq_slug_tag;
    err           = copy_str(req->id.slug, sizeof(req->id.slug), slug);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_appfs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    if (err == ESP_OK) {
        if (g_packet.packet.response.which_resp != badgelink_Response_appfs_resp_tag ||
            g_packet.packet.response.resp.appfs_resp.which_val != badgelink_AppfsActionResp_metadata_tag) {
            err = ESP_FAIL;
        } else {
            *out_metadata = g_packet.packet.response.resp.appfs_resp.val.metadata;
        }
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_appfs_crc32(const char* slug, uint32_t* out_crc32) {
    if (slug == NULL || out_crc32 == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_AppfsActionReq* req = &g_packet.packet.request.req.appfs_action;
    memset(req, 0, sizeof(*req));
    req->type     = badgelink_FsActionType_FsActionCrc23;
    req->which_id = badgelink_AppfsActionReq_slug_tag;
    err           = copy_str(req->id.slug, sizeof(req->id.slug), slug);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_appfs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    if (err == ESP_OK) {
        if (g_packet.packet.response.which_resp != badgelink_Response_appfs_resp_tag ||
            g_packet.packet.response.resp.appfs_resp.which_val != badgelink_AppfsActionResp_crc32_tag) {
            err = ESP_FAIL;
        } else {
            *out_crc32 = g_packet.packet.response.resp.appfs_resp.val.crc32;
        }
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_appfs_delete(const char* slug) {
    if (slug == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_AppfsActionReq* req = &g_packet.packet.request.req.appfs_action;
    memset(req, 0, sizeof(*req));
    req->type     = badgelink_FsActionType_FsActionDelete;
    req->which_id = badgelink_AppfsActionReq_slug_tag;
    err           = copy_str(req->id.slug, sizeof(req->id.slug), slug);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_appfs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_appfs_usage(badgelink_FsUsage* out_usage) {
    if (out_usage == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_AppfsActionReq* req = &g_packet.packet.request.req.appfs_action;
    memset(req, 0, sizeof(*req));
    req->type                         = badgelink_FsActionType_FsActionGetUsage;
    g_packet.packet.request.which_req = badgelink_Request_appfs_action_tag;
    err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    if (err == ESP_OK) {
        if (g_packet.packet.response.which_resp != badgelink_Response_appfs_resp_tag ||
            g_packet.packet.response.resp.appfs_resp.which_val != badgelink_AppfsActionResp_usage_tag) {
            err = ESP_FAIL;
        } else {
            *out_usage = g_packet.packet.response.resp.appfs_resp.val.usage;
        }
    }
    xSemaphoreGive(client_mutex);
    return err;
}

static uint32_t compute_crc32(radio_badgelink_client_read_cb_t read_cb, void* ctx, uint32_t size, esp_err_t* out_err) {
    uint32_t crc = 0;
    for (uint32_t pos = 0; pos < size; pos += BADGELINK_CLIENT_CHUNK_MAX_SIZE) {
        uint32_t len = size - pos < BADGELINK_CLIENT_CHUNK_MAX_SIZE ? size - pos : BADGELINK_CLIENT_CHUNK_MAX_SIZE;
        esp_err_t err = read_cb(ctx, pos, client_xfer_scratch, len);
        if (err != ESP_OK) {
            *out_err = err;
            return 0;
        }
        crc = esp_crc32_le(crc, client_xfer_scratch, len);
    }
    *out_err = ESP_OK;
    return crc;
}

esp_err_t radio_badgelink_protocol_client_appfs_upload(const badgelink_AppfsMetadata* metadata, uint32_t size,
                                                       radio_badgelink_client_read_cb_t read_cb, void* ctx) {
    if (metadata == NULL || read_cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);

    uint32_t crc = compute_crc32(read_cb, ctx, size, &err);
    if (err != ESP_OK) {
        xSemaphoreGive(client_mutex);
        return err;
    }

    badgelink_AppfsActionReq* req = &g_packet.packet.request.req.appfs_action;
    memset(req, 0, sizeof(*req));
    req->type         = badgelink_FsActionType_FsActionUpload;
    req->which_id     = badgelink_AppfsActionReq_metadata_tag;
    req->id.metadata  = *metadata;
    req->id.metadata.size = size;
    req->crc32        = crc;
    g_packet.packet.request.which_req = badgelink_Request_appfs_action_tag;
    err = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));

    for (uint32_t pos = 0; err == ESP_OK && pos < size; pos += BADGELINK_CLIENT_CHUNK_MAX_SIZE) {
        uint32_t len = size - pos < BADGELINK_CLIENT_CHUNK_MAX_SIZE ? size - pos : BADGELINK_CLIENT_CHUNK_MAX_SIZE;
        err          = read_cb(ctx, pos, client_xfer_scratch, len);
        if (err == ESP_OK) {
            memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
            g_packet.packet.request.which_req              = badgelink_Request_upload_chunk_tag;
            g_packet.packet.request.req.upload_chunk.position = pos;
            g_packet.packet.request.req.upload_chunk.data.size = len;
            memcpy(g_packet.packet.request.req.upload_chunk.data.bytes, client_xfer_scratch, len);
            err = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_CHUNK_TIMEOUT_MS));
        }
    }

    if (err == ESP_OK) {
        memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
        g_packet.packet.request.which_req     = badgelink_Request_xfer_ctrl_tag;
        g_packet.packet.request.req.xfer_ctrl = badgelink_XferReq_XferFinish;
        err                                   = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));
    } else {
        xfer_abort_locked();
    }

    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_appfs_download(const char* slug, radio_badgelink_client_write_cb_t write_cb,
                                                         void* ctx, uint32_t* out_size) {
    if (slug == NULL || write_cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);

    badgelink_AppfsActionReq* req = &g_packet.packet.request.req.appfs_action;
    memset(req, 0, sizeof(*req));
    req->type     = badgelink_FsActionType_FsActionDownload;
    req->which_id = badgelink_AppfsActionReq_slug_tag;
    err           = copy_str(req->id.slug, sizeof(req->id.slug), slug);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_appfs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));
    }
    if (err != ESP_OK) {
        xSemaphoreGive(client_mutex);
        return err;
    }
    if (g_packet.packet.response.which_resp != badgelink_Response_appfs_resp_tag ||
        g_packet.packet.response.resp.appfs_resp.which_val != badgelink_AppfsActionResp_crc32_tag) {
        xSemaphoreGive(client_mutex);
        return ESP_FAIL;
    }

    uint32_t size         = g_packet.packet.response.resp.appfs_resp.size;
    uint32_t expected_crc = g_packet.packet.response.resp.appfs_resp.val.crc32;
    uint32_t running_crc  = 0;
    uint32_t pos          = 0;

    while (err == ESP_OK && pos < size) {
        memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
        g_packet.packet.request.which_req     = badgelink_Request_xfer_ctrl_tag;
        g_packet.packet.request.req.xfer_ctrl = badgelink_XferReq_XferContinue;
        err                                   = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_CHUNK_TIMEOUT_MS));
        if (err != ESP_OK) {
            break;
        }
        if (g_packet.packet.response.which_resp != badgelink_Response_download_chunk_tag) {
            err = ESP_FAIL;
            break;
        }
        badgelink_Chunk* chunk = &g_packet.packet.response.resp.download_chunk;
        if (chunk->position != pos || chunk->data.size == 0) {
            err = ESP_FAIL;
            break;
        }
        err = write_cb(ctx, pos, chunk->data.bytes, chunk->data.size);
        if (err != ESP_OK) {
            break;
        }
        running_crc = esp_crc32_le(running_crc, chunk->data.bytes, chunk->data.size);
        pos += chunk->data.size;
    }

    if (err == ESP_OK) {
        memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
        g_packet.packet.request.which_req     = badgelink_Request_xfer_ctrl_tag;
        g_packet.packet.request.req.xfer_ctrl = badgelink_XferReq_XferFinish;
        err                                   = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));
        if (err == ESP_OK && client_negotiated_version >= 2 &&
            g_packet.packet.response.which_resp == badgelink_Response_appfs_resp_tag) {
            expected_crc = g_packet.packet.response.resp.appfs_resp.val.crc32;
        }
    } else {
        xfer_abort_locked();
    }

    xSemaphoreGive(client_mutex);

    if (err != ESP_OK) {
        return err;
    }
    if (out_size) {
        *out_size = size;
    }
    return running_crc == expected_crc ? ESP_OK : ESP_ERR_INVALID_CRC;
}

// FS

esp_err_t radio_badgelink_protocol_client_fs_list(const char* path, badgelink_FsDirent* out_entries,
                                                  uint32_t max_entries, uint32_t* out_count) {
    if (path == NULL || out_entries == NULL || out_count == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    uint32_t received = 0;
    uint32_t offset   = 0;
    while (true) {
        badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
        memset(req, 0, sizeof(*req));
        req->type = badgelink_FsActionType_FsActionList;
        err       = copy_str(req->path, sizeof(req->path), path);
        if (err != ESP_OK) {
            break;
        }
        req->list_offset                  = offset;
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;

        err = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_CHUNK_TIMEOUT_MS));
        if (err != ESP_OK) {
            break;
        }
        if (g_packet.packet.response.which_resp != badgelink_Response_fs_resp_tag ||
            g_packet.packet.response.resp.fs_resp.which_val != badgelink_FsActionResp_list_tag) {
            err = ESP_FAIL;
            break;
        }

        badgelink_FsDirentList* list = &g_packet.packet.response.resp.fs_resp.val.list;
        for (uint32_t i = 0; i < list->list_count && received < max_entries; i++) {
            out_entries[received++] = list->list[i];
        }
        offset += list->list_count;
        if (list->list_count == 0 || offset >= list->total_size) {
            break;
        }
    }
    if (err == ESP_OK) {
        *out_count = received;
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_stat(const char* path, badgelink_FsStat* out_stat) {
    if (path == NULL || out_stat == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_FsActionType_FsActionStat;
    err       = copy_str(req->path, sizeof(req->path), path);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    if (err == ESP_OK) {
        if (g_packet.packet.response.which_resp != badgelink_Response_fs_resp_tag ||
            g_packet.packet.response.resp.fs_resp.which_val != badgelink_FsActionResp_stat_tag) {
            err = ESP_FAIL;
        } else {
            *out_stat = g_packet.packet.response.resp.fs_resp.val.stat;
        }
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_crc32(const char* path, uint32_t* out_crc32) {
    if (path == NULL || out_crc32 == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_FsActionType_FsActionCrc23;
    err       = copy_str(req->path, sizeof(req->path), path);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    if (err == ESP_OK) {
        if (g_packet.packet.response.which_resp != badgelink_Response_fs_resp_tag ||
            g_packet.packet.response.resp.fs_resp.which_val != badgelink_FsActionResp_crc32_tag) {
            err = ESP_FAIL;
        } else {
            *out_crc32 = g_packet.packet.response.resp.fs_resp.val.crc32;
        }
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_usage(badgelink_FsUsage* out_usage) {
    if (out_usage == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type                         = badgelink_FsActionType_FsActionGetUsage;
    g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
    err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    if (err == ESP_OK) {
        if (g_packet.packet.response.which_resp != badgelink_Response_fs_resp_tag ||
            g_packet.packet.response.resp.fs_resp.which_val != badgelink_FsActionResp_usage_tag) {
            err = ESP_FAIL;
        } else {
            *out_usage = g_packet.packet.response.resp.fs_resp.val.usage;
        }
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_delete(const char* path) {
    if (path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_FsActionType_FsActionDelete;
    err       = copy_str(req->path, sizeof(req->path), path);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_mkdir(const char* path) {
    if (path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_FsActionType_FsActionMkdir;
    err       = copy_str(req->path, sizeof(req->path), path);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_rmdir(const char* path) {
    if (path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_FsActionType_FsActionRmdir;
    err       = copy_str(req->path, sizeof(req->path), path);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_DEFAULT_TIMEOUT_MS));
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_copy(const char* src_path, const char* dest_path) {
    if (src_path == NULL || dest_path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_FsActionType_FsActionCopy;
    err       = copy_str(req->path, sizeof(req->path), src_path);
    if (err == ESP_OK) {
        err = copy_str(req->dest_path, sizeof(req->dest_path), dest_path);
    }
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_rename(const char* src_path, const char* dest_path) {
    if (src_path == NULL || dest_path == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);
    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_FsActionType_FsActionRename;
    err       = copy_str(req->path, sizeof(req->path), src_path);
    if (err == ESP_OK) {
        err = copy_str(req->dest_path, sizeof(req->dest_path), dest_path);
    }
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));
    }
    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_upload(const char* path, uint32_t size,
                                                    radio_badgelink_client_read_cb_t read_cb, void* ctx) {
    if (path == NULL || read_cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);

    uint32_t crc = compute_crc32(read_cb, ctx, size, &err);
    if (err != ESP_OK) {
        xSemaphoreGive(client_mutex);
        return err;
    }

    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_FsActionType_FsActionUpload;
    err       = copy_str(req->path, sizeof(req->path), path);
    if (err == ESP_OK) {
        req->crc32                        = crc;
        req->size                         = size;
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));
    }

    for (uint32_t pos = 0; err == ESP_OK && pos < size; pos += BADGELINK_CLIENT_CHUNK_MAX_SIZE) {
        uint32_t len = size - pos < BADGELINK_CLIENT_CHUNK_MAX_SIZE ? size - pos : BADGELINK_CLIENT_CHUNK_MAX_SIZE;
        err          = read_cb(ctx, pos, client_xfer_scratch, len);
        if (err == ESP_OK) {
            memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
            g_packet.packet.request.which_req                 = badgelink_Request_upload_chunk_tag;
            g_packet.packet.request.req.upload_chunk.position  = pos;
            g_packet.packet.request.req.upload_chunk.data.size = len;
            memcpy(g_packet.packet.request.req.upload_chunk.data.bytes, client_xfer_scratch, len);
            err = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_CHUNK_TIMEOUT_MS));
        }
    }

    if (err == ESP_OK) {
        memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
        g_packet.packet.request.which_req     = badgelink_Request_xfer_ctrl_tag;
        g_packet.packet.request.req.xfer_ctrl = badgelink_XferReq_XferFinish;
        err                                   = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));
    } else {
        xfer_abort_locked();
    }

    xSemaphoreGive(client_mutex);
    return err;
}

esp_err_t radio_badgelink_protocol_client_fs_download(const char* path, radio_badgelink_client_write_cb_t write_cb,
                                                      void* ctx, uint32_t* out_size) {
    if (path == NULL || write_cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_connected();
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(client_mutex, portMAX_DELAY);

    badgelink_FsActionReq* req = &g_packet.packet.request.req.fs_action;
    memset(req, 0, sizeof(*req));
    req->type = badgelink_FsActionType_FsActionDownload;
    err       = copy_str(req->path, sizeof(req->path), path);
    if (err == ESP_OK) {
        g_packet.packet.request.which_req = badgelink_Request_fs_action_tag;
        err                               = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));
    }
    if (err != ESP_OK) {
        xSemaphoreGive(client_mutex);
        return err;
    }
    if (g_packet.packet.response.which_resp != badgelink_Response_fs_resp_tag ||
        g_packet.packet.response.resp.fs_resp.which_val != badgelink_FsActionResp_crc32_tag) {
        xSemaphoreGive(client_mutex);
        return ESP_FAIL;
    }

    uint32_t size         = g_packet.packet.response.resp.fs_resp.size;
    uint32_t expected_crc = g_packet.packet.response.resp.fs_resp.val.crc32;
    uint32_t running_crc  = 0;
    uint32_t pos          = 0;

    while (err == ESP_OK && pos < size) {
        memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
        g_packet.packet.request.which_req     = badgelink_Request_xfer_ctrl_tag;
        g_packet.packet.request.req.xfer_ctrl = badgelink_XferReq_XferContinue;
        err                                   = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_CHUNK_TIMEOUT_MS));
        if (err != ESP_OK) {
            break;
        }
        if (g_packet.packet.response.which_resp != badgelink_Response_download_chunk_tag) {
            err = ESP_FAIL;
            break;
        }
        badgelink_Chunk* chunk = &g_packet.packet.response.resp.download_chunk;
        if (chunk->position != pos || chunk->data.size == 0) {
            err = ESP_FAIL;
            break;
        }
        err = write_cb(ctx, pos, chunk->data.bytes, chunk->data.size);
        if (err != ESP_OK) {
            break;
        }
        running_crc = esp_crc32_le(running_crc, chunk->data.bytes, chunk->data.size);
        pos += chunk->data.size;
    }

    if (err == ESP_OK) {
        memset(&g_packet.packet.request, 0, sizeof(g_packet.packet.request));
        g_packet.packet.request.which_req     = badgelink_Request_xfer_ctrl_tag;
        g_packet.packet.request.req.xfer_ctrl = badgelink_XferReq_XferFinish;
        err                                   = do_request_locked(pdMS_TO_TICKS(BADGELINK_CLIENT_XFER_TIMEOUT_MS));
        if (err == ESP_OK && client_negotiated_version >= 2 &&
            g_packet.packet.response.which_resp == badgelink_Response_fs_resp_tag) {
            expected_crc = g_packet.packet.response.resp.fs_resp.val.crc32;
        }
    } else {
        xfer_abort_locked();
    }

    xSemaphoreGive(client_mutex);

    if (err != ESP_OK) {
        return err;
    }
    if (out_size) {
        *out_size = size;
    }
    return running_crc == expected_crc ? ESP_OK : ESP_ERR_INVALID_CRC;
}

#else

esp_err_t radio_badgelink_protocol_client_init(void) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_connect(void) {
    return ESP_ERR_NOT_SUPPORTED;
}

uint32_t radio_badgelink_protocol_client_get_protocol_version(void) {
    return 0;
}

badgelink_StatusCode radio_badgelink_protocol_client_get_last_status(void) {
    return badgelink_StatusCode_StatusNotSupported;
}

esp_err_t radio_badgelink_protocol_client_start_app(const char* slug, const char* arg) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_set_usb_mode(badgelink_UsbMode mode) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_nvs_list(const char* namespace_filter, badgelink_NvsEntry* out_entries,
                                                   uint32_t max_entries, uint32_t* out_count) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_nvs_read(const char* namespace_name, const char* key,
                                                   badgelink_NvsValueType type, badgelink_NvsValue* out_value) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_nvs_write_numeric(const char* namespace_name, const char* key,
                                                            badgelink_NvsValueType type, uint64_t value) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_nvs_write_string(const char* namespace_name, const char* key,
                                                           const char* value) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_nvs_write_blob(const char* namespace_name, const char* key,
                                                         const void* data, size_t length) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_nvs_delete(const char* namespace_name, const char* key) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_appfs_list(badgelink_AppfsMetadata* out_entries, uint32_t max_entries,
                                                     uint32_t* out_count) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_appfs_stat(const char* slug, badgelink_AppfsMetadata* out_metadata) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_appfs_crc32(const char* slug, uint32_t* out_crc32) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_appfs_delete(const char* slug) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_appfs_usage(badgelink_FsUsage* out_usage) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_appfs_upload(const badgelink_AppfsMetadata* metadata, uint32_t size,
                                                       radio_badgelink_client_read_cb_t read_cb, void* ctx) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_appfs_download(const char* slug, radio_badgelink_client_write_cb_t write_cb,
                                                         void* ctx, uint32_t* out_size) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_list(const char* path, badgelink_FsDirent* out_entries,
                                                  uint32_t max_entries, uint32_t* out_count) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_stat(const char* path, badgelink_FsStat* out_stat) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_crc32(const char* path, uint32_t* out_crc32) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_usage(badgelink_FsUsage* out_usage) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_delete(const char* path) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_mkdir(const char* path) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_rmdir(const char* path) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_copy(const char* src_path, const char* dest_path) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_rename(const char* src_path, const char* dest_path) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_upload(const char* path, uint32_t size,
                                                    radio_badgelink_client_read_cb_t read_cb, void* ctx) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t radio_badgelink_protocol_client_fs_download(const char* path, radio_badgelink_client_write_cb_t write_cb,
                                                      void* ctx, uint32_t* out_size) {
    return ESP_ERR_NOT_SUPPORTED;
}

#endif
