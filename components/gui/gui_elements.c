#include "gui_elements.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gui_background.h"
#include "gui_menu.h"
#include "pax_gfx.h"

#define LIST_SCROLLBAR_SPACE 8  // Width the rows give up for the scrollbar

static gui_theme_t const* current_theme = NULL;

void gui_elements_set_theme(gui_theme_t const* theme) {
    current_theme = theme;
}

gui_theme_t const* gui_elements_get_theme(void) {
    return current_theme;
}

// ---- Common ----------------------------------------------------------------------------------------------------------

static pgui_type_t* type_list      = NULL;
static pgui_type_t* type_grid      = NULL;
static pgui_type_t* type_list_item = NULL;
static pgui_type_t* type_tile      = NULL;
static pgui_type_t* type_text      = NULL;
static pgui_type_t* type_field     = NULL;

static bool                     text_inline = true;  // Text fields: edit in place (else the editor hook)
static gui_text_field_editor_t  text_editor = NULL;

typedef struct {
    bool      grid;
    size_t    first_visible;  // Index of the first visible item
    pax_vec2i pos;            // Absolute position, from the last layout
    size_t    previous;       // Previously selected item (menu_t's previous_position)
    bool      full_pending;   // Draw everything next time (after a layout or a scroll)
    bool      scrolled;       // The visible items changed since the last draw
    bool      horizontal;     // Lists: Left/Right also move to the previous/next item
} container_data_t;

typedef struct {
    char*      label;
    pax_buf_t* icon;
    char*      value;
    char*        right_text;
    bool         tile;
    bool         changed;    // Contents changed: the container redraws it
    pgui_elem_t* textbox;    // Text fields: the value, edited by pgui (not a child: the field draws it)
    char*        title;      // Text fields: title for the editor hook
    int          scroll;     // Text fields: horizontal scroll of the value while editing
    gui_text_field_commit_t on_commit;
    pgui_elem_t* container;  // Set when added to a list or grid
    gui_check_style_t check;    // A checkbox or radio mark in the value column instead of a value
    bool              checked;
    uint64_t          marks;    // List items: label bytes drawn in the highlight color (bit n: byte n)
} item_data_t;

// The launcher draws without clipping: keep the parent's clip rectangle for the children
static void no_clip(pax_buf_t* gfx, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* theme, uint32_t flags) {
    (void)gfx;
    (void)pos;
    (void)elem;
    (void)theme;
    (void)flags;
}

static size_t child_count(pgui_elem_t* container) {
    size_t count = 0;
    while (pgui_child_get(container, (ptrdiff_t)count) != NULL) {
        count++;
    }
    return count;
}

static void init_elem(pgui_elem_t* elem) {
    pgui_enable_flags(elem, PGUI_FLAG_NOBACKGROUND | PGUI_FLAG_NOBORDER | PGUI_FLAG_NOPADDING);
}

// ---- Drawing one row / one grid cell
// --------------------------------------------------------------------------------- The launcher's menu look (from the
// old menu renderer).

static void menu_render_item(pax_buf_t* pax_buffer, menu_item_t* item, gui_theme_t* theme, pax_vec2_t position,
                             float current_position_y, bool selected) {
    float text_offset = ((theme->menu.list_entry_height - theme->menu.text_height) / 2) + 1;

    float icon_width = 0;
    if (item->icon != NULL) {
        icon_width = item->icon->width + 1;
    }

    int horizontal_padding = 7;

    float width = position.x1 - position.x0;

    if (item->value != NULL) {
        float xl = position.x0 + 1;
        float xv = xl + floorf(width / 2);
        float y  = current_position_y;
        float w  = floorf(width / 2);
        float h  = theme->menu.list_entry_height;
        if (xv + w > pax_buf_get_width(pax_buffer)) {
            w = pax_buf_get_width(pax_buffer) - xv;  // The value's box reaches 1 px past the row: keep it on screen
        }
        gui_background_fill(pax_buffer, theme, xl, y, w, h);
        pax_draw_text(pax_buffer, theme->menu.palette.color_foreground, theme->menu.text_font, theme->menu.text_height,
                      xl + horizontal_padding + icon_width, y + text_offset, item->label);
        if (selected) {
            pax_simple_rect(pax_buffer, theme->menu.palette.color_active_background, xv, y, w, h);
            pax_outline_rect(pax_buffer, theme->menu.palette.color_highlight_primary, xv + 1, y + 1, w - 2, h - 2);
            pax_draw_text(pax_buffer, theme->menu.palette.color_active_foreground, theme->menu.text_font,
                          theme->menu.text_height, xv + horizontal_padding, y + text_offset, item->value);
        } else {
            gui_background_fill(pax_buffer, theme, xv, y, w, h);
            pax_draw_text(pax_buffer, theme->menu.palette.color_foreground, theme->menu.text_font,
                          theme->menu.text_height, xv + horizontal_padding, y + text_offset, item->value);
        }
    } else {
        if (selected) {
            pax_simple_rect(pax_buffer, theme->menu.palette.color_active_background, position.x0 + 1,
                            current_position_y, (width)-2, theme->menu.list_entry_height);
            pax_outline_rect(pax_buffer, theme->menu.palette.color_highlight_primary, position.x0 + 2,
                             current_position_y + 1, (width)-4, theme->menu.list_entry_height - 2);
            pax_draw_text(pax_buffer, theme->menu.palette.color_active_foreground, theme->menu.text_font,
                          theme->menu.text_height, position.x0 + horizontal_padding + icon_width,
                          current_position_y + text_offset, item->label);
            if (item->right_aligned_text != NULL) {
                pax_right_text(pax_buffer, theme->menu.palette.color_active_foreground, theme->menu.text_font,
                               theme->menu.text_height, position.x1 - horizontal_padding,
                               current_position_y + text_offset, item->right_aligned_text);
            }
        } else {
            gui_background_fill(pax_buffer, theme, position.x0 + 1, current_position_y, (width)-2,
                                theme->menu.list_entry_height);
            pax_draw_text(pax_buffer, theme->menu.palette.color_foreground, theme->menu.text_font,
                          theme->menu.text_height, position.x0 + horizontal_padding + icon_width,
                          current_position_y + text_offset, item->label);
            if (item->right_aligned_text != NULL) {
                pax_right_text(pax_buffer, theme->menu.palette.color_foreground, theme->menu.text_font,
                               theme->menu.text_height, position.x1 - horizontal_padding,
                               current_position_y + text_offset, item->right_aligned_text);
            }
        }
    }

    if (item->icon != NULL) {
        // pax_clip(pax_buffer, position.x0 + 1, current_position_y, theme->menu.list_entry_height,
        // theme->menu.list_entry_height);
        pax_draw_image(pax_buffer, item->icon, position.x0 + 1,
                       current_position_y + ((theme->menu.list_entry_height - pax_buf_get_height(item->icon)) / 2));
        // pax_noclip(pax_buffer);
    }
}

