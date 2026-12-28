// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_netif types (implemented in fakes/fake_wifi.c).
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "sdkconfig.h"

#define LWIP_IPV6_NUM_ADDRESSES CONFIG_LWIP_IPV6_NUM_ADDRESSES

typedef struct esp_netif_obj esp_netif_t;

typedef struct {
    uint32_t addr;
} esp_ip4_addr_t;

typedef struct {
    uint32_t addr[4];
    uint8_t  zone;
} esp_ip6_addr_t;

typedef struct {
    esp_ip4_addr_t ip;
    esp_ip4_addr_t netmask;
    esp_ip4_addr_t gw;
} esp_netif_ip_info_t;

typedef enum {
    ESP_IP6_ADDR_IS_UNKNOWN,
    ESP_IP6_ADDR_IS_GLOBAL,
    ESP_IP6_ADDR_IS_LINK_LOCAL,
    ESP_IP6_ADDR_IS_SITE_LOCAL,
    ESP_IP6_ADDR_IS_UNIQUE_LOCAL,
    ESP_IP6_ADDR_IS_IPV4_MAPPED_IPV6,
} esp_ip6_addr_type_t;

#define esp_netif_ip4_makeu32(a, b, c, d) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))
#define esp_ip4_addr_get_byte(ipaddr, idx) (((const uint8_t*)(&(ipaddr)->addr))[idx])
#define esp_ip4_addr1(ipaddr)              esp_ip4_addr_get_byte(ipaddr, 0)
#define esp_ip4_addr2(ipaddr)              esp_ip4_addr_get_byte(ipaddr, 1)
#define esp_ip4_addr3(ipaddr)              esp_ip4_addr_get_byte(ipaddr, 2)
#define esp_ip4_addr4(ipaddr)              esp_ip4_addr_get_byte(ipaddr, 3)
#define IP2STR(ipaddr)                                                                                    \
    esp_ip4_addr1(ipaddr), esp_ip4_addr2(ipaddr), esp_ip4_addr3(ipaddr), esp_ip4_addr4(ipaddr)
#define IPSTR "%d.%d.%d.%d"

#define IPV62STR(ipaddr)                                                                                  \
    ((uint16_t)((ipaddr).addr[0] & 0xffff)), ((uint16_t)((ipaddr).addr[0] >> 16)),                     \
        ((uint16_t)((ipaddr).addr[1] & 0xffff)), ((uint16_t)((ipaddr).addr[1] >> 16)),                  \
        ((uint16_t)((ipaddr).addr[2] & 0xffff)), ((uint16_t)((ipaddr).addr[2] >> 16)),                  \
        ((uint16_t)((ipaddr).addr[3] & 0xffff)), ((uint16_t)((ipaddr).addr[3] >> 16))
#define IPV6STR "%04x:%04x:%04x:%04x:%04x:%04x:%04x:%04x"

esp_err_t           esp_netif_get_ip_info(esp_netif_t* esp_netif, esp_netif_ip_info_t* ip_info);
int                 esp_netif_get_all_ip6(esp_netif_t* esp_netif, esp_ip6_addr_t if_ip6[]);
esp_ip6_addr_type_t esp_netif_ip6_get_addr_type(esp_ip6_addr_t* ip6_addr);
