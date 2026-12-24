// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_wifi_types_generic.h (only the types the launcher uses).
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    WIFI_MODE_NULL = 0,
    WIFI_MODE_STA,
    WIFI_MODE_AP,
    WIFI_MODE_APSTA,
    WIFI_MODE_NAN,
    WIFI_MODE_MAX,
} wifi_mode_t;

typedef enum {
    WIFI_IF_STA = 0,
    WIFI_IF_AP  = 1,
} wifi_interface_t;

typedef enum {
    WIFI_AUTH_OPEN = 0,
    WIFI_AUTH_WEP,
    WIFI_AUTH_WPA_PSK,
    WIFI_AUTH_WPA2_PSK,
    WIFI_AUTH_WPA_WPA2_PSK,
    WIFI_AUTH_ENTERPRISE,
    WIFI_AUTH_WPA2_ENTERPRISE = WIFI_AUTH_ENTERPRISE,
    WIFI_AUTH_WPA3_PSK,
    WIFI_AUTH_WPA2_WPA3_PSK,
    WIFI_AUTH_WAPI_PSK,
    WIFI_AUTH_OWE,
    WIFI_AUTH_WPA3_ENT_192,
    WIFI_AUTH_WPA3_EXT_PSK,
    WIFI_AUTH_WPA3_EXT_PSK_MIXED_MODE,
    WIFI_AUTH_DPP,
    WIFI_AUTH_WPA3_ENTERPRISE,
    WIFI_AUTH_WPA2_WPA3_ENTERPRISE,
    WIFI_AUTH_MAX,
} wifi_auth_mode_t;

typedef enum {
    WIFI_SCAN_TYPE_ACTIVE = 0,
    WIFI_SCAN_TYPE_PASSIVE,
} wifi_scan_type_t;

typedef struct {
    uint32_t min;
    uint32_t max;
} wifi_active_scan_time_t;

typedef struct {
    wifi_active_scan_time_t active;
    uint32_t                passive;
} wifi_scan_time_t;

typedef struct {
    uint8_t*         ssid;
    uint8_t*         bssid;
    uint8_t          channel;
    bool             show_hidden;
    wifi_scan_type_t scan_type;
    wifi_scan_time_t scan_time;
    uint8_t          home_chan_dwell_time;
} wifi_scan_config_t;

typedef struct {
    uint8_t          bssid[6];
    uint8_t          ssid[33];
    uint8_t          primary;
    int              second;
    int8_t           rssi;
    wifi_auth_mode_t authmode;
    int              pairwise_cipher;
    int              group_cipher;
    int              ant;
    uint32_t         phy_11b  : 1;
    uint32_t         phy_11g  : 1;
    uint32_t         phy_11n  : 1;
    uint32_t         phy_lr   : 1;
    uint32_t         phy_11a  : 1;
    uint32_t         phy_11ac : 1;
    uint32_t         phy_11ax : 1;
    uint32_t         wps      : 1;
    uint32_t         ftm_responder : 1;
    uint32_t         ftm_initiator : 1;
    uint32_t         reserved : 22;
} wifi_ap_record_t;

typedef struct {
    uint8_t ssid[32];
    uint8_t password[64];
} wifi_sta_config_t;

typedef union {
    wifi_sta_config_t sta;
} wifi_config_t;

