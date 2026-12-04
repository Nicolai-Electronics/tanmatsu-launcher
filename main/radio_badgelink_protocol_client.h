#pragma once

#include <stddef.h>
#include <stdint.h>
#include "badgelink.pb.h"
#include "esp_err.h"

// Called to supply the next chunk of data to be uploaded. Must fill exactly
// `length` bytes starting at `position` into `out_buf`.
typedef esp_err_t (*radio_badgelink_client_read_cb_t)(void* ctx, uint32_t position, void* out_buf, uint32_t length);
// Called with each chunk of data received while downloading.
typedef esp_err_t (*radio_badgelink_client_write_cb_t)(void* ctx, uint32_t position, const void* data,
                                                       uint32_t length);

// Lifecycle

esp_err_t radio_badgelink_protocol_client_init(void);
// Performs the sync handshake and protocol version negotiation with the radio's
// BadgeLink server. Called automatically on first use; exposed to force a
// reconnect (e.g. after the radio has been reset).
esp_err_t radio_badgelink_protocol_client_connect(void);
uint32_t  radio_badgelink_protocol_client_get_protocol_version(void);
// Raw BadgeLink status code of the last completed transaction.
badgelink_StatusCode radio_badgelink_protocol_client_get_last_status(void);

// Misc

esp_err_t radio_badgelink_protocol_client_start_app(const char* slug, const char* arg);
esp_err_t radio_badgelink_protocol_client_set_usb_mode(badgelink_UsbMode mode);

// NVS

esp_err_t radio_badgelink_protocol_client_nvs_list(const char* namespace_filter, badgelink_NvsEntry* out_entries,
                                                   uint32_t max_entries, uint32_t* out_count);
esp_err_t radio_badgelink_protocol_client_nvs_read(const char* namespace_name, const char* key,
                                                   badgelink_NvsValueType type, badgelink_NvsValue* out_value);
esp_err_t radio_badgelink_protocol_client_nvs_write_numeric(const char* namespace_name, const char* key,
                                                            badgelink_NvsValueType type, uint64_t value);
esp_err_t radio_badgelink_protocol_client_nvs_write_string(const char* namespace_name, const char* key,
                                                           const char* value);
esp_err_t radio_badgelink_protocol_client_nvs_write_blob(const char* namespace_name, const char* key,
                                                         const void* data, size_t length);
esp_err_t radio_badgelink_protocol_client_nvs_delete(const char* namespace_name, const char* key);

// AppFS

esp_err_t radio_badgelink_protocol_client_appfs_list(badgelink_AppfsMetadata* out_entries, uint32_t max_entries,
                                                     uint32_t* out_count);
esp_err_t radio_badgelink_protocol_client_appfs_stat(const char* slug, badgelink_AppfsMetadata* out_metadata);
esp_err_t radio_badgelink_protocol_client_appfs_crc32(const char* slug, uint32_t* out_crc32);
esp_err_t radio_badgelink_protocol_client_appfs_delete(const char* slug);
esp_err_t radio_badgelink_protocol_client_appfs_usage(badgelink_FsUsage* out_usage);
esp_err_t radio_badgelink_protocol_client_appfs_upload(const badgelink_AppfsMetadata* metadata, uint32_t size,
                                                       radio_badgelink_client_read_cb_t read_cb, void* ctx);
esp_err_t radio_badgelink_protocol_client_appfs_download(const char* slug, radio_badgelink_client_write_cb_t write_cb,
                                                         void* ctx, uint32_t* out_size);

// FS

esp_err_t radio_badgelink_protocol_client_fs_list(const char* path, badgelink_FsDirent* out_entries,
                                                  uint32_t max_entries, uint32_t* out_count);
esp_err_t radio_badgelink_protocol_client_fs_stat(const char* path, badgelink_FsStat* out_stat);
esp_err_t radio_badgelink_protocol_client_fs_crc32(const char* path, uint32_t* out_crc32);
esp_err_t radio_badgelink_protocol_client_fs_usage(badgelink_FsUsage* out_usage);
esp_err_t radio_badgelink_protocol_client_fs_delete(const char* path);
esp_err_t radio_badgelink_protocol_client_fs_mkdir(const char* path);
esp_err_t radio_badgelink_protocol_client_fs_rmdir(const char* path);
esp_err_t radio_badgelink_protocol_client_fs_copy(const char* src_path, const char* dest_path);
esp_err_t radio_badgelink_protocol_client_fs_rename(const char* src_path, const char* dest_path);
esp_err_t radio_badgelink_protocol_client_fs_upload(const char* path, uint32_t size,
                                                    radio_badgelink_client_read_cb_t read_cb, void* ctx);
esp_err_t radio_badgelink_protocol_client_fs_download(const char* path, radio_badgelink_client_write_cb_t write_cb,
                                                      void* ctx, uint32_t* out_size);
