// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_random.h (implemented in fakes/fake_system.c).
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint32_t esp_random(void);

#ifdef __cplusplus
}
#endif
