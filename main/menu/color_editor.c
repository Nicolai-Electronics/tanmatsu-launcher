#include "color_editor.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "common/display.h"
#include "common/theme.h"
#include "common/theme_derive.h"
#include "gui_elements.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "pax_gfx.h"

typedef enum {
    ROW_HUE,
    ROW_SATURATION,
    ROW_LIGHTNESS,
    ROW_HEX,
    ROW_USE,
} row_t;

#define ROW_COUNT       5
#define HUE_STEP        5.0f   // Degrees per key press
#define LEVEL_STEP      0.05f  // Saturation and lightness per key press
#define BAR_STEPS       24     // Swatches in a preview bar
#define PREVIEW_SPACING 8

static struct {
    hsl_t         hsl;
    pax_col_t     color;
    bool          accent;
    bool          chosen;
    gui_screen_t* screen;
    pgui_elem_t*  hex;
    pax_buf_t     swatch;
    pax_buf_t     no_swatch;
} editor;

// ---- Helpers -------------------------------------------------------------------------------------------------------

static void init_swatch(pax_buf_t* swatch) {
    int size = get_theme()->menu.list_entry_height * 5 / 8;
    if (!pax_buf_init(swatch, NULL, size, size, PAX_BUF_32_8888ARGB)) {
        memset(swatch, 0, sizeof(*swatch));
        return;
    }
    pax_background(swatch, 0x00000000);
}

static void paint_swatch(void) {
    if (pax_buf_get_width(&editor.swatch) == 0) {
        return;
    }
    int size = pax_buf_get_width(&editor.swatch);
    pax_background(&editor.swatch, get_theme()->palette.color_foreground);
    pax_draw_rect(&editor.swatch, editor.color, 1, 1, size - 2, size - 2);
}

static void free_swatch(pax_buf_t* swatch) {
    if (pax_buf_get_width(swatch) > 0) {
        pax_buf_destroy(swatch);
    }
    memset(swatch, 0, sizeof(*swatch));
}

// The theme this color would give, for the preview
static void preview_palette(gui_palette_t* out) {
    theme_input_t input;
    theme_get_input(&input);
    if (editor.accent) {
        input.accent = editor.color;
    } else {
        input.base = editor.color;
    }
    theme_derive(&input, out);
}

static void update_rows(pgui_elem_t* list) {
    char text[16];
    snprintf(text, sizeof(text), "%d", (int)lroundf(editor.hsl.h) % 360);
    gui_item_set_value(pgui_child_get(list, ROW_HUE), text);
    snprintf(text, sizeof(text), "%d%%", (int)lroundf(editor.hsl.s * 100.0f));
    gui_item_set_value(pgui_child_get(list, ROW_SATURATION), text);
    snprintf(text, sizeof(text), "%d%%", (int)lroundf(editor.hsl.l * 100.0f));
    gui_item_set_value(pgui_child_get(list, ROW_LIGHTNESS), text);
    snprintf(text, sizeof(text), "%06X", (unsigned)(editor.color & 0xFFFFFF));
    gui_text_field_set_text(editor.hex, text);
    paint_swatch();
}

static void set_hsl(hsl_t hsl) {
    editor.hsl   = hsl;
    editor.color = theme_from_hsl(hsl);
}

static void set_color(pax_col_t color) {
    editor.color = color | 0xFF000000;
    editor.hsl   = theme_to_hsl(editor.color);
}

// ---- Hex field -----------------------------------------------------------------------------------------------------

