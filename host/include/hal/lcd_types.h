// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF hal/lcd_types.h
#pragma once

typedef enum {
    LCD_RGB_ELEMENT_ORDER_RGB = 0,
    LCD_RGB_ELEMENT_ORDER_BGR,
} lcd_rgb_element_order_t;

typedef enum {
    LCD_RGB_DATA_ENDIAN_BIG = 0,
    LCD_RGB_DATA_ENDIAN_LITTLE,
} lcd_rgb_data_endian_t;

typedef enum {
    LCD_COLOR_FMT_RGB565 = 1,
    LCD_COLOR_FMT_RGB666,
    LCD_COLOR_FMT_RGB888,
    LCD_COLOR_FMT_YUV422,
} lcd_color_format_t;
