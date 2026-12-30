#include "common/display.h"
#include <stdlib.h>
#include <string.h>
#include "bsp/display.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "hal/lcd_types.h"
#include "pax_codecs.h"
#include "pax_gfx.h"
#include "pax_types.h"
#include "sdkconfig.h"

#if defined(CONFIG_BSP_TARGET_TANMATSU) || defined(CONFIG_BSP_TARGET_ESP32_P4_FUNCTION_EV_BOARD)
#define DSI_PANEL
#endif

#ifdef DSI_PANEL
#include "esp_lcd_mipi_dsi.h"
#endif

static size_t                     display_h_res        = 0;
static size_t                     display_v_res        = 0;
static bsp_display_color_format_t display_color_format = 0;
static bsp_display_endianness_t   display_data_endian  = 0;
static pax_buf_t                  fb                   = {0};

#if defined(CONFIG_BSP_TARGET_KAMI)
static pax_col_t palette[] = {0xffffffff, 0xff000000, 0xffff0000};  // white, black, red
#endif

#if CONFIG_ENABLE_LAUNCHERPLUGINS
// Display framebuffer returned by `asp_disp_get_fb`.
extern uint8_t*   asp_disp_fb;
// PAX buffer returned by `asp_disp_get_pax_buf`.
extern pax_buf_t* asp_disp_pax_buf;
#endif

esp_err_t display_init(void) {
    esp_err_t res =
        bsp_display_get_parameters(&display_h_res, &display_v_res, &display_color_format, &display_data_endian);
    if (res != ESP_OK) {
        return res;
    }

    // Convert ESP-IDF color format into PAX buffer type
    pax_buf_type_t format = PAX_BUF_24_888RGB;
    switch (display_color_format) {
        case BSP_DISPLAY_COLOR_FORMAT_1_PAL:
            format = PAX_BUF_1_PAL;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_2_PAL:
            format = PAX_BUF_2_PAL;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_4_PAL:
            format = PAX_BUF_4_PAL;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_8_PAL:
            format = PAX_BUF_8_PAL;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_16_PAL:
            format = PAX_BUF_16_PAL;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_1_GREY:
            format = PAX_BUF_1_GREY;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_2_GREY:
            format = PAX_BUF_2_GREY;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_4_GREY:
            format = PAX_BUF_4_GREY;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_8_GREY:
            format = PAX_BUF_8_GREY;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_8_332RGB:
            format = PAX_BUF_8_332RGB;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_16_565RGB:
            format = PAX_BUF_16_565RGB;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_4_1111ARGB:
            format = PAX_BUF_4_1111ARGB;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_8_2222ARGB:
            format = PAX_BUF_8_2222ARGB;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_16_4444ARGB:
            format = PAX_BUF_16_4444ARGB;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_24_888RGB:
            format = PAX_BUF_24_888RGB;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_32_8888ARGB:
            format = PAX_BUF_32_8888ARGB;
            break;
        case BSP_DISPLAY_COLOR_FORMAT_18_666RGB:
        default:
            return ESP_FAIL;
    }

    // Convert BSP display rotation format into PAX orientation type
    bsp_display_rotation_t display_rotation = bsp_display_get_default_rotation();
    pax_orientation_t      orientation      = PAX_O_UPRIGHT;
    switch (display_rotation) {
        case BSP_DISPLAY_ROTATION_90:
            orientation = PAX_O_ROT_CCW;
            break;
        case BSP_DISPLAY_ROTATION_180:
            orientation = PAX_O_ROT_HALF;
            break;
        case BSP_DISPLAY_ROTATION_270:
            orientation = PAX_O_ROT_CW;
            break;
        case BSP_DISPLAY_ROTATION_0:
        default:
            orientation = PAX_O_UPRIGHT;
            break;
    }

    pax_buf_init(&fb, NULL, display_h_res, display_v_res, format);
    pax_buf_reversed(&fb, display_data_endian == BSP_DISPLAY_ENDIAN_BIG);

#if defined(CONFIG_BSP_TARGET_KAMI)
    fb.palette      = palette;
    fb.palette_size = sizeof(palette) / sizeof(pax_col_t);
#endif

    pax_buf_set_orientation(&fb, orientation);

    // E-paper displays: the menus always use partial refreshes (no flashing). Displays without
    // refresh modes report ESP_ERR_NOT_SUPPORTED, which is fine.
    bsp_display_set_refresh_mode(BSP_DISPLAY_REFRESH_MODE_PARTIAL);

#if CONFIG_ENABLE_LAUNCHERPLUGINS
    asp_disp_fb      = pax_buf_get_pixels_rw(&fb);
    asp_disp_pax_buf = &fb;
#endif

    return ESP_OK;
}

