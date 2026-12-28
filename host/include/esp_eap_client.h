// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_eap_client.h (types only).
#pragma once

typedef enum {
    ESP_EAP_TTLS_PHASE2_EAP,
    ESP_EAP_TTLS_PHASE2_MSCHAPV2,
    ESP_EAP_TTLS_PHASE2_MSCHAP,
    ESP_EAP_TTLS_PHASE2_PAP,
    ESP_EAP_TTLS_PHASE2_CHAP,
} esp_eap_ttls_phase2_types;
