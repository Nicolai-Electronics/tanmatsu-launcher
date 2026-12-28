// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_err.h
#pragma once

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int esp_err_t;

#define ESP_OK                     0
#define ESP_FAIL                   -1
#define ESP_ERR_NO_MEM             0x101
#define ESP_ERR_INVALID_ARG        0x102
#define ESP_ERR_INVALID_STATE      0x103
#define ESP_ERR_INVALID_SIZE       0x104
#define ESP_ERR_NOT_FOUND          0x105
#define ESP_ERR_NOT_SUPPORTED      0x106
#define ESP_ERR_TIMEOUT            0x107
#define ESP_ERR_INVALID_RESPONSE   0x108
#define ESP_ERR_INVALID_CRC        0x109
#define ESP_ERR_INVALID_VERSION    0x10A
#define ESP_ERR_INVALID_MAC        0x10B
#define ESP_ERR_NOT_FINISHED       0x10C
#define ESP_ERR_NOT_ALLOWED        0x10D
#define ESP_ERR_WIFI_BASE          0x3000
#define ESP_ERR_MESH_BASE          0x4000
#define ESP_ERR_FLASH_BASE         0x6000
#define ESP_ERR_HW_CRYPTO_BASE     0xc000
#define ESP_ERR_MEMPROT_BASE       0xd000

const char* esp_err_to_name(esp_err_t code);

#define ESP_ERROR_CHECK(x)                                                                              \
    do {                                                                                                \
        esp_err_t err_rc_ = (x);                                                                        \
        if (err_rc_ != ESP_OK) {                                                                        \
            fprintf(stderr, "ESP_ERROR_CHECK failed: %s (%d) at %s:%d\n", esp_err_to_name(err_rc_),     \
                    err_rc_, __FILE__, __LINE__);                                                       \
            abort();                                                                                    \
        }                                                                                               \
    } while (0)

#define ESP_ERROR_CHECK_WITHOUT_ABORT(x) ({ (x); })

#ifdef __cplusplus
}
#endif
