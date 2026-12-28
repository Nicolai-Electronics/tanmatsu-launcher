// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF wear_levelling.h: only the handle type that bsp/storage.h uses
#pragma once

#include <stdint.h>

typedef int32_t wl_handle_t;

#define WL_INVALID_HANDLE -1