static void menu_render_grid_item(pax_buf_t* pax_buffer, menu_item_t* item, gui_theme_t* theme, float item_position_x,
                                  float item_position_y, float entry_width, float entry_height, bool selected) {
    float icon_size   = (item->icon != NULL) ? 33 : 0;
    float text_offset = ((entry_height - theme->menu.text_height - icon_size) / 2) + icon_size + 1;

    pax_vec1_t text_size = pax_text_size(theme->menu.text_font, theme->menu.text_height, item->label);
    if (selected) {
        pax_simple_rect(pax_buffer, theme->menu.palette.color_active_background, item_position_x, item_position_y,
                        entry_width, entry_height);
        pax_outline_rect(pax_buffer, theme->menu.palette.color_highlight_primary, item_position_x + 1,
                         item_position_y + 1, entry_width - 2, entry_height - 2);
        // pax_clip(pax_buffer, item_position_x, item_position_y, entry_width, entry_height);
        pax_draw_text(pax_buffer, theme->menu.palette.color_active_foreground, theme->menu.text_font,
                      theme->menu.text_height, item_position_x + ((entry_width - text_size.x) / 2),
                      item_position_y + text_offset, item->label);
    } else {
        gui_background_fill(pax_buffer, theme, item_position_x, item_position_y, entry_width, entry_height);
        // pax_clip(pax_buffer, item_position_x, item_position_y, entry_width, entry_height);
        pax_draw_text(pax_buffer, theme->menu.palette.color_foreground, theme->menu.text_font, theme->menu.text_height,
                      item_position_x + ((entry_width - text_size.x) / 2), item_position_y + text_offset, item->label);
    }

    if (item->icon != NULL) {
        // pax_clip(pax_buffer, item_position_x + ((entry_width - icon_size) / 2), item_position_y, icon_size,
        // icon_size);
        pax_draw_image(pax_buffer, item->icon, item_position_x + ((entry_width - icon_size) / 2),
                       item_position_y + ((text_offset - icon_size - 1) / 2));
    }
}

// ---- Containers: layout ----------------------------------------------------------------------------------------------

// Number of items that fit
static size_t max_visible(container_data_t const* data, pax_vec2i size) {
    gui_theme_t const* theme = current_theme;
    if (data->grid) {
        return (size_t)(theme->menu.grid_horizontal_count * theme->menu.grid_vertical_count);
    }
    float remaining_height = size.y;
    return remaining_height / theme->menu.list_entry_height;
}

// Positions the items for the current selection and scroll offset. Returns true if the list scrolled.
static bool container_layout(pgui_elem_t* container) {
    container_data_t* data  = pgui_get_custom_data(container);
    gui_theme_t const* theme = current_theme;
    if (theme == NULL) {
        return false;
    }
    pax_vec2i size      = pgui_get_size(container);
    size_t    count     = child_count(container);
    size_t    max_items = max_visible(data, size);
    ptrdiff_t selected  = pgui_get_selection(container);
    size_t    position  = selected < 0 ? 0 : (size_t)selected;
    size_t    previous  = data->first_visible;
    if (max_items == 0) {
        return false;
    }

    if (data->grid) {
        size_t columns           = theme->menu.grid_horizontal_count;
        size_t rows              = theme->menu.grid_vertical_count;
        size_t current_row       = position / columns;
        size_t first_visible_row = data->first_visible / columns;
        size_t last_visible_row  = first_visible_row + rows - 1;
        if (current_row < first_visible_row) {
            first_visible_row = current_row;
        }
        if (current_row > last_visible_row) {
            first_visible_row = current_row - rows + 1;
        }
        data->first_visible = first_visible_row * columns;

        float grid_width   = size.x - (count > max_items ? LIST_SCROLLBAR_SPACE : 0);
        float entry_width  = floorf((grid_width - (theme->menu.horizontal_margin * (columns + 1))) / columns);
        float entry_height = floorf((size.y - (theme->menu.vertical_margin * (rows + 1))) / rows);
        for (size_t index = 0; index < count; index++) {
            pgui_elem_t* item = pgui_child_get(container, (ptrdiff_t)index);
            if (index < data->first_visible || index >= data->first_visible + max_items) {
                pgui_enable_flags(item, PGUI_FLAG_HIDDEN);
                continue;
            }
            size_t cell = index - data->first_visible;
            float  x    = data->pos.x + theme->menu.horizontal_margin +
                      ((cell % columns) * (entry_width + theme->menu.horizontal_margin));
            float y = data->pos.y + theme->menu.vertical_margin +
                      ((cell / columns) * (entry_height + theme->menu.vertical_margin));
            pgui_disable_flags(item, PGUI_FLAG_HIDDEN);
            pgui_set_pos2(item, (int)x, (int)y);
            pgui_set_size2(item, (int)entry_width, (int)entry_height);
        }
    } else {
        if (position < data->first_visible) {
            data->first_visible = position;
        }
        if (position > data->first_visible + max_items - 1) {
            data->first_visible = position - max_items + 1;
        }
        int width = size.x - (count > max_items ? LIST_SCROLLBAR_SPACE : 0);
        int height = theme->menu.list_entry_height;
        for (size_t index = 0; index < count; index++) {
            pgui_elem_t* item = pgui_child_get(container, (ptrdiff_t)index);
            if (index < data->first_visible || index >= data->first_visible + max_items) {
                pgui_enable_flags(item, PGUI_FLAG_HIDDEN);
                continue;
            }
            pgui_disable_flags(item, PGUI_FLAG_HIDDEN);
            pgui_set_pos2(item, data->pos.x, data->pos.y + height * (int)(index - data->first_visible));
            pgui_set_size2(item, width, height);
        }
    }
    return data->first_visible != previous;
}

static void container_calc2(pax_vec2i gfx_size, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* theme,
                            uint32_t flags) {
    (void)gfx_size;
    (void)theme;
    (void)flags;
    container_data_t* data = pgui_get_custom_data(elem);
    data->pos              = pos;
    container_layout(elem);
    data->full_pending = true;
}

// ---- Containers: drawing ---------------------------------------------------------------------------------------------

// The scrollbar
static void draw_scrollbar(pax_buf_t* buffer, pax_vec2_t position, size_t item_offset, size_t max_items,
                           size_t length) {
    gui_theme_t const* theme         = current_theme;
    float              fractionStart = item_offset / (length * 1.0);
    float              fractionEnd   = (item_offset + max_items) / (length * 1.0);
    if (fractionEnd > 1.0) fractionEnd = 1.0;
    float scrollbarHeight = (position.y1 - position.y0) - 2;
    float scrollbarStart  = scrollbarHeight * fractionStart;
    float scrollbarEnd    = scrollbarHeight * fractionEnd;
    pax_simple_rect(buffer, theme->menu.palette.color_active_background, position.x1 - 5, position.y0 + 1, 4,
                    scrollbarHeight);
    pax_simple_rect(buffer, theme->menu.palette.color_highlight_primary, position.x1 - 5,
                    position.y0 + 1 + scrollbarStart, 4, scrollbarEnd - scrollbarStart);
}

