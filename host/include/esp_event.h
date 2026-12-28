// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_event.h
#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef const char* esp_event_base_t;
typedef void (*esp_event_handler_t)(void* arg, esp_event_base_t base, int32_t id, void* data);

#define ESP_EVENT_ANY_ID (-1)

esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id, esp_event_handler_t handler, void* arg);
esp_err_t esp_event_handler_unregister(esp_event_base_t base, int32_t id, esp_event_handler_t handler);
