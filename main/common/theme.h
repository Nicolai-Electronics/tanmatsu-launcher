#pragma once

#include "gui_style.h"
#include "pax_types.h"
#include "theme_derive.h"

// Builds the theme from the settings (base color, accent, light or dark; see THEMES.md)
void         theme_initialize(void);
gui_theme_t* get_theme(void);

// The colors used when the user has chosen none: from the device identity on Tanmatsu, blue with an orange accent
// on Hackaday 2025, black with a purple accent on MCH2022, black elsewhere.
// out_accent is THEME_COLOR_NONE for the default accent.
void theme_get_automatic_colors(pax_col_t* out_base, pax_col_t* out_accent);

// Dark mode when the user has chosen none: on for Tanmatsu (except the orange cyberdeck variant), MCH2022 and
// Hackaday 2025, off elsewhere
bool theme_get_automatic_dark(void);

// The derivation inputs from the settings, with automatic colors resolved
void theme_get_input(theme_input_t* out);

// The background pattern (GUI_BACKGROUND_*); apply with theme_initialize(). When none has been chosen: hexagons on
// Tanmatsu with a known case color other than cyberdeck, on Hackaday 2025 and on MCH2022, plain elsewhere.
uint8_t theme_get_background(void);
void    theme_set_background(uint8_t pattern);