static void item_render(pax_buf_t* gfx, pgui_elem_t* item, bool selected);

// Draws as the old menu renderer did: items in index order; after a selection change (partial) only the
// previous and the new item, unless the visible items changed (or, for lists, a scrollbar is shown). The draw order
// and the set of redrawn items matter: a selected row's outline reaches 1 px into the next row, and long grid labels
// reach into the neighbouring cells.
static void container_draw(pax_buf_t* gfx, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* theme,
                           uint32_t flags) {
    (void)theme;
    (void)flags;
    gui_theme_t const* gtheme = current_theme;
    if (gtheme == NULL) {
        return;
    }
    container_data_t* data      = pgui_get_custom_data(elem);
    pax_vec2i         size      = pgui_get_size(elem);
    size_t            count     = child_count(elem);
    size_t            max_items = max_visible(data, size);
    pax_vec2_t        position  = {pos.x, pos.y, pos.x + size.x, pos.y + size.y};
    ptrdiff_t         selected  = pgui_get_selection(elem);
    bool              partial   = !data->full_pending;
    bool              scrolled  = data->scrolled;

    for (size_t index = data->first_visible; index < data->first_visible + max_items && index < count; index++) {
        pgui_elem_t* item    = pgui_child_get(elem, (ptrdiff_t)index);
        item_data_t* content = pgui_get_custom_data(item);
        if (partial && index != data->previous && (ptrdiff_t)index != selected && !scrolled &&
            (data->grid || count <= max_items) && !content->changed) {
            continue;
        }
        item_render(gfx, item, (ptrdiff_t)index == selected);
    }
    for (size_t index = 0; index < count; index++) {
        item_data_t* content = pgui_get_custom_data(pgui_child_get(elem, (ptrdiff_t)index));
        content->changed     = false;
    }

    if (data->grid && !(partial && !scrolled)) {
        // Empty cells after the last item are cleared
        size_t columns      = gtheme->menu.grid_horizontal_count;
        size_t rows         = gtheme->menu.grid_vertical_count;
        float  width        = size.x - (count > max_items ? LIST_SCROLLBAR_SPACE : 0);
        float  entry_width  = floorf((width - (gtheme->menu.horizontal_margin * (columns + 1))) / columns);
        float  entry_height = floorf((size.y - (gtheme->menu.vertical_margin * (rows + 1))) / rows);
        for (size_t index = count; index < data->first_visible + max_items; index++) {
            size_t cell = index - data->first_visible;
            float  x    = pos.x + gtheme->menu.horizontal_margin +
                      ((cell % columns) * (entry_width + gtheme->menu.horizontal_margin));
            float y = pos.y + gtheme->menu.vertical_margin +
                      ((cell / columns) * (entry_height + gtheme->menu.vertical_margin));
            gui_background_fill(gfx, gtheme, x, y, entry_width, entry_height);
        }
    }
    if (count > max_items) {
        draw_scrollbar(gfx, position, data->first_visible, max_items, count);
    }
    data->full_pending = false;
    data->scrolled     = false;
}

// ---- Containers: selection and input ---------------------------------------------------------------------------------

void gui_list_set_horizontal_keys(pgui_elem_t* list, bool enable) {
    container_data_t* data = pgui_get_custom_data(list);
    data->horizontal       = enable;
}

void gui_container_select(pgui_elem_t* container, size_t index) {
    size_t count = child_count(container);
    if (count == 0) {
        return;
    }
    if (index >= count) {
        index = count - 1;
    }
    container_data_t* data     = pgui_get_custom_data(container);
    ptrdiff_t         previous = pgui_get_selection(container);
    data->previous             = previous < 0 ? 0 : (size_t)previous;
    if (previous >= 0 && (size_t)previous != index) {
        pgui_elem_t* previous_item = pgui_child_get(container, previous);
        pgui_disable_flags(previous_item, PGUI_FLAG_HIGHLIGHT);
        gui_text_field_finish(previous_item);  // Leaving a text field saves it
    }
    pgui_set_selection(container, (ptrdiff_t)index);
    pgui_enable_flags(pgui_child_get(container, (ptrdiff_t)index), PGUI_FLAG_HIGHLIGHT);
    if (container_layout(container)) {
        data->scrolled = true;
    }
    pgui_enable_flags(container, PGUI_FLAG_DIRTY);  // The container draws its items (see container_draw())
}

// Called on every append: one pass over the children, so building a long list (the timezones) stays fast
static void container_child_changed(pgui_elem_t* container) {
    pgui_elem_t* child;
    for (ptrdiff_t index = 0; (child = pgui_child_get(container, index)) != NULL; index++) {
        item_data_t* item = pgui_get_custom_data(child);
        if (item != NULL) item->container = container;
    }
    if (pgui_get_selection(container) < 0 && pgui_child_get(container, 0) != NULL) {
        gui_container_select(container, 0);
    }
}

// Moves the selection `steps` items forward (or back), one at a time with wrap-around
void gui_container_move(pgui_elem_t* container, int steps) {
    size_t count = child_count(container);
    if (count == 0) {
        return;
    }
    ptrdiff_t selected = pgui_get_selection(container);
    size_t    position = selected < 0 ? 0 : (size_t)selected;
    for (int i = 0; i < abs(steps); i++) {
        if (steps > 0) {
            position = (position + 1) % count;
        } else {
            position = position > 0 ? position - 1 : count - 1;
        }
    }
    gui_container_select(container, position);
}

static pgui_resp_t container_event(pax_vec2i gfx_size, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* theme,
                                   uint32_t flags, pgui_event_t event) {
    (void)gfx_size;
    (void)pos;
    (void)theme;
    (void)flags;
    if (event.type == PGUI_EVENT_TYPE_RELEASE || current_theme == NULL) {
        return PGUI_RESP_IGNORED;
    }
    container_data_t* data    = pgui_get_custom_data(elem);
    int               columns = data->grid ? current_theme->menu.grid_horizontal_count : 1;
    switch (event.input) {
        case PGUI_INPUT_UP:
            gui_container_move(elem, -columns);
            return PGUI_RESP_CAPTURED;
        case PGUI_INPUT_DOWN:
            gui_container_move(elem, columns);
            return PGUI_RESP_CAPTURED;
        case PGUI_INPUT_LEFT:
            if (!data->grid && !data->horizontal) return PGUI_RESP_IGNORED;
            gui_container_move(elem, -1);
            return PGUI_RESP_CAPTURED;
        case PGUI_INPUT_RIGHT:
            if (!data->grid && !data->horizontal) return PGUI_RESP_IGNORED;
            gui_container_move(elem, 1);
            return PGUI_RESP_CAPTURED;
        case PGUI_INPUT_ACCEPT: {
            if (event.type != PGUI_EVENT_TYPE_PRESS) return PGUI_RESP_CAPTURED;
            pgui_elem_t* item = pgui_child_get(elem, pgui_get_selection(elem));
            if (item != NULL && pgui_get_callback(item) != NULL) {
                pgui_run_callback(item);
            } else {
                pgui_run_callback(elem);
            }
            return PGUI_RESP_CAPTURED;
        }
        default:
            return PGUI_RESP_IGNORED;
    }
}

