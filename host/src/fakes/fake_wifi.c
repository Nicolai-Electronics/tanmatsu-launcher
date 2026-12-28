// SPDX-License-Identifier: MIT
// Wi-Fi on the host: the radio is up, not connected, and a scan finds a few fixed networks.

#include <string.h>
#include "esp_netif.h"
#include "esp_wifi.h"
#include "host.h"
#include "wifi_connection.h"

esp_event_base_t const WIFI_EVENT = "WIFI_EVENT";

static wifi_mode_t mode    = WIFI_MODE_STA;
static bool        started = false;

static const wifi_ap_record_t scan_results[] = {
    {.bssid    = {0x02, 0x00, 0x00, 0x00, 0x01, 0x01},
     .ssid     = "Example network",
     .primary  = 1,
     .rssi     = -45,
     .authmode = WIFI_AUTH_WPA2_PSK,
     .phy_11b  = 1,
     .phy_11g  = 1,
     .phy_11n  = 1},
    {.bssid    = {0x02, 0x00, 0x00, 0x00, 0x01, 0x02},
     .ssid     = "Open network",
     .primary  = 6,
     .rssi     = -67,
     .authmode = WIFI_AUTH_OPEN,
     .phy_11g  = 1,
     .phy_11n  = 1},
    {.bssid    = {0x02, 0x00, 0x00, 0x00, 0x01, 0x03},
     .ssid     = "Enterprise network",
     .primary  = 11,
     .rssi     = -80,
     .authmode = WIFI_AUTH_WPA2_ENTERPRISE,
     .phy_11n  = 1,
     .phy_11ax = 1},
};

#define SCAN_RESULT_COUNT (sizeof(scan_results) / sizeof(scan_results[0]))

esp_err_t esp_wifi_start(void) {
    started = true;
    return ESP_OK;
}

esp_err_t esp_wifi_stop(void) {
    started = false;
    return ESP_OK;
}

esp_err_t esp_wifi_get_mode(wifi_mode_t* out_mode) {
    *out_mode = mode;
    return ESP_OK;
}

esp_err_t esp_wifi_set_mode(wifi_mode_t new_mode) {
    mode = new_mode;
    return ESP_OK;
}

esp_err_t esp_wifi_set_config(wifi_interface_t interface, wifi_config_t* conf) {
    (void)interface;
    (void)conf;
    return ESP_OK;
}

esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t* ap_info) {
    if (!host_network_connected()) {
        return ESP_ERR_WIFI_BASE + 4;  // ESP_ERR_WIFI_NOT_CONNECT
    }
    *ap_info = scan_results[0];  // "network on": connected to the first network a scan finds
    return ESP_OK;
}

esp_err_t esp_wifi_scan_start(const wifi_scan_config_t* config, bool block) {
    (void)config;
    (void)block;
    return ESP_OK;
}

esp_err_t esp_wifi_scan_get_ap_num(uint16_t* number) {
    *number = SCAN_RESULT_COUNT;
    return ESP_OK;
}

esp_err_t esp_wifi_scan_get_ap_records(uint16_t* number, wifi_ap_record_t* ap_records) {
    uint16_t count = *number < SCAN_RESULT_COUNT ? *number : SCAN_RESULT_COUNT;
    memcpy(ap_records, scan_results, count * sizeof(wifi_ap_record_t));
    *number = count;
    return ESP_OK;
}

esp_err_t esp_netif_get_ip_info(esp_netif_t* esp_netif, esp_netif_ip_info_t* ip_info) {
    (void)esp_netif;
    memset(ip_info, 0, sizeof(*ip_info));
    return ESP_OK;
}

int esp_netif_get_all_ip6(esp_netif_t* esp_netif, esp_ip6_addr_t if_ip6[]) {
    (void)esp_netif;
    (void)if_ip6;
    return 0;
}

esp_ip6_addr_type_t esp_netif_ip6_get_addr_type(esp_ip6_addr_t* ip6_addr) {
    (void)ip6_addr;
    return ESP_IP6_ADDR_IS_UNKNOWN;
}

// wifi-manager: wifi_connection.c (wifi_settings.c is the real one)

esp_err_t wifi_connection_init_stack(void) {
    return ESP_OK;
}

esp_err_t wifi_connection_connect(uint16_t index, uint8_t max_retries) {
    (void)index;
    (void)max_retries;
    return ESP_FAIL;
}

void wifi_connection_disconnect(void) {
}

bool wifi_connection_await(uint64_t max_delay_millis) {
    (void)max_delay_millis;
    return false;
}

bool wifi_connection_is_connected(void) {
    return host_network_connected();
}

esp_netif_ip_info_t* wifi_get_ip_info(void) {
    static esp_netif_ip_info_t ip_info = {0};
    return &ip_info;
}

esp_netif_t* wifi_get_netif(void) {
    return NULL;
}

esp_err_t wifi_connect_try_all(void) {
    return host_network_connected() ? ESP_OK : ESP_FAIL;
}

// Defined in main.c on the device

bool wifi_stack_get_initialized(void) {
    return true;
}

bool wifi_stack_get_task_done(void) {
    return true;
}

bool wifi_stack_get_version_mismatch(void) {
    return false;
}
