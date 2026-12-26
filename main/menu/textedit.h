#pragma once

#include "gui_style.h"
#include "pax_types.h"

// The on-screen keyboard: edits text (a buffer of size bytes); *out_accepted tells whether the user accepted
void menu_textedit(pax_buf_t* buffer, gui_theme_t* theme, const char* title, char* text, size_t size,
                   bool* out_accepted);
