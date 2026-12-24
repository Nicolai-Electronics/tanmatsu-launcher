// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF driver/gpio.h
#pragma once

#include "esp_err.h"

typedef int gpio_num_t;

#define GPIO_NUM_NC (-1)
