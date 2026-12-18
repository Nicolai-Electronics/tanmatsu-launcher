// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_vfs_fat.h
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "esp_vfs.h"

esp_err_t esp_vfs_fat_info(const char* base_path, uint64_t* out_total_bytes, uint64_t* out_free_bytes);
