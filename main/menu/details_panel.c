#include "details_panel.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "common/theme.h"
#include "gui_background.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"

void details_panel_reserve(gui_screen_t* screen, pax_buf_t* buffer) {
    int width = pax_buf_get_width(buffer), height = pax_buf_get_height(buffer);
    if (FOOTER_TEXT(false, true) || width < 600) {
        return;  // No room
    }
    pax_vec2_t area = menu_calc_position(buffer, get_theme());
    if (height >= width) {
        screen->reserve_bottom = (int)((area.y1 - area.y0) * 0.36f);
    } else {
        screen->reserve_right = (int)((area.x1 - area.x0) * 0.44f);
    }
}

// Draws text shortened with "..." to fit width
static void draw_fitted(pax_buf_t* buffer, pax_col_t color, pax_font_t const* font, float size, float x, float y,
                        float width, char const* text) {
    char fitted[160];
    snprintf(fitted, sizeof(fitted), "%s", text);
    size_t length = strlen(fitted);
    if (pax_text_size(font, size, fitted).x > width) {
        while (length > 0) {
            length--;
            while (length > 0 && ((unsigned char)fitted[length] & 0xC0) == 0x80) length--;  // Whole UTF-8 characters
            snprintf(fitted + length, sizeof(fitted) - length, "...");
            if (pax_text_size(font, size, fitted).x <= width) break;
        }
    }
    pax_draw_text(buffer, color, font, size, x, y, fitted);
}

static void append(char* out, size_t size, char const* text) {
    if (text == NULL || text[0] == '\0') {
        return;
    }
    if (out[0] != '\0') {
        strlcat(out, "  ·  ", size);
    }
    strlcat(out, text, size);
}

void details_panel_draw(gui_screen_t* screen, pax_buf_t* buffer, details_panel_t const* details) {
    gui_theme_t* theme = get_theme();
    pax_vec2_t   area  = menu_calc_position(buffer, theme);
    float        x0, y0, x1 = area.x1, y1 = area.y1;
    if (screen->reserve_right > 0) {
        x0 = area.x1 - screen->reserve_right + 10;
        y0 = area.y0;
    } else if (screen->reserve_bottom > 0) {
        x0 = area.x0;
        y0 = area.y1 - screen->reserve_bottom + 8;
    } else {
        return;
    }
    gui_background_fill(buffer, theme, x0, y0, x1 - x0, y1 - y0);
    if (details == NULL) {
        return;
    }
    pax_col_t fg     = theme->palette.color_foreground;
    pax_col_t dim    = pax_col_lerp(150, theme->palette.color_background, fg);
    pax_col_t accent = theme->palette.color_highlight_primary;
    float     size   = theme->menu.text_height;  // The font's own size everywhere: scaled bitmap fonts blur
    float     pad    = 12;
    pax_simple_rect(buffer, theme->palette.color_background, x0, y0, x1 - x0, y1 - y0);  // Text reads better on a plain area
    pax_outline_rect(buffer, dim, x0, y0, x1 - x0 - 1, y1 - y0 - 1);

    float tx = x0 + pad;
    if (details->icon != NULL) {
        pax_draw_image_sized(buffer, details->icon, x0 + pad, y0 + pad, 64, 64);
        tx += 64 + pad;
    }
    float text_width = x1 - pad - tx;
    draw_fitted(buffer, fg, theme->menu.text_font, size, tx, y0 + pad, text_width, details->name ? details->name : "");

    char category[48] = "";
    if (details->category != NULL) {
        snprintf(category, sizeof(category), "%s", details->category);
        category[0] = toupper((unsigned char)category[0]);
        for (char* c = category; *c; c++) {
            if (*c == '_') *c = ' ';
        }
    }
    char meta[160] = "";
    append(meta, sizeof(meta), details->version);
    append(meta, sizeof(meta), details->author);
    append(meta, sizeof(meta), category);
    draw_fitted(buffer, dim, theme->menu.text_font, size, tx, y0 + pad + size * 1.4f, text_width, meta);
    if (details->status != NULL) {
        draw_fitted(buffer, accent, theme->menu.text_font, size, tx, y0 + pad + size * 2.8f, text_width,
                    details->status);
    }

    float top    = y0 + pad + (details->icon != NULL ? 64 : size * 3.6f) + pad;
    float bottom = y1 - pad - size;
    if (details->description != NULL) {
        gui_draw_text_wrapped(buffer, fg, theme->menu.text_font, size, size * 1.25f,
                              (pax_vec2_t){x0 + pad, top, x1 - pad, bottom - 4}, details->description);
    }
    char        footer[160] = "";
    char const* url         = details->url;
    if (url != NULL && strncmp(url, "https://", 8) == 0) url += 8;
    append(footer, sizeof(footer), details->license);
    append(footer, sizeof(footer), url);
    draw_fitted(buffer, dim, theme->menu.text_font, size, x0 + pad, bottom, x1 - x0 - 2 * pad, footer);
}
