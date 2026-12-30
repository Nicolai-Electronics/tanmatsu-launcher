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

// Drawing the pattern takes about 100 ms, so it is drawn once into a buffer like the screen's (same size, format and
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
    draw_hexagons(&cache, theme);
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
