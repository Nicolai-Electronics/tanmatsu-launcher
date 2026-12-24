// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF nvs_flash.h
#pragma once

#include "esp_err.h"
#include "nvs.h"

esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);
