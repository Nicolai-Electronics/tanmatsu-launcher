// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_lcd_mipi_dsi.h
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "esp_lcd_types.h"

esp_err_t esp_lcd_dpi_panel_get_frame_buffer(esp_lcd_panel_handle_t panel, uint32_t fb_num, void** fb0, ...);
