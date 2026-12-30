#pragma once

#include "gui_style.h"
#include "pax_gfx.h"

// Fills a rectangle with the theme's background: its color, plus its pattern if it has one. The pattern is anchored
// to the screen, so items that are redrawn on their own line up with the rest.
void gui_background_fill(pax_buf_t* buffer, gui_theme_t const* theme, float x, float y, float w, float h);
