// SPDX-License-Identifier: MIT

#include "host_png.h"
#include <stdio.h>
#include <stdlib.h>
#include "spng.h"

bool host_png_write(const char* path, const uint8_t* rgb, size_t width, size_t height) {
    FILE* file = fopen(path, "wb");
    if (file == NULL) {
        return false;
    }
    spng_ctx*        ctx  = spng_ctx_new(SPNG_CTX_ENCODER);
    struct spng_ihdr ihdr = {
        .width      = width,
        .height     = height,
        .bit_depth  = 8,
        .color_type = SPNG_COLOR_TYPE_TRUECOLOR,
    };
    bool ok = spng_set_png_file(ctx, file) == 0 && spng_set_ihdr(ctx, &ihdr) == 0 &&
              spng_encode_image(ctx, rgb, width * height * 3, SPNG_FMT_PNG, SPNG_ENCODE_FINALIZE) == 0;
    spng_ctx_free(ctx);
    fclose(file);
    return ok;
}

uint8_t* host_png_read(const char* path, size_t* out_width, size_t* out_height) {
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    spng_ctx*        ctx    = spng_ctx_new(0);
    struct spng_ihdr ihdr   = {0};
    size_t           size   = 0;
    uint8_t*         pixels = NULL;
    if (spng_set_png_file(ctx, file) == 0 && spng_get_ihdr(ctx, &ihdr) == 0 &&
        spng_decoded_image_size(ctx, SPNG_FMT_RGB8, &size) == 0) {
        pixels = malloc(size);
        if (pixels != NULL && spng_decode_image(ctx, pixels, size, SPNG_FMT_RGB8, 0) != 0) {
            free(pixels);
            pixels = NULL;
        }
    }
    spng_ctx_free(ctx);
    fclose(file);
    if (pixels != NULL) {
        *out_width  = ihdr.width;
        *out_height = ihdr.height;
    }
    return pixels;
}