static pgui_elem_t* container_new(pgui_type_t** type, char const* name, bool grid) {
    if (*type == NULL) {
        *type = pgui_type_create(name, PGUI_TYPE_ID_CUSTOM, sizeof(container_data_t));
        pgui_type_set_attr(*type, PGUI_ATTR_CONTAINER | PGUI_ATTR_ABSPOS | PGUI_ATTR_SELECTABLE);
        pgui_type_set_clip(*type, no_clip);
        pgui_type_set_draw(*type, container_draw);
        pgui_type_set_calc2(*type, container_calc2);
        pgui_type_set_event(*type, container_event);
        pgui_type_set_child(*type, container_child_changed);
    }
    pgui_elem_t* elem = pgui_new_custom(*type);
    if (elem == NULL) {
        return NULL;
    }
    init_elem(elem);
    container_data_t* data = pgui_get_custom_data(elem);
    data->grid             = grid;
    return elem;
}

pgui_elem_t* gui_list_new(void) {
    return container_new(&type_list, "gui_list", false);
}

pgui_elem_t* gui_grid_new(void) {
    return container_new(&type_grid, "gui_grid", true);
}

// ---- Items -----------------------------------------------------------------------------------------------------------

static menu_item_t item_as_menu_item(item_data_t const* data) {
    char const* value = data->value;
    if (data->textbox != NULL && value == NULL) {  // A text field shows its display value if it has one
        value = pgui_get_text(data->textbox);
        if (value == NULL) {
            value = "";
        }
    }
    return (menu_item_t){
        .label              = data->label,
        .icon               = data->icon,
        .value              = (char*)value,
        .right_aligned_text = data->right_text,
    };
}

// Items are drawn by their container, in its order (container_draw())
static void item_draw(pax_buf_t* gfx, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* theme, uint32_t flags) {
    (void)gfx;
    (void)pos;
    (void)elem;
    (void)theme;
    (void)flags;
}

static bool field_editing_inline(pgui_elem_t* elem, bool selected);
static void field_render_editing(pax_buf_t* gfx, pgui_elem_t* elem);

// A checkbox (square) or radio mark (circle) at the end of the value column, the height of the text, in the text's
// color: an outline, filled inside when checked. Only palette colors, so it works on the e-paper too.
static void check_render(pax_buf_t* gfx, item_data_t const* data, pax_vec2i pos, pax_vec2i size, bool selected) {
    gui_theme_t const* theme              = current_theme;
    int                horizontal_padding = 7;  // As menu_render_item()
    int                box                = (int)theme->menu.text_height;
    if (box > theme->menu.list_entry_height - 6) {
        box = theme->menu.list_entry_height - 6;
    }
    int       xv    = pos.x + 1 + (int)floorf(size.x / 2);  // The value column, as menu_render_item()
    int       x     = xv + (int)floorf(size.x / 2) - horizontal_padding - box;
    int       y     = pos.y + (theme->menu.list_entry_height - box) / 2;
    pax_col_t color = selected ? theme->menu.palette.color_active_foreground : theme->menu.palette.color_foreground;
    // Outline and fill are whole pixels around the same center, so the fill sits in the middle. The circle is centered
    // on a pixel (an odd diameter), which makes pax draw it symmetrically.
    if (data->check == GUI_CHECK_RADIO) {
        int   diameter = (box - 1) | 1;  // Odd, at most box
        float r        = diameter / 2.0f;  // Ends in .5: the edges fall between pixel centers, so no rounding ties
        float cx       = x + diameter / 2 + 0.5f;
        float cy       = y + diameter / 2 + 0.5f;
        pax_draw_hollow_circle(gfx, color, cx, cy, r, r - 1);
        if (data->checked) {
            int dot = (int)(diameter * 0.45f) | 1;  // Odd too: 7 px in a 15 or 17 px ring
            pax_simple_circle(gfx, color, cx, cy, dot / 2.0f);
        }
    } else {
        pax_simple_rect(gfx, color, x, y, box, 1);
        pax_simple_rect(gfx, color, x, y + box - 1, box, 1);
        pax_simple_rect(gfx, color, x, y, 1, box);
        pax_simple_rect(gfx, color, x + box - 1, y, 1, box);
        if (data->checked) {
            pax_simple_rect(gfx, color, x + 3, y + 3, box - 6, box - 6);
        }
    }
}

// The marked bytes of the label once more, in the highlight color, where menu_render_item() put the label. Runs of
// marked bytes are drawn together; a run ends before a byte that continues a UTF-8 character.
static void item_render_marks(pax_buf_t* gfx, item_data_t const* data, pax_vec2i pos) {
    gui_theme_t const* theme       = current_theme;
    char const*        label       = data->label;
    float              text_offset = ((theme->menu.list_entry_height - theme->menu.text_height) / 2) + 1;
    float              x           = pos.x + 7 + (data->icon != NULL ? data->icon->width + 1 : 0);  // As menu_render_item()
    size_t             length      = strlen(label);
    for (size_t start = 0; start < length && start < 64;) {
        if (!(data->marks & (1ULL << start))) {
            start++;
            continue;
        }
        size_t end = start;
        while (end < length && end < 64 && (data->marks & (1ULL << end))) {
            end++;
        }
        while (end < length && ((unsigned char)label[end] & 0xC0) == 0x80) {
            end++;  // Keep a UTF-8 character whole
        }
        char run[65];
        memcpy(run, label + start, end - start);
        run[end - start] = '\0';
        float offset = pax_text_size_adv(theme->menu.text_font, theme->menu.text_height, label, start, PAX_ALIGN_BEGIN,
                                         PAX_ALIGN_BEGIN, -1)
                           .x0;  // Where a cursor before byte start would be
        pax_draw_text(gfx, theme->menu.palette.color_highlight_primary, theme->menu.text_font, theme->menu.text_height,
                      x + offset, pos.y + text_offset, run);
        start = end;
    }
}