pax_buf_t* display_get_buffer(void) {
    return &fb;
}

esp_err_t display_blit_buffer(pax_buf_t* fb) {
    pax_join();
    return bsp_display_blit(0, 0, display_h_res, display_v_res, pax_buf_get_pixels(fb));
}

esp_err_t display_blit(void) {
    return display_blit_buffer(&fb);
}

bool display_is_initialized(void) {
    return pax_buf_get_width(&fb) > 0;
}

bool display_is_epaper(void) {
#if defined(CONFIG_BSP_TARGET_KAMI) || defined(CONFIG_BSP_TARGET_CDC_BADGE)
    return true;
#else
    return false;
#endif
}

static bool display_is_palette(void) {
    return display_is_initialized() && pax_buf_type_info(fb.type).fmt_type == PAX_BUF_SUBTYPE_PALETTE;
}

bool display_has_color(void) {
    if (display_is_epaper()) {
        return false;
    }
    return !display_is_initialized() || pax_buf_type_info(fb.type).fmt_type == PAX_BUF_SUBTYPE_COLOR;
}

bool display_image_init(pax_buf_t* image, int width, int height) {
    if (!display_is_palette()) {
        return pax_buf_init(image, NULL, width, height, PAX_BUF_32_8888ARGB);
    }
    if (!pax_buf_init(image, NULL, width, height, fb.type)) {
        return false;
    }
    pax_buf_set_palette_rom(image, fb.palette, fb.palette_size);
    return true;
}

bool display_image_decode_png_fd(pax_buf_t* image, FILE* fd) {
    if (!display_is_palette()) {
        return pax_decode_png_fd(image, fd, PAX_BUF_32_8888ARGB, 0);
    }
    pax_png_info_t info;
    if (!pax_info_png_fd(&info, fd) || fseek(fd, 0, SEEK_SET) != 0 ||
        !display_image_init(image, info.width, info.height)) {
        return false;
    }
    if (!pax_insert_png_fd(image, fd, 0, 0, 0)) {
        pax_buf_destroy(image);
        return false;
    }
    return true;
}

bool display_image_decode_png_buf(pax_buf_t* image, void const* png, size_t png_len) {
    if (!display_is_palette()) {
        return pax_decode_png_buf(image, png, png_len, PAX_BUF_32_8888ARGB, 0);
    }
    pax_png_info_t info;
    if (!pax_info_png_buf(&info, png, png_len) || !display_image_init(image, info.width, info.height)) {
        return false;
    }
    if (!pax_insert_png_buf(image, png, png_len, 0, 0, 0)) {
        pax_buf_destroy(image);
        return false;
    }
    return true;
}

void display_image_move_to_spiram(pax_buf_t* image) {
    if (!image->do_free) {
        return;
    }
    size_t size =
        pax_buf_calc_size_dynamic(pax_buf_get_width_raw(image), pax_buf_get_height_raw(image), pax_buf_get_type(image));
    void* mem = heap_caps_aligned_alloc(64, (size + 63) & ~(size_t)63, MALLOC_CAP_SPIRAM);
    if (mem == NULL) {
        return;
    }
    memcpy(mem, pax_buf_get_pixels(image), size);
    free(image->buf);
    image->buf = mem;
}
