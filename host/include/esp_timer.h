// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_timer.h: time comes from the host's virtual clock (see compat/host_time.c).
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int64_t esp_timer_get_time(void);

#ifdef __cplusplus
}
#endif