static void item_render(pax_buf_t* gfx, pgui_elem_t* elem, bool selected) {
    item_data_t* data = pgui_get_custom_data(elem);
    if (data->textbox != NULL && field_editing_inline(elem, selected)) {
        field_render_editing(gfx, elem);
        return;
    }
    menu_item_t  item = item_as_menu_item(data);
    pax_vec2i    pos  = pgui_get_pos(elem);
    pax_vec2i    size = pgui_get_size(elem);
    if (!data->tile && data->check != GUI_CHECK_NONE) {
        item.value = "";
        menu_render_item(gfx, &item, (gui_theme_t*)current_theme,
                         (pax_vec2_t){pos.x, pos.y, pos.x + size.x, pos.y + size.y}, pos.y, selected);
        check_render(gfx, data, pos, size, selected);
        return;
    }
    if (data->tile) {
        menu_render_grid_item(gfx, &item, (gui_theme_t*)current_theme, pos.x, pos.y, size.x, size.y, selected);
    } else {
        menu_render_item(gfx, &item, (gui_theme_t*)current_theme,
                         (pax_vec2_t){pos.x, pos.y, pos.x + size.x, pos.y + size.y}, pos.y, selected);
        if (data->marks != 0 && item.value == NULL) {
            item_render_marks(gfx, data, pos);
        }
    }
}

static void item_delete(pgui_elem_t* elem) {
    item_data_t* data = pgui_get_custom_data(elem);
    free(data->label);
    free(data->value);
    free(data->right_text);
    free(data->title);
    if (data->textbox != NULL) {
        pgui_delete(data->textbox);
    }
}

static void mark_changed(pgui_elem_t* item) {
    item_data_t* data = pgui_get_custom_data(item);
    data->changed     = true;
    if (data->container != NULL) {
        pgui_enable_flags(data->container, PGUI_FLAG_DIRTY);
    }
}

static void replace_string(char** target, char const* value) {
    free(*target);
    *target = value != NULL ? strdup(value) : NULL;
}

static bool same_string(char const* a, char const* b) {
    return a == b || (a != NULL && b != NULL && strcmp(a, b) == 0);
}

static pgui_elem_t* item_new(pgui_type_t** type, char const* name, bool tile, char const* label, pax_buf_t* icon) {
    if (*type == NULL) {
        *type = pgui_type_create(name, PGUI_TYPE_ID_CUSTOM, sizeof(item_data_t));
        pgui_type_set_attr(*type, PGUI_ATTR_SELECTABLE);
        pgui_type_set_clip(*type, no_clip);
        pgui_type_set_draw(*type, item_draw);
        pgui_type_set_del(*type, item_delete);
    }
    pgui_elem_t* elem = pgui_new_custom(*type);
    if (elem == NULL) {
        return NULL;
    }
    init_elem(elem);
    item_data_t* data = pgui_get_custom_data(elem);
    replace_string(&data->label, label != NULL ? label : "");
    data->icon = icon;
    data->tile = tile;
    return elem;
}

pgui_elem_t* gui_list_item_new(char const* label, pax_buf_t* icon) {
    return item_new(&type_list_item, "gui_list_item", false, label, icon);
}

pgui_elem_t* gui_tile_new(char const* label, pax_buf_t* icon) {
    return item_new(&type_tile, "gui_tile", true, label, icon);
}

// ---- Text fields -----------------------------------------------------------------------------------------------------

void gui_text_field_set_inline(bool enable) {
    text_inline = enable;
}

bool gui_text_field_get_inline(void) {
    return text_inline;
}

void gui_text_field_set_editor(gui_text_field_editor_t editor) {
    text_editor = editor;
}

static bool is_field(pgui_elem_t* elem) {
    return elem != NULL && type_field != NULL && pgui_get_custom_data(elem) != NULL &&
           ((item_data_t*)pgui_get_custom_data(elem))->textbox != NULL;
}

static bool field_editing_inline(pgui_elem_t* elem, bool selected) {
    (void)elem;
    return selected && text_inline;
}

// The textbox committed (Return, leaving the field, or gui_text_field_finish()): hand the text to the screen
static void field_textbox_commit(pgui_elem_t* textbox) {
    pgui_elem_t* field = pgui_get_userdata(textbox);
    item_data_t* data  = pgui_get_custom_data(field);
    if (data->on_commit != NULL) {
        char const* text = pgui_get_text(textbox);
        data->on_commit(field, text != NULL ? text : "");
    }
}

// The value column while editing in place: as menu_render_item() draws a selected value row, plus a cursor. Text
// wider than the column scrolls so the cursor stays visible.
static void field_render_editing(pax_buf_t* gfx, pgui_elem_t* elem) {
    item_data_t*       data  = pgui_get_custom_data(elem);
    gui_theme_t const* theme = current_theme;
    pax_vec2i          pos   = pgui_get_pos(elem);
    pax_vec2i          size  = pgui_get_size(elem);
    char const*        text  = pgui_get_text(data->textbox);
    if (text == NULL) {
        text = "";
    }
    bool   active = pgui_get_flags(data->textbox) & PGUI_FLAG_ACTIVE;
    size_t cursor = active ? pgui_textbox_get_cursor(data->textbox) : strlen(text);

    int   horizontal_padding = 7;  // As menu_render_item()
    float text_offset        = ((theme->menu.list_entry_height - theme->menu.text_height) / 2) + 1;
    int   xv                 = pos.x + 1 + (int)floorf(size.x / 2);
    int   column_width       = (int)floorf(size.x / 2);
    int   inner_width        = column_width - 2 * horizontal_padding;
    float text_width = pax_text_size(theme->menu.text_font, theme->menu.text_height, text).x;
    float cursor_x   = pax_text_size_adv(theme->menu.text_font, theme->menu.text_height, text, cursor, PAX_ALIGN_BEGIN,
                                         PAX_ALIGN_BEGIN, -1)
                         .x0;

    if (text_width + 1 <= inner_width) {
        data->scroll = 0;
    } else if (cursor_x - data->scroll > inner_width - 1) {
        data->scroll = (int)ceilf(cursor_x) - inner_width + 1;
    } else if (cursor_x < data->scroll) {
        data->scroll = (int)floorf(cursor_x);
    }

    // The row without its value, then the value clipped to the column
    menu_item_t item = item_as_menu_item(data);
    item.value       = "";
    menu_render_item(gfx, &item, (gui_theme_t*)theme, (pax_vec2_t){pos.x, pos.y, pos.x + size.x, pos.y + size.y},
                     pos.y, true);
    pax_recti old_clip = pax_get_clip(gfx);
    pax_clip(gfx, xv + 2, pos.y + 2, column_width - 4, theme->menu.list_entry_height - 4);
    pax_col_t color = theme->menu.palette.color_active_foreground;
    float     x     = xv + horizontal_padding - data->scroll;
    pax_draw_text(gfx, color, theme->menu.text_font, theme->menu.text_height, x, pos.y + text_offset, text);
    pax_simple_rect(gfx, color, floorf(x + cursor_x), pos.y + text_offset, 1, theme->menu.text_height);
    pax_set_clip(gfx, old_clip);
}

