#pragma once

// pgui element types with the launcher's menu look. They replaced the old menu renderer (menu_render() and
// menu_render_grid()) and draw exactly what it drew.
//
// - gui_list: a vertical list of rows. Up/Down move the selection with wrap-around, the list scrolls to keep it
//   visible and shows the 4 px scrollbar when the rows don't fit.
// - gui_grid: a grid of tiles, theme->menu.grid_horizontal_count x grid_vertical_count cells. Left/Right move by one,
//   Up/Down by one row (both with wrap-around).
// - gui_list_item: a row: icon, label, and either a value (label/value halves) or right-aligned text.
// - gui_tile: a grid cell: icon above a centered label.
//
// Accept (Return / A / joystick press) on a list or grid runs the selected item's callback (pgui_set_callback()), or
// else the container's own callback; use pgui_get_selection() on the container to see which item. Other keys are left
// to the screen.
//
// Containers are pgui containers: add items with pgui_child_append(). They draw no background or border of their own;
// the area they don't cover keeps what the screen drew there, as in the old code. Item strings are copied.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "gui_menu.h"
#include "gui_style.h"
#include "pax_gui.h"
#include "pax_types.h"

// The launcher theme to draw with. Set before drawing or handling events (gui_screen_run() does this).
void               gui_elements_set_theme(gui_theme_t const* theme);
gui_theme_t const* gui_elements_get_theme(void);

// gui_text_field: a list row with a label and an editable text value (drawn like a value row). With in-place editing
// (gui_text_field_set_inline(true), the default: a physical or USB keyboard) the field is edited whenever it's selected:
// typing, Left/Right, Backspace; Return or moving to another row commits (on_commit gets the text), Esc undoes the
// changes since the last commit. Without it, Accept opens the editor hook (the on-screen keyboard) and commits its
// result. max_len is in bytes, without the terminator.
typedef void (*gui_text_field_commit_t)(pgui_elem_t* field, char const* text);
// Shows an editor for text (a buffer of size bytes, terminator included); returns true if the user accepted.
typedef bool (*gui_text_field_editor_t)(char const* title, char* text, size_t size);
pgui_elem_t* gui_text_field_new(char const* label, char const* title, char const* text, size_t max_len,
                                gui_text_field_commit_t on_commit);
void         gui_text_field_set_text(pgui_elem_t* field, char const* text);
// gui_item_set_value() on a text field sets a display value, shown instead of the text while the field isn't edited in
// place (e.g. "868.000 MHz" for a field edited in Hz). NULL shows the text.
char const*  gui_text_field_get_text(pgui_elem_t* field);  // NULL if not a text field
void         gui_text_field_set_filter(pgui_elem_t* field, bool (*filter)(char c));  // Characters that can be typed
// Stop editing: commits the changes if there are any (returns whether it did)
bool         gui_text_field_finish(pgui_elem_t* field);
// Stop editing and drop the changes since the last commit
void         gui_text_field_discard(pgui_elem_t* field);
// The pre-accept hook for forms: commits the selected text field under root if it has changes, editing continues
bool         gui_text_field_commit_selected(pgui_elem_t* root);
pgui_elem_t* gui_text_field_selected(pgui_elem_t* root);  // The selected text field under root, or NULL
void         gui_text_field_set_inline(bool enable);
bool         gui_text_field_get_inline(void);
void         gui_text_field_set_editor(gui_text_field_editor_t editor);

pgui_elem_t* gui_list_new(void);
pgui_elem_t* gui_grid_new(void);

pgui_elem_t* gui_list_item_new(char const* label, pax_buf_t* icon);
pgui_elem_t* gui_tile_new(char const* label, pax_buf_t* icon);

// Item contents (list items and tiles). NULL removes the value or right-aligned text. Marks the item for redrawing
// (values and right-aligned text only when they changed).
void        gui_item_set_label(pgui_elem_t* item, char const* label);
void        gui_item_set_icon(pgui_elem_t* item, pax_buf_t* icon);
void        gui_item_set_value(pgui_elem_t* item, char const* value);
void        gui_item_set_right_text(pgui_elem_t* item, char const* text);
// List items: the label bytes to draw in the highlight color, e.g. the letters a search matched (bit n: byte n of the
// label; bytes past 63 are not marked). 0: none.
void        gui_item_set_marks(pgui_elem_t* item, uint64_t marks);
// List items: a checkbox (on/off settings) or radio mark (one choice of several) in the value column, drawn instead of
// the value. GUI_CHECK_NONE goes back to the value. The screen changes the state on Accept; the item doesn't.
typedef enum {
    GUI_CHECK_NONE,
    GUI_CHECK_BOX,
    GUI_CHECK_RADIO,
} gui_check_style_t;
void        gui_item_set_check(pgui_elem_t* item, gui_check_style_t style, bool checked);
bool        gui_item_get_checked(pgui_elem_t* item);
char const* gui_item_get_label(pgui_elem_t* item);
pgui_elem_t* gui_item_get_container(pgui_elem_t* item);  // The list or grid the item was added to (or NULL)
char const* gui_item_get_value(pgui_elem_t* item);

// Lists: let Left/Right move to the previous/next item too (as the home menu on kami does). Off by default: on
// other screens Left/Right are free for the screen.
void gui_list_set_horizontal_keys(pgui_elem_t* list, bool enable);

// Move the selection of a list or grid by steps items, one at a time with wrap-around (as the keys do).
void gui_container_move(pgui_elem_t* container, int steps);

// Select an item of a list or grid (scrolling it into view). Marks the changed items for redrawing.
void gui_container_select(pgui_elem_t* container, size_t index);

// Builds a list or grid with the items of a menu_t (labels, icons, values, right-aligned text, selection), for screens
// that still build a menu_t. Each item's userdata is the menu item's callback_arguments. The menu_t isn't changed or
// kept; free both independently.
pgui_elem_t* gui_menu_build(menu_t* menu, bool grid);

// Lines of text in one font, size and line pitch, drawn from the element's top-left in the theme's foreground color,
// without a background (as the information screens drew them onto the cleared content area). gui_text_add_blank()
// leaves a gap. The screen redraws fully after the lines change (the old text isn't erased).
pgui_elem_t* gui_text_new(pax_font_t const* font, float size, float line_height);
void         gui_text_clear(pgui_elem_t* text);
void         gui_text_add_line(pgui_elem_t* text, char const* format, ...) __attribute__((format(printf, 2, 3)));
void         gui_text_add_blank(pgui_elem_t* text);  // An empty line (a gap)
// Font, size and pitch, and color (0: the theme's foreground) of the lines added after this. gui_text_clear() goes
// back to the values given to gui_text_new().
void         gui_text_set_style(pgui_elem_t* text, pax_font_t const* font, float size, float line_height);
void         gui_text_set_color(pgui_elem_t* text, pax_col_t color);
size_t       gui_text_line_count(pgui_elem_t* text);

// Draws text into an area, wrapped at spaces to its width (and at newlines), as far as whole rows fit. Returns the
// height used.
float gui_draw_text_wrapped(pax_buf_t* buffer, pax_col_t color, pax_font_t const* font, float size, float line_height,
                            pax_vec2_t area, char const* text);
