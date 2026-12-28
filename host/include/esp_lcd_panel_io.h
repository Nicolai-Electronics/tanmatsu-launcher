// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_lcd_panel_io.h
#pragma once

#include <stddef.h>
#include "esp_err.h"
#include "esp_lcd_types.h"

#define LCD_CMD_TEOFF 0x34
#define LCD_CMD_TEON  0x35

esp_err_t esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int lcd_cmd, const void* param, size_t param_size);
