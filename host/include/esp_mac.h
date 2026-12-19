// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_mac.h (implemented in fakes/fake_system.c).
#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef enum {
    ESP_MAC_WIFI_STA,
    ESP_MAC_WIFI_SOFTAP,
    ESP_MAC_BT,
    ESP_MAC_ETH,
    ESP_MAC_IEEE802154,
    ESP_MAC_BASE,
    ESP_MAC_EFUSE_FACTORY,
    ESP_MAC_EFUSE_CUSTOM,
    ESP_MAC_EFUSE_EXT,
} esp_mac_type_t;

#define MACSTR         "%02x:%02x:%02x:%02x:%02x:%02x"
#define MAC2STR(a)     (a)[0], (a)[1], (a)[2], (a)[3], (a)[4], (a)[5]

esp_err_t esp_read_mac(uint8_t* mac, esp_mac_type_t type);