static pgui_resp_t field_event(pax_vec2i gfx_size, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* theme,
                               uint32_t flags, pgui_event_t event) {
    (void)pos;
    item_data_t* data = pgui_get_custom_data(elem);
    if (flags & PGUI_FLAG_INACTIVE) {
        return PGUI_RESP_IGNORED;
    }
    if (!text_inline) {
        // Accept opens the editor (the on-screen keyboard); the result is committed
        if (event.input != PGUI_INPUT_ACCEPT) {
            return PGUI_RESP_IGNORED;
        }
        if (event.type == PGUI_EVENT_TYPE_PRESS && text_editor != NULL) {
            size_t length = pgui_textbox_get_max_len(data->textbox);
            if (length == 0) {
                length = 256;
            }
            char*  buffer = calloc(1, length + 1);
            if (buffer != NULL) {
                char const* text = pgui_get_text(data->textbox);
                strncpy(buffer, text != NULL ? text : "", length);
                if (text_editor(data->title != NULL ? data->title : data->label, buffer, length + 1)) {
                    pgui_set_text(data->textbox, buffer);
                    field_textbox_commit(data->textbox);
                    mark_changed(elem);
                }
                free(buffer);
            }
        }
        return PGUI_RESP_CAPTURED;
    }
    pgui_resp_t resp = pgui_event(gfx_size, data->textbox, theme, event);
    if (resp != PGUI_RESP_IGNORED) {
        mark_changed(elem);
    }
    return resp;
}

pgui_elem_t* gui_text_field_new(char const* label, char const* title, char const* text, size_t max_len,
                                gui_text_field_commit_t on_commit) {
    pgui_elem_t* elem = item_new(&type_field, "gui_text_field", false, label, NULL);
    if (elem == NULL) {
        return NULL;
    }
    pgui_type_set_event(type_field, field_event);
    pgui_elem_t* textbox = pgui_new_textbox(field_textbox_commit);
    if (textbox == NULL) {
        pgui_delete(elem);
        return NULL;
    }
    pgui_enable_flags(textbox, PGUI_FLAG_EDIT_ON_SELECT);
    pgui_set_userdata(textbox, elem);
    pgui_set_text(textbox, text != NULL ? text : "");
    pgui_textbox_set_max_len(textbox, max_len);
    item_data_t* data = pgui_get_custom_data(elem);
    data->textbox     = textbox;
    data->on_commit   = on_commit;
    replace_string(&data->title, title);
    return elem;
}

void gui_text_field_set_text(pgui_elem_t* field, char const* text) {
    if (!is_field(field)) {
        return;
    }
    item_data_t* data   = pgui_get_custom_data(field);
    char const*  current = pgui_get_text(data->textbox);
    if (same_string(current, text)) {
        return;
    }
    bool editing = pgui_get_flags(data->textbox) & PGUI_FLAG_ACTIVE;
    pgui_set_text(data->textbox, text != NULL ? text : "");
    if (editing) {
        pgui_textbox_begin(data->textbox);  // The new text is what Esc goes back to
    }
    mark_changed(field);
}

char const* gui_text_field_get_text(pgui_elem_t* field) {
    if (!is_field(field)) {
        return NULL;
    }
    item_data_t* data = pgui_get_custom_data(field);
    char const*  text = pgui_get_text(data->textbox);
    return text != NULL ? text : "";
}

void gui_text_field_set_filter(pgui_elem_t* field, bool (*filter)(char c)) {
    if (is_field(field)) {
        item_data_t* data = pgui_get_custom_data(field);
        pgui_textbox_set_filter(data->textbox, filter);
    }
}

bool gui_text_field_finish(pgui_elem_t* field) {
    if (!is_field(field)) {
        return false;
    }
    item_data_t* data      = pgui_get_custom_data(field);
    bool         committed = false;
    if (pgui_get_flags(data->textbox) & PGUI_FLAG_ACTIVE) {
        if (pgui_textbox_is_modified(data->textbox)) {
            committed = pgui_commit(data->textbox);
        }
        pgui_textbox_end(data->textbox);
        mark_changed(field);
    }
    return committed;
}

void gui_text_field_discard(pgui_elem_t* field) {
    if (!is_field(field)) {
        return;
    }
    item_data_t* data = pgui_get_custom_data(field);
    if (pgui_get_flags(data->textbox) & PGUI_FLAG_ACTIVE) {
        pgui_textbox_revert(data->textbox);
        pgui_textbox_end(data->textbox);
        mark_changed(field);
    }
}

// The selected element, following each container's selection down from root
static pgui_elem_t* selected_leaf(pgui_elem_t* root) {
    pgui_elem_t* elem = root;
    while (elem != NULL) {
        pgui_elem_t* child = pgui_child_get(elem, pgui_get_selection(elem));
        if (child == NULL) {
            break;
        }
        elem = child;
    }
    return elem;
}

bool gui_text_field_commit_selected(pgui_elem_t* root) {
    pgui_elem_t* leaf = selected_leaf(root);
    if (!is_field(leaf)) {
        return false;
    }
    item_data_t* data = pgui_get_custom_data(leaf);
    if (!(pgui_get_flags(data->textbox) & PGUI_FLAG_ACTIVE) || !pgui_textbox_is_modified(data->textbox)) {
        return false;
    }
    bool committed = pgui_commit(data->textbox);
    mark_changed(leaf);
    return committed;
}

pgui_elem_t* gui_text_field_selected(pgui_elem_t* root) {
    pgui_elem_t* leaf = selected_leaf(root);
    return is_field(leaf) ? leaf : NULL;
}

pgui_elem_t* gui_item_get_container(pgui_elem_t* item) {
    item_data_t* data = pgui_get_custom_data(item);
    return data != NULL ? data->container : NULL;
}

void gui_item_set_label(pgui_elem_t* item, char const* label) {
    item_data_t* data = pgui_get_custom_data(item);
    replace_string(&data->label, label != NULL ? label : "");
    mark_changed(item);
}

void gui_item_set_icon(pgui_elem_t* item, pax_buf_t* icon) {
    item_data_t* data = pgui_get_custom_data(item);
    data->icon        = icon;
    mark_changed(item);
}

void gui_item_set_value(pgui_elem_t* item, char const* value) {
    item_data_t* data = pgui_get_custom_data(item);
    if (same_string(data->value, value)) {
        return;  // Unchanged: no redraw (screens refresh live values this way)
    }
    replace_string(&data->value, value);
    mark_changed(item);
}

