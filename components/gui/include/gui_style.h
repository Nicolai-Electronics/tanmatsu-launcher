#pragma once

#include <stdbool.h>
#include "pax_types.h"

typedef struct {
    pax_col_t color_foreground;           // Foreground color for borders and text
    pax_col_t color_background;           // Background color for the entire screen
    pax_col_t color_active_foreground;    // Foreground color for focus elements
    pax_col_t color_active_background;    // Background color for focus elements
    pax_col_t color_highlight_primary;    // Color for highlighted text and borders (primary)
    pax_col_t color_highlight_secondary;  // Color for highlighted text and borders (secondary)
    pax_col_t color_highlight_tertiary;   // Color for highlighted text and borders (tertiary)
} gui_palette_t;

typedef struct {
    // Size
    int height;

    // Marigns
    int vertical_margin;
    int horizontal_margin;

    // Padding
    int vertical_padding;
    int horizontal_padding;

    // Text properties
    int               text_height;
    const pax_font_t* text_font;

    // List properties
    int list_entry_height;

    // Grid properties
    int grid_horizontal_count;
    int grid_vertical_count;

    // Colors
    gui_palette_t palette;
} gui_element_style_t;

typedef struct {
    // Marigns
    int vertical_margin;
    int horizontal_margin;

    // Padding
    int vertical_padding;
    int horizontal_padding;

    // Height
    int height;

    // Colors
    gui_palette_t palette;
} gui_progressbar_style_t;

typedef struct {
    bool visible;
    int  width;
} gui_scrollbar_style_t;

typedef struct {
    gui_palette_t           palette;  // General color palette
    gui_element_style_t     footer;
    gui_element_style_t     header;
    gui_element_style_t     menu;
    gui_scrollbar_style_t   scrollbar;
    gui_progressbar_style_t progressbar;
    gui_element_style_t     chat;
    bool                    show_clock;
    uint8_t                 background_pattern;  // GUI_BACKGROUND_*
} gui_theme_t;

#define GUI_BACKGROUND_PLAIN     0
#define GUI_BACKGROUND_HEXAGONS  1
#define GUI_BACKGROUND_CYBERDECK 2
#define GUI_BACKGROUND_COUNT     3