static bool hex_filter(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static void on_hex_commit(pgui_elem_t* field, char const* text) {
    (void)field;
    if (strlen(text) == 6) {
        unsigned value = 0;
        if (sscanf(text, "%6x", &value) == 1) {
            set_color(value);
        }
    }
    // Shows the color again (also when the text was not a valid color)
    update_rows(editor.screen->root);
    gui_screen_request_redraw(editor.screen);
}

// ---- Screen --------------------------------------------------------------------------------------------------------

static void on_accept(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item == NULL || (row_t)(size_t)pgui_get_userdata(item) != ROW_USE) {
        return;
    }
    editor.chosen = true;
    gui_screen_exit(editor.screen, 0);
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION) {
        return GUI_SCREEN_INPUT_PASS;
    }
    int direction = 0;
    if (event->args_navigation.key == BSP_INPUT_NAVIGATION_KEY_LEFT) {
        direction = -1;
    } else if (event->args_navigation.key == BSP_INPUT_NAVIGATION_KEY_RIGHT) {
        direction = 1;
    } else {
        return GUI_SCREEN_INPUT_PASS;
    }
    pgui_elem_t* item = pgui_child_get(screen->root, pgui_get_selection(screen->root));
    row_t        row  = item != NULL ? (row_t)(size_t)pgui_get_userdata(item) : ROW_USE;
    if (row != ROW_HUE && row != ROW_SATURATION && row != ROW_LIGHTNESS) {
        return GUI_SCREEN_INPUT_PASS;  // The hex field uses Left/Right itself
    }
    if (!event->args_navigation.state) {
        return GUI_SCREEN_INPUT_HANDLED;
    }
    hsl_t hsl = editor.hsl;
    switch (row) {
        case ROW_HUE:
            hsl.h = fmodf(roundf(hsl.h / HUE_STEP) * HUE_STEP + direction * HUE_STEP + 360.0f, 360.0f);
            break;
        case ROW_SATURATION:
            hsl.s = fminf(fmaxf(roundf(hsl.s / LEVEL_STEP) * LEVEL_STEP + direction * LEVEL_STEP, 0.0f), 1.0f);
            break;
        default:
            hsl.l = fminf(fmaxf(roundf(hsl.l / LEVEL_STEP) * LEVEL_STEP + direction * LEVEL_STEP, 0.0f), 1.0f);
            break;
    }
    set_hsl(hsl);
    update_rows(screen->root);
    return GUI_SCREEN_INPUT_REDRAW;
}

static int preview_height(void) {
    return get_theme()->menu.list_entry_height * 3 + PREVIEW_SPACING;
}

// The preview needs room below all rows: only on the larger displays (the rows show the color in their swatch)
static bool preview_fits(void) {
    pax_vec2_t position = menu_calc_position(display_get_buffer(), get_theme());
    return position.y1 - position.y0 - preview_height() >= ROW_COUNT * get_theme()->menu.list_entry_height;
}

// A bar of swatches along the selected row's value, with a mark at the current value
static void draw_bar(pax_buf_t* buffer, row_t row, float x, float y, float width, float height, pax_col_t mark) {
    float step_width = width / BAR_STEPS;
    float current    = row == ROW_HUE ? editor.hsl.h / 360.0f : row == ROW_SATURATION ? editor.hsl.s : editor.hsl.l;
    for (int i = 0; i < BAR_STEPS; i++) {
        float value = (i + 0.5f) / BAR_STEPS;
        hsl_t hsl   = editor.hsl;
        if (row == ROW_HUE) {
            hsl.h = value * 360.0f;
            hsl.s = fmaxf(hsl.s, 0.5f);  // Show the hues even for a grey color
            hsl.l = 0.5f;
        } else if (row == ROW_SATURATION) {
            hsl.s = value;
        } else {
            hsl.l = value;
        }
        pax_simple_rect(buffer, theme_from_hsl(hsl), x + i * step_width, y, ceilf(step_width), height);
    }
    float mark_x = x + fminf(fmaxf(current, 0.0f), 1.0f) * (width - 3);
    pax_simple_rect(buffer, mark, mark_x, y - 2, 3, height + 4);
}

static void on_draw(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    (void)full;
    if (screen->reserve_bottom == 0) {
        return;
    }
    gui_theme_t*       theme    = get_theme();
    pax_vec2_t         position = menu_calc_position(buffer, theme);
    int                entry    = theme->menu.list_entry_height;
    float              x        = position.x0;
    float              width    = position.x1 - position.x0;
    float              y        = position.y1 - preview_height() + PREVIEW_SPACING;
    pax_simple_rect(buffer, theme->palette.color_background, x, y - PREVIEW_SPACING, width, preview_height());

    // The bar of the selected row (hue when the hex field or "Use this color" is selected)
    pgui_elem_t* item = pgui_child_get(screen->root, pgui_get_selection(screen->root));
    row_t        row  = item != NULL ? (row_t)(size_t)pgui_get_userdata(item) : ROW_HUE;
    if (row != ROW_SATURATION && row != ROW_LIGHTNESS) {
        row = ROW_HUE;
    }
    draw_bar(buffer, row, x, y + 2, width, entry / 2 - 2, theme->palette.color_foreground);

    // The theme the color gives: text and a selection mark in its colors
    gui_palette_t palette;
    preview_palette(&palette);
    float sample_y = y + entry;
    float sample_h = entry * 2 - PREVIEW_SPACING;
    pax_simple_rect(buffer, palette.color_background, x, sample_y, width, sample_h);
    pax_outline_rect(buffer, theme->palette.color_foreground, x, sample_y, width - 1, sample_h - 1);
    float text_x = x + theme->menu.horizontal_padding * 2;
    float text_y = sample_y + (entry - theme->menu.text_height) / 2;
    pax_draw_text(buffer, palette.color_foreground, theme->menu.text_font, theme->menu.text_height, text_x, text_y,
                  "Text in this theme");
    float item_y = sample_y + entry - 4;
    float item_w = width / 2;
    pax_simple_rect(buffer, palette.color_active_background, text_x, item_y, item_w, entry - 8);
    pax_outline_rect(buffer, palette.color_highlight_primary, text_x, item_y, item_w, entry - 8);
    pax_draw_text(buffer, palette.color_active_foreground, theme->menu.text_font, theme->menu.text_height,
                  text_x + theme->menu.horizontal_padding, item_y + (entry - 8 - theme->menu.text_height) / 2,
                  "Selected item");
}