void gui_item_set_right_text(pgui_elem_t* item, char const* text) {
    item_data_t* data = pgui_get_custom_data(item);
    if (same_string(data->right_text, text)) {
        return;  // Unchanged: no redraw (screens refresh live values this way)
    }
    replace_string(&data->right_text, text);
    mark_changed(item);
}

void gui_item_set_marks(pgui_elem_t* item, uint64_t marks) {
    item_data_t* data = pgui_get_custom_data(item);
    if (data->marks == marks) {
        return;  // Unchanged: no redraw
    }
    data->marks = marks;
    mark_changed(item);
}

void gui_item_set_check(pgui_elem_t* item, gui_check_style_t style, bool checked) {
    item_data_t* data = pgui_get_custom_data(item);
    if (data->check == style && data->checked == checked) {
        return;  // Unchanged: no redraw
    }
    data->check   = style;
    data->checked = checked;
    mark_changed(item);
}

bool gui_item_get_checked(pgui_elem_t* item) {
    item_data_t* data = pgui_get_custom_data(item);
    return data->check != GUI_CHECK_NONE && data->checked;
}

char const* gui_item_get_label(pgui_elem_t* item) {
    item_data_t* data = pgui_get_custom_data(item);
    return data->label;
}

char const* gui_item_get_value(pgui_elem_t* item) {
    item_data_t* data = pgui_get_custom_data(item);
    return data->value;
}

// ---- From a menu_t ---------------------------------------------------------------------------------------------------

pgui_elem_t* gui_menu_build(menu_t* menu, bool grid) {
    pgui_elem_t* container = grid ? gui_grid_new() : gui_list_new();
    if (container == NULL) {
        return NULL;
    }
    for (size_t index = 0; index < menu_get_length(menu); index++) {
        menu_item_t* source = menu_find_item(menu, index);
        if (source == NULL) break;
        pgui_elem_t* item = grid ? gui_tile_new(source->label, source->icon) : gui_list_item_new(source->label, source->icon);
        if (item == NULL) break;
        item_data_t* data = pgui_get_custom_data(item);
        replace_string(&data->value, source->value);
        replace_string(&data->right_text, source->right_aligned_text);
        pgui_set_userdata(item, source->callback_arguments);
        pgui_child_append(container, item);
    }
    if (menu_get_length(menu) > 0) {
        gui_container_select(container, menu_get_position(menu));
    }
    return container;
}

// ---- Text ------------------------------------------------------------------------------------------------------------

typedef struct {
    pax_font_t const* font;
    float             size;
    float             line_height;  // Distance to the next line
    pax_col_t         color;        // 0: the theme's foreground color
} text_style_t;

typedef struct {
    char*        text;
    text_style_t style;
} text_line_t;

typedef struct {
    size_t line;    // Index in lines
    size_t start;   // Offset of the row's text in the line
    size_t length;  // Bytes of the line on this row
} text_row_t;

typedef struct {
    text_style_t initial;  // From gui_text_new(); gui_text_clear() goes back to it
    text_style_t current;  // For the lines added next
    text_line_t* lines;
    size_t       count;
    size_t       capacity;
    // Rows: the lines as drawn, a line that is too wide wraps onto more rows
    text_row_t* rows;
    size_t      row_count;
    size_t      row_capacity;
    size_t      first;    // First row shown: the text scrolls with Up/Down when it doesn't fit
    size_t      visible;  // Rows shown by the last draw
} text_data_t;

static void text_add_row(text_data_t* data, size_t line, size_t start, size_t length) {
    if (data->row_count == data->row_capacity) {
        size_t      capacity = data->row_capacity ? data->row_capacity * 2 : 32;
        text_row_t* rows     = realloc(data->rows, capacity * sizeof(text_row_t));
        if (rows == NULL) {
            return;
        }
        data->rows         = rows;
        data->row_capacity = capacity;
    }
    data->rows[data->row_count++] = (text_row_t){.line = line, .start = start, .length = length};
}

// Width of `length` bytes of `text`
static float text_piece_width(pax_font_t const* font, float size, char* text, size_t length) {
    char  saved  = text[length];
    text[length] = '\0';
    float width  = pax_text_size(font, size, text).x;
    text[length] = saved;
    return width;
}

// Bytes of `text` (`length` long, no newlines) on a row of at most `width` pixels: up to a space where possible, else
// as many characters as fit (at least one)
static size_t text_row_length(pax_font_t const* font, float size, char* text, size_t length, float width) {
    if (text_piece_width(font, size, text, length) <= width) {
        return length;
    }
    size_t end = 0;
    for (size_t i = 1; i < length; i++) {
        if (text[i] == ' ') {
            if (text_piece_width(font, size, text, i) > width) break;
            end = i;
        }
    }
    if (end == 0) {
        end = 1;
        while (end < length && text_piece_width(font, size, text, end + 1) <= width) end++;
    }
    return end;
}

// Splits a line into rows of at most `width` pixels
static void text_wrap_line(text_data_t* data, size_t index, float width, float scale) {
    text_line_t* line   = &data->lines[index];
    size_t       length = strlen(line->text);
    size_t       start  = 0;
    if (length == 0) {
        text_add_row(data, index, 0, 0);
        return;
    }
    while (start < length) {
        size_t row = text_row_length(line->style.font, line->style.size * scale, line->text + start, length - start, width);
        text_add_row(data, index, start, row);
        start += row;
        while (start < length && line->text[start] == ' ') start++;
    }
}

float gui_draw_text_wrapped(pax_buf_t* buffer, pax_col_t color, pax_font_t const* font, float size, float line_height,
                            pax_vec2_t area, char const* text) {
    char* copy = strdup(text);
    if (copy == NULL) {
        return 0;
    }
    float y    = area.y0;
    char* line = copy;
    while (line != NULL && y + size <= area.y1) {
        char* next = strchr(line, '\n');
        if (next != NULL) {
            *next++ = '\0';
        }
        size_t length = strlen(line);
        if (length > 0 && line[length - 1] == '\r') {
            line[--length] = '\0';
        }
        size_t start = 0;
        do {
            size_t row = length > 0 ? text_row_length(font, size, line + start, length - start, area.x1 - area.x0) : 0;
            char   saved           = line[start + row];
            line[start + row]      = '\0';
            pax_draw_text(buffer, color, font, size, area.x0, y, line + start);
            line[start + row]      = saved;
            y                     += line_height;
            start                 += row;
            while (start < length && line[start] == ' ') start++;
        } while (start < length && y + size <= area.y1);
        line = next;
    }
    free(copy);
    return y - area.y0;
}

