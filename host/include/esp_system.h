// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_system.h
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

void     esp_restart(void) __attribute__((noreturn));
uint32_t esp_get_free_heap_size(void);
uint32_t esp_get_minimum_free_heap_size(void);

#ifdef __cplusplus
}
#endif
