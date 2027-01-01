#include "gui_background.h"
#include <math.h>
#include <string.h>
#include "esp_random.h"
#include "pax_matrix.h"
#include "pax_orientation.h"

#define HEX_RADIUS 26.0f
#define HEX_DX     (1.7320508f * HEX_RADIUS)  // sqrt(3) * radius
#define HEX_DY     (1.5f * HEX_RADIUS)

static uint32_t hex_hash(int row, int col, uint32_t seed) {
    uint32_t hash  = ((uint32_t)(row + 7) * 73856093u ^ (uint32_t)(col + 7) * 19349663u) + seed;
    hash          ^= hash >> 13;
    hash          *= 0x5bd1e995u;
    return hash ^ (hash >> 15);
}

// A faint honeycomb in the text color; about one in 23 hexagons, different ones every time the pattern is drawn, is
// highlighted in the accent or the text color.
static void draw_hexagons(pax_buf_t* buffer, gui_theme_t const* theme) {
    uint32_t  seed         = esp_random();
    pax_col_t bg           = theme->palette.color_background;
    pax_col_t line         = pax_col_lerp(28, bg, theme->palette.color_foreground);
    pax_col_t highlight[3] = {
        pax_col_lerp(150, bg, theme->palette.color_highlight_primary),
        pax_col_lerp(80, bg, theme->palette.color_highlight_primary),
        pax_col_lerp(90, bg, theme->palette.color_foreground),
    };
    float px[6], py[6];  // Corners, pointy top, clockwise
    for (int i = 0; i < 6; i++) {
        float angle = (float)M_PI / 3.0f * i - (float)M_PI / 2.0f;
        px[i]       = HEX_RADIUS * cosf(angle);
        py[i]       = HEX_RADIUS * sinf(angle);
    }
    int rows = (int)ceilf(pax_buf_get_height(buffer) / HEX_DY) + 1;
    int cols = (int)ceilf(pax_buf_get_width(buffer) / HEX_DX) + 1;
    // First the lines (each hexagon draws three edges, its neighbours the other three), then the highlights on top
    for (int pass = 0; pass < 2; pass++) {
        for (int row = -1; row <= rows; row++) {
            for (int col = -1; col <= cols + 1; col++) {
                uint32_t hash = hex_hash(row, col, seed);
                if (pass == 1 && hash % 23 != 0) {
                    continue;
                }
                float     cx = col * HEX_DX + ((row & 1) ? HEX_DX / 2 : 0), cy = row * HEX_DY;
                pax_col_t color = pass == 0 ? line : highlight[(hash >> 8) % 3];
                for (int i = pass == 0 ? 3 : 0; i < 6; i++) {
                    int j = (i + 1) % 6;
                    pax_draw_line(buffer, color, cx + px[i], cy + py[i], cx + px[j], cy + py[j]);
                }
            }
        }
    }
}

// After the cyberdeck front: a frame with 45 degree corners and an inner line that steps in like the one around its
// display, tabs on the edges, hazard stripes, vent slots and groups of three lines. Laid out for 800 x 480 and scaled.
static void draw_cyberdeck(pax_buf_t* buffer, gui_theme_t const* theme) {
    float     w = pax_buf_get_width(buffer), h = pax_buf_get_height(buffer), k = fminf(w / 800.0f, h / 480.0f);
    pax_col_t bg     = theme->palette.color_background;
    pax_col_t line   = pax_col_lerp(60, bg, theme->palette.color_foreground);
    pax_col_t faint  = pax_col_lerp(40, bg, theme->palette.color_foreground);
    pax_col_t accent = pax_col_lerp(150, bg, theme->palette.color_highlight_primary);
    pax_col_t soft   = pax_col_lerp(90, bg, theme->palette.color_highlight_primary);

    float top    = theme->header.height + theme->header.vertical_margin * 2 + 6 * k;
    float bottom = h - theme->footer.height - theme->footer.vertical_margin * 2 - 6 * k;
    float left = 8 * k, right = w - 8 * k, c = 18 * k;

    pax_vec2f frame[] = {{left + c, top},     {right - c, top},   {right, top + c},   {right, bottom - c},
                         {right - c, bottom}, {left + c, bottom}, {left, bottom - c}, {left, top + c}};
    pax_outline_shape(buffer, line, 8, frame);

    float     d = 5 * k, cc = c - d * 0.4142f, s = 7 * k;  // Inset corners: shorter by tan(22.5) * inset
    float     x0 = left + d, x1 = right - d, y0 = top + d, y1 = bottom - d, ys = y0 + (y1 - y0) * 0.38f;
    pax_vec2f inner[] = {{x0 + cc, y0},     {x1 - cc, y0},     {x1, y0 + cc},    {x1, y1 - cc}, {x1 - cc, y1},
                         {x0 + s + cc, y1}, {x0 + s, y1 - cc}, {x0 + s, ys + s}, {x0, ys},      {x0, y0 + cc}};
    pax_outline_shape(buffer, soft, 10, inner);

    float const tabs[] = {0.12f, 0.58f, 0.68f};  // Left: all three, right: the last two (A and B)
    for (int i = 0; i < 3; i++) {
        float y = top + (bottom - top) * tabs[i];
        pax_simple_rect(buffer, accent, left - 5 * k, y, 4 * k, 14 * k);
        if (i > 0) {
            pax_simple_rect(buffer, accent, right + k, y, 4 * k, 14 * k);
        }
    }
    pax_draw_tri(buffer, accent, left, bottom, left + c, bottom, left, bottom - c);
    pax_draw_tri(buffer, accent, right, bottom, right - c, bottom, right, bottom - c);

    for (int i = 0; i < 5; i++) {  // Hazard stripes
        float     sx = right - 22 * k, sw = 13 * k, sy = top + 34 * k + i * 17 * k, sh = 9 * k;
        pax_vec2f stripe[] = {{sx, sy + sw}, {sx + sw, sy}, {sx + sw, sy + sh}, {sx, sy + sw + sh}};
        pax_draw_shape(buffer, line, 4, stripe);
    }
    for (int i = 0; i < 6; i++) {  // Vent slots
        float y = bottom - c - 14 * k - i * 6 * k;
        pax_simple_rect(buffer, faint, left + 10 * k, y, 24 * k, 2 * k);
        pax_simple_rect(buffer, faint, right - 34 * k, y, 24 * k, 2 * k);
    }
    for (int i = 0; i < 3; i++) {  // Groups of three lines, top and bottom
        for (int side = -1; side <= 1; side += 2) {
            float x = side < 0 ? w / 2 - 180 * k : w / 2 + 70 * k;
            pax_simple_rect(buffer, soft, x, top + 8 * k + i * 4 * k, 110 * k, 1.5f * k);
            pax_simple_rect(buffer, soft, x, bottom - 8 * k - i * 4 * k, 110 * k, 1.5f * k);
        }
    }
}

