#pragma once

#include <stdbool.h>
#include "pax_types.h"

// Custom color editor (THEMES.md, section 4): hue, saturation and lightness rows changed with Left/Right, a hex field
// (#RRGGBB), and a preview of the theme the color gives. accent: the color is the theme's accent (the preview uses it as
// the accent), otherwise its base color. Returns true and sets *color if the user chose "Use this color".
bool menu_color_editor(char const* title, bool accent, pax_col_t* color);
