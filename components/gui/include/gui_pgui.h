#pragma once

// Glue between the launcher GUI and pax-gui (pgui): theme and input conversion.

#include <stddef.h>
#include "bsp/input.h"
#include "gui_style.h"
#include "pax_gui.h"

// Builds a pgui theme from a launcher theme. Every color is copied from the launcher palette without blending, so
// palette framebuffers (kami's 2-bit palette: indices 0-2) receive only valid indices. Rebuild it after the user
// changes the theme.
void gui_pgui_theme_from(gui_theme_t const* theme, pgui_theme_t* out);

// Converts a BSP input event into pgui events. Returns how many were written to `out` (0, 1 or 2).
// - Navigation keys: arrows, Tab (NEXT), Home/End/Page Up/Page Down, Return/A/joystick press (ACCEPT), Esc/B (BACK).
//   Backspace becomes the character '\b' (Shift+Backspace: 0x7F, delete after the cursor).
// - Characters (INPUT_EVENT_TYPE_KEYBOARD): printable ASCII, as a press followed by a release (the BSP only sends a
//   press). Control characters are dropped: the keys that produce them (Backspace, Tab, Return) also send a navigation
//   event, which is used instead.
// - Dropped: Space navigation events (the character ' ' is used), F-keys, Menu/Start/Select, Super, volume and other
//   screen-level keys, which the screen loop handles; scancode and action events.
size_t gui_pgui_event_from_bsp(bsp_input_event_t const* event, pgui_event_t out[2]);

// Converts BSP modifier flags to pgui modifier flags.
uint32_t gui_pgui_modkeys_from_bsp(uint32_t bsp_modifiers);