static void text_draw(pax_buf_t* gfx, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* theme, uint32_t flags) {
    (void)theme;
    (void)flags;
    if (current_theme == NULL) {
        return;
    }
    text_data_t* data = pgui_get_custom_data(elem);
    pax_vec2i    size = pgui_get_size(elem);
    // Only whole rows above the footer
    float bottom = pax_buf_get_height(gfx) - current_theme->footer.height - current_theme->footer.vertical_margin * 2;

    // Lines may run into the right margin, up to the display's edge (as the information screens always did)
    float width = pax_buf_get_width(gfx) - pos.x;

    // Text drawn at a whole multiple of its font's size (Sky Mono at 18 px) is drawn at the font's own size when a line
    // is too wide for the display at the larger size
    bool can_shrink = true;
    bool too_wide   = false;
    for (size_t index = 0; index < data->count && can_shrink; index++) {
        text_line_t const* line = &data->lines[index];
        if (line->text[0] == '\0') {
            continue;
        }
        can_shrink = line->style.size >= line->style.font->default_size * 2;
        too_wide   = too_wide || pax_text_size(line->style.font, line->style.size, line->text).x > width;
    }
    float scale = can_shrink && too_wide ? 0.5f : 1.0f;

    // Wrap the lines to the width, and again next to a scrollbar if not all rows fit
    bool   scrollbar = false;
    size_t fits      = 0;
    for (int pass = 0; pass < 2; pass++) {
        data->row_count = 0;
        for (size_t index = 0; index < data->count; index++) {
            text_wrap_line(data, index, scrollbar ? size.x - LIST_SCROLLBAR_SPACE : width, scale);
        }
        if (data->first >= data->row_count) {
            data->first = data->row_count > 0 ? data->row_count - 1 : 0;
        }
        fits    = 0;
        float y = 0;
        for (size_t index = data->first; index < data->row_count; index++) {
            text_style_t const* style = &data->lines[data->rows[index].line].style;
            if (pos.y + y + style->size * scale > bottom) {
                break;
            }
            y += style->line_height * scale;
            fits++;
        }
        if (scrollbar || (data->first == 0 && fits == data->row_count)) {
            break;
        }
        scrollbar = true;
    }

    if (scrollbar) {
        pax_vec2_t position = {pos.x, pos.y, pos.x + size.x, bottom};
        draw_scrollbar(gfx, position, data->first, fits, data->row_count);
    }
    float y = 0;
    for (size_t index = data->first; index < data->first + fits; index++) {
        text_row_t const* row  = &data->rows[index];
        text_line_t*      line = &data->lines[row->line];
        if (row->length > 0) {
            pax_col_t color = line->style.color != 0 ? line->style.color : current_theme->palette.color_foreground;
            char*     end   = line->text + row->start + row->length;
            char      saved = *end;
            *end            = '\0';
            pax_draw_text(gfx, color, line->style.font, line->style.size * scale, pos.x, pos.y + y,
                          line->text + row->start);
            *end = saved;
        }
        y += line->style.line_height * scale;
    }
    data->visible = fits;
}

static pgui_resp_t text_event(pax_vec2i gfx_size, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* theme,
                              uint32_t flags, pgui_event_t event) {
    (void)gfx_size;
    (void)pos;
    (void)theme;
    (void)flags;
    text_data_t* data = pgui_get_custom_data(elem);
    if (event.type == PGUI_EVENT_TYPE_RELEASE) {
        return PGUI_RESP_IGNORED;
    }
    if (event.input == PGUI_INPUT_UP && data->first > 0) {
        data->first--;
        return PGUI_RESP_CAPTURED_DIRTY;
    }
    if (event.input == PGUI_INPUT_DOWN && data->first + data->visible < data->row_count) {
        data->first++;
        return PGUI_RESP_CAPTURED_DIRTY;
    }
    return PGUI_RESP_IGNORED;
}

static void text_delete(pgui_elem_t* elem) {
    gui_text_clear(elem);
    text_data_t* data = pgui_get_custom_data(elem);
    free(data->lines);
    data->lines    = NULL;
    data->capacity = 0;
    free(data->rows);
    data->rows         = NULL;
    data->row_capacity = 0;
}

pgui_elem_t* gui_text_new(pax_font_t const* font, float size, float line_height) {
    if (type_text == NULL) {
        type_text = pgui_type_create("gui_text", PGUI_TYPE_ID_CUSTOM, sizeof(text_data_t));
        pgui_type_set_clip(type_text, no_clip);
        pgui_type_set_draw(type_text, text_draw);
        pgui_type_set_event(type_text, text_event);
        pgui_type_set_del(type_text, text_delete);
    }
    pgui_elem_t* elem = pgui_new_custom(type_text);
    if (elem == NULL) {
        return NULL;
    }
    init_elem(elem);
    text_data_t* data = pgui_get_custom_data(elem);
    data->initial     = (text_style_t){.font = font, .size = size, .line_height = line_height, .color = 0};
    data->current     = data->initial;
    return elem;
}

void gui_text_clear(pgui_elem_t* text) {
    text_data_t* data = pgui_get_custom_data(text);
    for (size_t index = 0; index < data->count; index++) {
        free(data->lines[index].text);
    }
    data->count   = 0;
    data->current = data->initial;
    pgui_enable_flags(text, PGUI_FLAG_DIRTY);
}

void gui_text_set_style(pgui_elem_t* text, pax_font_t const* font, float size, float line_height) {
    text_data_t* data         = pgui_get_custom_data(text);
    data->current.font        = font;
    data->current.size        = size;
    data->current.line_height = line_height;
}

void gui_text_set_color(pgui_elem_t* text, pax_col_t color) {
    text_data_t* data   = pgui_get_custom_data(text);
    data->current.color = color;
}

void gui_text_add_line(pgui_elem_t* text, char const* format, ...) {
    text_data_t* data = pgui_get_custom_data(text);
    if (data->count == data->capacity) {
        size_t       capacity = data->capacity ? data->capacity * 2 : 16;
        text_line_t* lines    = realloc(data->lines, capacity * sizeof(text_line_t));
        if (lines == NULL) {
            return;
        }
        data->lines    = lines;
        data->capacity = capacity;
    }
    va_list args;
    va_start(args, format);
    int length = vsnprintf(NULL, 0, format, args);
    va_end(args);
    char* line = malloc(length > 0 ? (size_t)length + 1 : 1);
    if (line == NULL) {
        return;
    }
    va_start(args, format);
    vsnprintf(line, (size_t)length + 1, format, args);
    va_end(args);
    data->lines[data->count++] = (text_line_t){.text = line, .style = data->current};
    pgui_enable_flags(text, PGUI_FLAG_DIRTY);
}

void gui_text_add_blank(pgui_elem_t* text) {
    gui_text_add_line(text, "%s", "");
}

size_t gui_text_line_count(pgui_elem_t* text) {
    text_data_t* data = pgui_get_custom_data(text);
    return data->count;
}
