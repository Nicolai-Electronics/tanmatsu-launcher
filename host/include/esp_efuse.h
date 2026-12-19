// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_efuse.h: fields are looked up by name in a fixed, fake identity (fakes/fake_efuse.c).
#pragma once

#include <stddef.h>
#include "esp_err.h"

typedef struct {
    const char* name;
} esp_efuse_desc_t;

esp_err_t esp_efuse_read_field_blob(const esp_efuse_desc_t* field[], void* dst, size_t dst_size_bits);
