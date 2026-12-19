// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF soc/soc_caps.h: capabilities follow the simulated target's SoC.
#pragma once

#include "sdkconfig.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)
#define SOC_ECDSA_SUPPORTED 1
#endif
