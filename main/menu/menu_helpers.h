#pragma once

#include "gamepad_ui.h"
#include "gui_element_icontext.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "pax_types.h"
#include "pax_gui.h"
#include "screen_run.h"

#if defined(GAMEPAD_UI)
#define MENU_FOOTER_BACK       ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_B " Back"}}), 1
#define MENU_FOOTER_NAV_SELECT ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_A " Select"}}), 1
#elif defined(CONFIG_BSP_TARGET_CDC_BADGE)
// Keypad: NO is escape, YES is return, 2 and 8 are up and down
#define MENU_FOOTER_BACK       ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "Back"}}), 1
#define MENU_FOOTER_NAV_SELECT ((gui_element_icontext_t[]){{NULL, "2/8 Move  YES Select"}}), 1
#else
#define MENU_FOOTER_BACK       ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}}), 2
#define MENU_FOOTER_NAV_SELECT ((gui_element_icontext_t[]){{NULL, "↑ / ↓ | ⏎ Select"}}), 1
#endif
#define MENU_FOOTER_BACK_ONLY MENU_FOOTER_BACK

// Calculate the standard menu content area from theme and buffer
pax_vec2_t menu_calc_position(pax_buf_t* buffer, gui_theme_t* theme);

// Callback for when a menu item is selected (RETURN/A pressed).
// Return true to exit the menu loop, false to continue.
typedef bool (*menu_action_cb_t)(void* action_arg, void* user_ctx);

// Run a standard list menu event loop.
// Renders header/footer, handles UP/DOWN/BACK/ENTER navigation.
// Calls action_cb when an item is selected.
// Also handles HOME key as back if home_is_back is true.
void menu_run_list(menu_t* menu, gui_element_icontext_t* header, size_t header_count,
                   gui_element_icontext_t* footer_left, size_t footer_left_count, gui_element_icontext_t* footer_right,
                   size_t footer_right_count, menu_action_cb_t action_cb, void* user_ctx, bool home_is_back);

// Run a standard grid menu event loop (a grid of tiles instead of a list). A list on targets with
// CONFIG_LAUNCHER_MENU_AS_LIST, where the tiles don't fit.
void menu_run_grid(menu_t* menu, gui_element_icontext_t* header, size_t header_count,
                   gui_element_icontext_t* footer_left, size_t footer_left_count, gui_element_icontext_t* footer_right,
                   size_t footer_right_count, menu_action_cb_t action_cb, void* user_ctx, bool home_is_back);

// Shows a text screen (a gui_text element, see gui_elements.h) until Back. on_refresh (optional) runs every
// MENU_INPUT_REFRESH_TIMEOUT, e.g. to fill in live values; the element is deleted afterwards.
void menu_run_text(pgui_elem_t* text, gui_element_icontext_t* header, size_t header_count,
                   gui_element_icontext_t* footer_left, size_t footer_left_count, gui_element_icontext_t* footer_right,
                   size_t footer_right_count, void (*on_refresh)(gui_screen_t* screen));
