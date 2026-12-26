#include "badgelink_screen_capture.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "common/display.h"
#include "esp_log.h"
#include "pax_gfx.h"
#include "pax_orientation.h"
#include "spng.h"

static char const TAG[] = "badgelink_screen_capture";

// Convert row y of the buffer, as seen in its orientation, into 8-bit RGB.
static void read_row_rgb(pax_buf_t const* fb, int y, int width, uint8_t* out) {
    pax_vec2i first  = pax_orient_det_vec2i(fb, (pax_vec2i){0, y});
    pax_vec2i second = pax_orient_det_vec2i(fb, (pax_vec2i){1, y});
    int       index  = first.x + first.y * fb->width;
    int       step   = second.x + second.y * fb->width - index;

    for (int x = 0; x < width; x++, index += step) {
        pax_col_t col  = fb->buf2col(fb, fb->getter(fb, index));
        out[3 * x]     = col >> 16;
        out[3 * x + 1] = col >> 8;
        out[3 * x + 2] = col;
    }
}

bool badgelink_capture_screen(badgelink_screenshot_t* out) {
    if (!display_is_initialized()) {
        return false;
    }

    pax_buf_t* fb     = display_get_buffer();
    int        width  = pax_buf_get_width(fb);
    int        height = pax_buf_get_height(fb);

    uint8_t*  row = malloc(width * 3);
    spng_ctx* ctx = spng_ctx_new(SPNG_CTX_ENCODER);
    if (row == NULL || ctx == NULL) {
        free(row);
        spng_ctx_free(ctx);
        return false;
    }

    spng_set_option(ctx, SPNG_ENCODE_TO_BUFFER, 1);
    spng_set_option(ctx, SPNG_FILTER_CHOICE, SPNG_DISABLE_FILTERING);
    spng_set_option(ctx, SPNG_IMG_WINDOW_BITS, 13);
    spng_set_option(ctx, SPNG_IMG_MEM_LEVEL, 6);

    struct spng_ihdr ihdr = {
        .width      = width,
        .height     = height,
        .bit_depth  = 8,
        .color_type = SPNG_COLOR_TYPE_TRUECOLOR,
    };
    spng_set_ihdr(ctx, &ihdr);

    int err = spng_encode_image(ctx, NULL, 0, SPNG_FMT_PNG, SPNG_ENCODE_PROGRESSIVE | SPNG_ENCODE_FINALIZE);
    for (int y = 0; err == SPNG_OK && y < height; y++) {
        read_row_rgb(fb, y, width, row);
        err = spng_encode_row(ctx, row, width * 3);
    }
    free(row);

    void*  png     = NULL;
    size_t png_len = 0;
    if (err == SPNG_EOI) {
        png = spng_get_png_buffer(ctx, &png_len, &err);
    }
    spng_ctx_free(ctx);

    if (png == NULL) {
        ESP_LOGE(TAG, "Failed to encode screen contents as PNG: %s", spng_strerror(err));
        return false;
    }

    out->format = BADGELINK_IMAGE_FORMAT_PNG;
    out->width  = width;
    out->height = height;
    out->data   = png;
    out->size   = png_len;
    return true;
}
