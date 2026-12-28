#pragma once

// Derives a full theme palette from a base color, light or dark, and an optional accent (see THEMES.md, section 3)

#include <stdbool.h>
#include "gui_style.h"
#include "pax_types.h"

typedef struct {
    pax_col_t base;    // Base color (ARGB, alpha ignored)
    pax_col_t accent;  // Accent color, or THEME_COLOR_NONE for the default accent
    bool      dark;    // Dark mode
} theme_input_t;

typedef struct {
    float h;  // Hue, 0 to 360
    float s;  // Saturation, 0 to 1
    float l;  // Lightness, 0 to 1
} hsl_t;

hsl_t     theme_to_hsl(pax_col_t color);
pax_col_t theme_from_hsl(hsl_t hsl);  // Opaque

void theme_derive(theme_input_t const* in, gui_palette_t* out);

// WCAG contrast ratio of two colors (1 to 21), for the tests
float theme_contrast(pax_col_t a, pax_col_t b);