// Drawing a pattern takes up to 100 ms, so it is drawn once into a buffer like the screen's (same size, format and
// orientation) and copied from there. It is drawn again when the pattern, the colors or the screen buffer change.
typedef struct {
    uint8_t           pattern;
    pax_col_t         background, foreground, accent;
    int               width, height;
    pax_buf_type_t    type;
    pax_orientation_t orientation;
    bool              reversed;
} cache_key_t;

static pax_buf_t   cache;
static bool        cache_valid;
static cache_key_t cache_key;

static void cache_free(void) {
    if (cache_valid) {
        pax_join();
        pax_buf_destroy(&cache);
        cache_valid = false;
    }
}

static bool cache_prepare(pax_buf_t* screen, gui_theme_t const* theme) {
    cache_key_t key;
    memset(&key, 0, sizeof(key));  // Padding too, for memcmp()
    key.pattern     = theme->background_pattern;
    key.background  = theme->palette.color_background;
    key.foreground  = theme->palette.color_foreground;
    key.accent      = theme->palette.color_highlight_primary;
    key.width       = pax_buf_get_width_raw(screen);
    key.height      = pax_buf_get_height_raw(screen);
    key.type        = pax_buf_get_type(screen);
    key.orientation = pax_buf_get_orientation(screen);
    key.reversed    = screen->reverse_endianness;
    if (cache_valid && memcmp(&key, &cache_key, sizeof(key)) == 0) {
        return true;
    }
    cache_free();
    if (pax_buf_type_info(key.type).bpp % 8 != 0 || !pax_buf_init(&cache, NULL, key.width, key.height, key.type)) {
        return false;
    }
    pax_buf_reversed(&cache, key.reversed);
    pax_buf_set_orientation(&cache, key.orientation);
    pax_background(&cache, key.background);
    if (key.pattern == GUI_BACKGROUND_CYBERDECK) {
        draw_cyberdeck(&cache, theme);
    } else {
        draw_hexagons(&cache, theme);
    }
    pax_join();
    cache_key   = key;
    cache_valid = true;
    return true;
}

// Copies whole rows with memcpy(): pax_blit_sized() copies pixel by pixel and is about four times slower here.
static void cache_copy(pax_buf_t* screen, pax_recti rect) {
    pax_recti      raw    = pax_recti_abs(pax_orient_det_recti(screen, rect));
    size_t         pixel  = pax_buf_type_info(cache_key.type).bpp / 8;
    size_t         stride = (size_t)cache_key.width * pixel;
    uint8_t*       dst    = pax_buf_get_pixels_rw(screen);
    uint8_t const* src    = pax_buf_get_pixels(&cache);
    pax_join();
    for (int row = raw.y; row < raw.y + raw.h; row++) {
        size_t offset = row * stride + raw.x * pixel;
        memcpy(dst + offset, src + offset, raw.w * pixel);
    }
    pax_mark_dirty2(screen, raw.x, raw.y, raw.w, raw.h);
}

void gui_background_fill(pax_buf_t* buffer, gui_theme_t const* theme, float x, float y, float w, float h) {
    if (theme->background_pattern == GUI_BACKGROUND_PLAIN) {
        cache_free();
    } else if (cache_prepare(buffer, theme)) {
        pax_recti clip = pax_get_clip(buffer);
        int       x0 = fmaxf(floorf(x), clip.x), y0 = fmaxf(floorf(y), clip.y);
        int       x1 = fminf(ceilf(x + w), clip.x + clip.w), y1 = fminf(ceilf(y + h), clip.y + clip.h);
        if (x1 > x0 && y1 > y0) {
            cache_copy(buffer, (pax_recti){x0, y0, x1 - x0, y1 - y0});
        }
        return;
    }
    pax_simple_rect(buffer, theme->palette.color_background, x, y, w, h);
}