static void add_row(pgui_elem_t* list, pgui_elem_t* item, row_t row, pax_buf_t* icon) {
    if (item == NULL) {
        return;
    }
    pgui_set_userdata(item, (void*)row);
    if (pax_buf_get_width(icon) > 0) {
        gui_item_set_icon(item, icon);
    }
    pgui_child_append(list, item);
}

bool menu_color_editor(char const* title, bool accent, pax_col_t* color) {
    gui_screen_t* parent_screen = editor.screen;
    pgui_elem_t*  parent_hex    = editor.hex;
    memset(&editor.hsl, 0, sizeof(editor.hsl));
    editor.accent = accent;
    editor.chosen = false;
    set_color(*color);

    init_swatch(&editor.swatch);
    init_swatch(&editor.no_swatch);

    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        free_swatch(&editor.swatch);
        free_swatch(&editor.no_swatch);
        return false;
    }
    editor.hex = gui_text_field_new("Hex", "Color (RRGGBB)", "", 6, on_hex_commit);
    if (editor.hex != NULL) {
        gui_text_field_set_filter(editor.hex, hex_filter);
    }
    add_row(list, gui_list_item_new("Hue", NULL), ROW_HUE, &editor.swatch);
    add_row(list, gui_list_item_new("Saturation", NULL), ROW_SATURATION, &editor.swatch);
    add_row(list, gui_list_item_new("Lightness", NULL), ROW_LIGHTNESS, &editor.swatch);
    add_row(list, editor.hex, ROW_HEX, &editor.no_swatch);
    add_row(list, gui_list_item_new("Use this color", NULL), ROW_USE, &editor.no_swatch);
    if (pgui_child_get(list, ROW_COUNT - 1) == NULL) {
        // A row could not be made: the rows are found by index, so give up
        pgui_delete_recursive(list);
        free_swatch(&editor.swatch);
        free_swatch(&editor.no_swatch);
        editor.screen = parent_screen;
        editor.hex    = parent_hex;
        return false;
    }
    update_rows(list);
    gui_container_select(list, 0);
    pgui_set_callback(list, on_accept);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Select"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
    gui_element_icontext_t footer_right[] = {
        {NULL, FOOTER_TEXT("↑ / ↓ | ← / → Change | ⏎ Select", "← / → Change | ⏎ Select")}};
#endif
    gui_screen_t screen = {
        .root                 = list,
        .header               = ((gui_element_icontext_t[]){{get_icon(ICON_COLORS), (char*)title}}),
        .header_count         = 1,
        .footer_left          = footer_left,
        .footer_left_count    = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right         = footer_right,
        .footer_right_count   = sizeof(footer_right) / sizeof(footer_right[0]),
        .reserve_bottom       = preview_fits() ? preview_height() : 0,
        .discard_text_on_exit = true,
        .on_input             = on_input,
        .on_draw              = on_draw,
    };
    editor.screen = &screen;
    gui_screen_run(&screen);
    bool chosen = editor.chosen;
    if (chosen) {
        *color = editor.color;
    }
    pgui_delete_recursive(list);
    free_swatch(&editor.swatch);
    free_swatch(&editor.no_swatch);
    editor.screen = parent_screen;
    editor.hex    = parent_hex;
    return chosen;
}
