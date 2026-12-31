#pragma once

// The colors the user can pick for a theme (see THEMES.md, section 2)

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "pax_types.h"

// "No color chosen": the base or accent is automatic. Fully transparent, so it is never a real choice.
#define THEME_COLOR_NONE 0x00000000

// Base colors (also offered as accents)
#define THEME_COLOR_BLACK  0xFF340132  // The "Light" theme's foreground: black and white devices
#define THEME_COLOR_RED    0xFFC62828
#define THEME_COLOR_GREEN  0xFF2E7D32
#define THEME_COLOR_BLUE   0xFF283593
#define THEME_COLOR_PURPLE 0xFF6A1B9A
#define THEME_COLOR_YELLOW 0xFFFFEB3B
#define THEME_COLOR_ORANGE 0xFFEF6C00

// Accent only
#define THEME_COLOR_GOLD 0xFFD4A537

// The Commodore colors, offered as base and accent on Commodore devices only. The Commodore default is the blue as
// accent on a black base.
#define THEME_COLOR_COMMODORE_BLUE 0xFF081FB8
#define THEME_COLOR_COMMODORE_RED  0xFFCD1C33

typedef struct {
    char const* name;
    pax_col_t   color;
} theme_preset_t;

// The base color presets, in picker order
extern theme_preset_t const theme_base_presets[];
extern size_t const         theme_base_preset_count;

// The accent presets, in picker order: the base presets plus gold
extern theme_preset_t const theme_accent_presets[];
extern size_t const         theme_accent_preset_count;

// The preset's name, or NULL if the color is not a preset
char const* theme_preset_name(pax_col_t color);

// The default base and accent color for a device identity color (device_variant_color_t), see THEMES.md section 2.
// out_accent is THEME_COLOR_NONE for the default accent.
void theme_default_from_identity(uint8_t identity_color, pax_col_t* out_base, pax_col_t* out_accent);

// Dark mode as default for a device identity color: on, except for the orange cyberdeck variant
bool theme_default_dark_from_identity(uint8_t identity_color);

// The default background pattern (GUI_BACKGROUND_*) for a device identity color: hexagons for a known color other
// than the cyberdeck variants, plain for none, custom and unknown colors and the cyberdeck variants
uint8_t theme_default_background_from_identity(uint8_t identity_color);
