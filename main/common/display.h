#pragma once

#include <stdbool.h>
#include <stdio.h>
#include "esp_err.h"
#include "pax_types.h"

esp_err_t  display_init(void);
pax_buf_t* display_get_buffer(void);
esp_err_t  display_blit_buffer(pax_buf_t* fb);
esp_err_t  display_blit(void);
bool       display_is_initialized(void);
bool       display_is_epaper(void);
bool       display_has_color(void);  // A full-color display (not e-paper, not a palette or grey frame buffer)

// Images that are drawn on the framebuffer. On palette displays (kami) they use the framebuffer's type and palette, so
// they are copied as-is: PAX doesn't map other colors onto a palette when it draws them. Elsewhere they are ARGB8888.
// Initialize an empty image: palette index 0 (the background) on palette displays, transparent elsewhere.
bool display_image_init(pax_buf_t* image, int width, int height);
// Decode a PNG into an image; on palette displays its colors are mapped onto the closest palette colors.
bool display_image_decode_png_fd(pax_buf_t* image, FILE* fd);
bool display_image_decode_png_buf(pax_buf_t* image, void const* png, size_t png_len);
// Move the pixels of an image to PSRAM; they stay where they are when there is no PSRAM.
void display_image_move_to_spiram(pax_buf_t* image);
