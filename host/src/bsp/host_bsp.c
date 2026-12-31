// SPDX-License-Identifier: MIT
// Board support package for the host. Every target the launcher builds for is described by the same parameters its
// real BSP reports (panel size, color format, endianness, rotation, on-screen keyboard), so the launcher renders the
// same pixels as on the device.

#include <stdlib.h>
#include <string.h>
#include "badge_bsp_input_hooks.h"
#include "bsp/audio.h"
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/i2c.h"
#include "bsp/input.h"
#include "bsp/led.h"
#include "bsp/orientation.h"
#include "bsp/power.h"
#include "bsp/rtc.h"
#include "bsp/storage.h"
#include "bsp/usb_device.h"
#include "common/display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host.h"
#include "pax_gfx.h"
#include "sdkconfig.h"

void bsp_input_hooks_initialize(void);
void host_sched_set_input_queue(QueueHandle_t queue);

typedef struct {
    host_display_info_t        info;
    bsp_display_color_format_t color_format;
    bsp_display_endianness_t   endianness;
    bsp_display_rotation_t     rotation;
    bool                       needs_on_screen_keyboard;
    const char*                manufacturer;
    uint32_t                   led_count;
    bool                       has_sd_card;
} host_target_t;

static const host_target_t target = {
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    .info                     = {"Tanmatsu", 480, 800, 800, 480, 24},
    .color_format             = BSP_DISPLAY_COLOR_FORMAT_24_888RGB,
    .endianness               = BSP_DISPLAY_ENDIAN_LITTLE,
    .rotation                 = BSP_DISPLAY_ROTATION_270,
    .needs_on_screen_keyboard = false,
    .manufacturer             = "Nicolai Electronics",
    .led_count                = 6,
    .has_sd_card              = true,
#elif defined(CONFIG_BSP_TARGET_MCH2022)
    .info                     = {"MCH2022", 320, 240, 320, 240, 16},
    .color_format             = BSP_DISPLAY_COLOR_FORMAT_16_565RGB,
    .endianness               = BSP_DISPLAY_ENDIAN_BIG,
    .rotation                 = BSP_DISPLAY_ROTATION_0,
    .needs_on_screen_keyboard = true,
    .manufacturer             = "Badge.Team",
    .led_count                = 5,
    .has_sd_card              = true,
#elif defined(CONFIG_BSP_TARGET_KAMI)
    .info                     = {"Kami", 128, 296, 296, 128, 2},
    .color_format             = BSP_DISPLAY_COLOR_FORMAT_2_PAL,
    .endianness               = BSP_DISPLAY_ENDIAN_LITTLE,
    .rotation                 = BSP_DISPLAY_ROTATION_270,
    .needs_on_screen_keyboard = true,
    .manufacturer             = "Nicolai Electronics",
    .led_count                = 6,
    .has_sd_card              = false,
#elif defined(CONFIG_BSP_TARGET_HACKADAY2025)
    .info                     = {"Supercon 2025 badge", 142, 428, 428, 142, 16},
    .color_format             = BSP_DISPLAY_COLOR_FORMAT_16_565RGB,
    .endianness               = BSP_DISPLAY_ENDIAN_BIG,
    .rotation                 = BSP_DISPLAY_ROTATION_90,
    .needs_on_screen_keyboard = false,
    .manufacturer             = "Hackaday",
    .led_count                = 0,
    .has_sd_card              = false,
#elif defined(CONFIG_BSP_TARGET_ESP32_P4_FUNCTION_EV_BOARD)
    .info                     = {"ESP32-P4 Function EV board", 1024, 600, 1024, 600, 24},
    .color_format             = BSP_DISPLAY_COLOR_FORMAT_24_888RGB,
    .endianness               = BSP_DISPLAY_ENDIAN_LITTLE,
    .rotation                 = BSP_DISPLAY_ROTATION_0,
    .needs_on_screen_keyboard = true,
    .manufacturer             = "Espressif",
    .led_count                = 0,
    .has_sd_card              = true,
#else
#error "The host build does not know this BSP target yet: add it to host/src/bsp/host_bsp.c"
#endif
};

// ---- Device --------------------------------------------------------------------------------------------------------

static QueueHandle_t input_queue = NULL;
static uint8_t*      frame       = NULL;  // Copy of the last blitted frame, in the panel's own format
static size_t        frame_size  = 0;

esp_err_t bsp_device_initialize(const bsp_configuration_t* configuration) {
    (void)configuration;
    frame_size = (target.info.panel_width * target.info.panel_height * target.info.bits_per_pixel + 7) / 8;
    frame      = calloc(1, frame_size);
    input_queue = xQueueCreate(32, sizeof(bsp_input_event_t));
    host_sched_set_input_queue(input_queue);
    bsp_input_hooks_initialize();
    return frame != NULL && input_queue != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t bsp_device_get_name(char* output, uint8_t buffer_length) {
    if (output == NULL) return ESP_ERR_INVALID_ARG;
    strlcpy(output, target.info.name, buffer_length);
    return ESP_OK;
}

esp_err_t bsp_device_get_manufacturer(char* output, uint8_t buffer_length) {
    if (output == NULL) return ESP_ERR_INVALID_ARG;
    strlcpy(output, target.manufacturer, buffer_length);
    return ESP_OK;
}

bool bsp_device_get_initialized_without_coprocessor(void) {
    return false;
}

void bsp_device_restart_to_launcher(void) {
    exit(0);
}

const host_display_info_t* host_display_get_info(void) {
    return &target.info;
}

// ---- Display -------------------------------------------------------------------------------------------------------

static uint8_t backlight = 100;
static uint8_t vcom      = 0;

esp_err_t bsp_display_get_parameters(size_t* h_res, size_t* v_res, bsp_display_color_format_t* color_fmt,
                                     bsp_display_endianness_t* data_endian) {
    if (h_res) *h_res = target.info.panel_width;
    if (v_res) *v_res = target.info.panel_height;
    if (color_fmt) *color_fmt = target.color_format;
    if (data_endian) *data_endian = target.endianness;
    return ESP_OK;
}

esp_err_t bsp_display_get_panel(esp_lcd_panel_handle_t* panel) {
    (void)panel;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_display_get_panel_io(esp_lcd_panel_io_handle_t* io) {
    (void)io;
    return ESP_ERR_NOT_SUPPORTED;
}

bsp_display_rotation_t bsp_display_get_default_rotation() {
    return target.rotation;
}

esp_err_t bsp_display_get_backlight_brightness(uint8_t* out_percentage) {
    if (out_percentage == NULL) return ESP_ERR_INVALID_ARG;
    *out_percentage = backlight;
    return ESP_OK;
}

esp_err_t bsp_display_set_backlight_brightness(uint8_t percentage) {
    backlight = percentage;
    return ESP_OK;
}

esp_err_t bsp_display_set_tearing_effect_mode(bsp_display_te_mode_t mode) {
    (void)mode;
    return ESP_OK;
}

esp_err_t bsp_display_get_tearing_effect_mode(bsp_display_te_mode_t* mode) {
    if (mode) *mode = BSP_DISPLAY_TE_DISABLED;
    return ESP_OK;
}

esp_err_t bsp_display_get_tearing_effect_semaphore(SemaphoreHandle_t* semaphore) {
    (void)semaphore;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_display_blit(size_t x_start, size_t y_start, size_t x_end, size_t y_end, const void* buffer) {
    if (frame == NULL || buffer == NULL) return ESP_ERR_INVALID_STATE;
    if (x_start != 0 || y_start != 0 || x_end != target.info.panel_width || y_end != target.info.panel_height) {
        return ESP_ERR_NOT_SUPPORTED;  // The launcher only blits whole frames
    }
    memcpy(frame, buffer, frame_size);
    host_frontend_display_updated();
    return ESP_OK;
}

esp_err_t bsp_display_wait(uint32_t timeout_ms) {
    (void)timeout_ms;
    return ESP_OK;
}

bool bsp_display_get_busy(void) {
    return false;
}

esp_err_t bsp_display_interrupt(void) {
    return ESP_OK;
}

esp_err_t bsp_display_get_framebuffer(uint8_t** out_framebuffer_ptr) {
    (void)out_framebuffer_ptr;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_display_get_framebuffer_n(uint8_t buffer, uint8_t** out_framebuffer_ptr) {
    (void)buffer;
    (void)out_framebuffer_ptr;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_display_get_vcom(uint8_t* out_vcom) {
    if (out_vcom == NULL) return ESP_ERR_INVALID_ARG;
    *out_vcom = vcom;
    return ESP_OK;
}

esp_err_t bsp_display_get_vcom_default(uint8_t* out_vcom) {
    if (out_vcom == NULL) return ESP_ERR_INVALID_ARG;
    *out_vcom = 0;
    return ESP_OK;
}

esp_err_t bsp_display_set_vcom(uint8_t value) {
    vcom = value;
    return ESP_OK;
}

// Refresh modes (e-paper): remembered, the PC window always shows the frame as drawn
static bsp_display_refresh_mode_t refresh_mode = BSP_DISPLAY_REFRESH_MODE_AUTO;

esp_err_t bsp_display_set_refresh_mode(bsp_display_refresh_mode_t mode) {
    refresh_mode = mode;
    return ESP_OK;
}

esp_err_t bsp_display_get_refresh_mode(bsp_display_refresh_mode_t* out_mode) {
    if (out_mode == NULL) return ESP_ERR_INVALID_ARG;
    *out_mode = refresh_mode;
    return ESP_OK;
}

esp_err_t bsp_display_set_next_refresh_mode(bsp_display_refresh_mode_t mode) {
    (void)mode;
    return ESP_OK;
}

void host_display_get_rgb(uint8_t* out_rgb) {
    // Read the frame back through pax with the format, palette and orientation the launcher drew it with.
    pax_buf_t* launcher_buf = display_get_buffer();
    pax_buf_t  view         = {0};
    pax_buf_init(&view, frame, target.info.panel_width, target.info.panel_height, pax_buf_get_type(launcher_buf));
    pax_buf_reversed(&view, target.endianness == BSP_DISPLAY_ENDIAN_BIG);
    size_t           palette_size = 0;
    pax_col_t const* palette      = pax_buf_get_palette(launcher_buf, &palette_size);
    if (palette != NULL) {
        pax_buf_set_palette_rom(&view, palette, palette_size);
    }
    pax_buf_set_orientation(&view, pax_buf_get_orientation(launcher_buf));
    for (size_t y = 0; y < target.info.ui_height; y++) {
        for (size_t x = 0; x < target.info.ui_width; x++) {
            pax_col_t color = pax_get_pixel(&view, x, y);
            uint8_t*  out   = out_rgb + 3 * (y * target.info.ui_width + x);
            out[0]          = color >> 16;
            out[1]          = color >> 8;
            out[2]          = color;
        }
    }
    pax_buf_destroy(&view);
}

// ---- Input ---------------------------------------------------------------------------------------------------------

static bool    navigation_state[BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN + 1] = {0};
static uint8_t keyboard_backlight                                         = 100;

void host_input_push(const bsp_input_event_t* event) {
    bsp_input_event_t copy = *event;
    if (copy.type == INPUT_EVENT_TYPE_NAVIGATION &&
        copy.args_navigation.key < sizeof(navigation_state) / sizeof(navigation_state[0])) {
        navigation_state[copy.args_navigation.key] = copy.args_navigation.state;
    }
    if (bsp_input_hooks_process(&copy)) {
        return;
    }
    xQueueSend(input_queue, &copy, 0);
}

// Like the BSP (common/badge_bsp_input_inject.c): offered to the input hooks first, then queued
esp_err_t bsp_input_inject_event(bsp_input_event_t* event) {
    if (event == NULL) return ESP_ERR_INVALID_ARG;
    bsp_input_event_t copy = *event;
    if (bsp_input_hooks_process(&copy)) return ESP_OK;
    return xQueueSend(input_queue, &copy, 0) == pdTRUE ? ESP_OK : ESP_FAIL;
}

esp_err_t bsp_input_get_queue(QueueHandle_t* out_queue) {
    if (out_queue == NULL) return ESP_ERR_INVALID_ARG;
    if (input_queue == NULL) return ESP_ERR_INVALID_STATE;
    *out_queue = input_queue;
    return ESP_OK;
}

bool bsp_input_needs_on_screen_keyboard(void) {
    return target.needs_on_screen_keyboard;
}

esp_err_t bsp_input_get_backlight_brightness(uint8_t* out_percentage) {
    if (out_percentage == NULL) return ESP_ERR_INVALID_ARG;
    *out_percentage = keyboard_backlight;
    return ESP_OK;
}

esp_err_t bsp_input_set_backlight_brightness(uint8_t percentage) {
    keyboard_backlight = percentage;
    return ESP_OK;
}

esp_err_t bsp_input_read_navigation_key(bsp_input_navigation_key_t key, bool* out_state) {
    if (out_state == NULL || key >= sizeof(navigation_state) / sizeof(navigation_state[0])) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_state = navigation_state[key];
    return ESP_OK;
}

esp_err_t bsp_input_read_scancode(bsp_input_scancode_t key, bool* out_state) {
    (void)key;
    if (out_state == NULL) return ESP_ERR_INVALID_ARG;
    *out_state = false;
    return ESP_OK;
}

esp_err_t bsp_input_read_action(bsp_input_action_type_t action, bool* out_state) {
    (void)action;
    if (out_state == NULL) return ESP_ERR_INVALID_ARG;
    *out_state = false;
    return ESP_OK;
}

esp_err_t bsp_input_get_touch_coordinates(uint16_t* out_x, uint16_t* out_y, uint16_t* out_strength,
                                          uint8_t* out_count, uint8_t max_count) {
    (void)out_x;
    (void)out_y;
    (void)out_strength;
    (void)max_count;
    if (out_count) *out_count = 0;
    return ESP_ERR_NOT_SUPPORTED;
}

// ---- Power ---------------------------------------------------------------------------------------------------------

static bsp_radio_state_t radio_state    = BSP_POWER_RADIO_STATE_APPLICATION;
static bool              usb_host_boost = false;
static bool              power_supply   = true;
static bool              charging       = false;
static double            battery_level  = 80.0;

void host_bsp_set_power_supply_present(bool present) {
    power_supply = present;
}

void host_bsp_set_charging(bool enabled) {
    charging = enabled;
}

void host_bsp_set_battery_percentage(double percentage) {
    battery_level = percentage;
}

esp_err_t bsp_power_get_battery_information(bsp_power_battery_information_t* out_information) {
    if (out_information == NULL) return ESP_ERR_INVALID_ARG;
    *out_information = (bsp_power_battery_information_t){
        .type                     = "Li-ion",
        .power_supply_available   = power_supply,
        .battery_available        = true,
        .charging_disabled        = false,
        .battery_charging         = power_supply && charging,
        .maximum_charging_current = 500,
        .current_charging_current = power_supply && charging ? 480 : 0,
        .voltage                  = 4000,
        .charging_target_voltage  = 4200,
        .remaining_percentage     = battery_level,
    };
    return ESP_OK;
}

esp_err_t bsp_power_get_battery_voltage(uint16_t* out_millivolt) {
    if (out_millivolt == NULL) return ESP_ERR_INVALID_ARG;
    *out_millivolt = 4000;
    return ESP_OK;
}

esp_err_t bsp_power_get_system_voltage(uint16_t* out_millivolt) {
    if (out_millivolt == NULL) return ESP_ERR_INVALID_ARG;
    *out_millivolt = 4100;
    return ESP_OK;
}

esp_err_t bsp_power_get_input_voltage(uint16_t* out_millivolt) {
    if (out_millivolt == NULL) return ESP_ERR_INVALID_ARG;
    *out_millivolt = 5000;
    return ESP_OK;
}

esp_err_t bsp_power_get_charging_configuration(bool* out_disabled, uint16_t* out_current) {
    if (out_disabled) *out_disabled = false;
    if (out_current) *out_current = 500;
    return ESP_OK;
}

esp_err_t bsp_power_configure_charging(bool disable, uint16_t current) {
    (void)disable;
    (void)current;
    return ESP_OK;
}

esp_err_t bsp_power_get_usb_host_boost_enabled(bool* out_enabled) {
    if (out_enabled == NULL) return ESP_ERR_INVALID_ARG;
    *out_enabled = usb_host_boost;
    return ESP_OK;
}

esp_err_t bsp_power_set_usb_host_boost_enabled(bool enable) {
    usb_host_boost = enable;
    return ESP_OK;
}

esp_err_t bsp_power_get_radio_state(bsp_radio_state_t* out_state) {
    if (out_state == NULL) return ESP_ERR_INVALID_ARG;
    *out_state = radio_state;
    return ESP_OK;
}

esp_err_t bsp_power_set_radio_state(bsp_radio_state_t state) {
    radio_state = state;
    return ESP_OK;
}

esp_err_t bsp_power_off(bool enable_alarm_wakeup) {
    (void)enable_alarm_wakeup;
    exit(0);
}

// ---- LEDs ----------------------------------------------------------------------------------------------------------

static uint8_t led_brightness = 100;
static bool    led_automatic  = true;

esp_err_t bsp_led_write(const uint8_t* data, uint32_t length) {
    (void)data;
    (void)length;
    return ESP_OK;
}

esp_err_t bsp_led_set_brightness(uint8_t percentage) {
    led_brightness = percentage;
    return ESP_OK;
}

esp_err_t bsp_led_get_brightness(uint8_t* out_percentage) {
    if (out_percentage == NULL) return ESP_ERR_INVALID_ARG;
    *out_percentage = led_brightness;
    return ESP_OK;
}

esp_err_t bsp_led_set_mode(bool automatic) {
    led_automatic = automatic;
    return ESP_OK;
}

esp_err_t bsp_led_get_mode(bool* out_automatic) {
    if (out_automatic == NULL) return ESP_ERR_INVALID_ARG;
    *out_automatic = led_automatic;
    return ESP_OK;
}

esp_err_t bsp_led_send(void) {
    return ESP_OK;
}

esp_err_t bsp_led_clear(void) {
    return ESP_OK;
}

esp_err_t bsp_led_set_pixel(uint32_t index, uint32_t color) {
    (void)color;
    return index < target.led_count ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t bsp_led_set_pixel_rgb(uint32_t index, uint8_t red, uint8_t green, uint8_t blue) {
    return bsp_led_set_pixel(index, ((uint32_t)red << 16) | ((uint32_t)green << 8) | blue);
}

esp_err_t bsp_led_set_pixel_rgbw(uint32_t index, uint8_t red, uint8_t green, uint8_t blue, uint8_t white) {
    (void)white;
    return bsp_led_set_pixel_rgb(index, red, green, blue);
}

esp_err_t bsp_led_set_pixel_hsv(uint32_t index, uint16_t hue, uint8_t saturation, uint8_t value) {
    (void)hue;
    (void)saturation;
    (void)value;
    return bsp_led_set_pixel(index, 0);
}

esp_err_t bsp_led_get_count(uint32_t* out_count) {
    if (out_count == NULL) return ESP_ERR_INVALID_ARG;
    *out_count = target.led_count;
    return ESP_OK;
}

// ---- RTC: the wall clock is the host's virtual clock (compat/host_time.c) ------------------------------------------

#include <sys/time.h>
#include <time.h>

esp_err_t bsp_rtc_get_time(uint32_t* value) {
    if (value == NULL) return ESP_ERR_INVALID_ARG;
    *value = (uint32_t)time(NULL);
    return ESP_OK;
}

esp_err_t bsp_rtc_set_time(uint32_t value) {
    struct timeval tv = {.tv_sec = value, .tv_usec = 0};
    settimeofday(&tv, NULL);
    return ESP_OK;
}

esp_err_t bsp_rtc_update_time(void) {
    return ESP_OK;
}

esp_err_t bsp_rtc_get_alarm(uint32_t* value) {
    if (value == NULL) return ESP_ERR_INVALID_ARG;
    *value = 0;
    return ESP_OK;
}

esp_err_t bsp_rtc_set_alarm(uint32_t value) {
    (void)value;
    return ESP_OK;
}

// ---- Storage -------------------------------------------------------------------------------------------------------

static bool sd_card_present = false;

void host_bsp_set_sd_card_present(bool present) {
    sd_card_present = present;
}

bool bsp_storage_get_supported(bsp_storage_type_t type) {
    return type == BSP_STORAGE_TYPE_INTERNAL || target.has_sd_card;
}

bsp_storage_status_t bsp_storage_get_status(bsp_storage_type_t type) {
    if (type == BSP_STORAGE_TYPE_INTERNAL) return BSP_STORAGE_STATUS_MOUNTED;
    if (!target.has_sd_card) return BSP_STORAGE_STATUS_NOT_SUPPORTED;
    return sd_card_present ? BSP_STORAGE_STATUS_MOUNTED : BSP_STORAGE_STATUS_NOT_PRESENT;
}

esp_err_t bsp_storage_mount(bsp_storage_type_t type, const char* mountpoint) {
    (void)mountpoint;
    return bsp_storage_get_status(type) == BSP_STORAGE_STATUS_MOUNTED ? ESP_OK : ESP_FAIL;
}

esp_err_t bsp_storage_mount_advanced(bsp_storage_type_t type, const char* mountpoint, int max_files,
                                     bool format_if_mount_failed) {
    (void)max_files;
    (void)format_if_mount_failed;
    return bsp_storage_mount(type, mountpoint);
}

esp_err_t bsp_storage_unmount(bsp_storage_type_t type) {
    (void)type;
    return ESP_OK;
}

esp_err_t bsp_storage_get_mounted(bsp_storage_type_t type, bool* out_mounted) {
    if (out_mounted == NULL) return ESP_ERR_INVALID_ARG;
    *out_mounted = bsp_storage_get_status(type) == BSP_STORAGE_STATUS_MOUNTED;
    return ESP_OK;
}

esp_err_t bsp_storage_get_mountpoint(bsp_storage_type_t type, char* out_mountpoint, size_t max_length) {
    if (out_mountpoint == NULL) return ESP_ERR_INVALID_ARG;
    strlcpy(out_mountpoint, type == BSP_STORAGE_TYPE_INTERNAL ? "/int" : "/sd", max_length);
    return ESP_OK;
}

esp_err_t bsp_storage_format(bsp_storage_type_t type) {
    (void)type;
    return ESP_ERR_NOT_SUPPORTED;
}

// ---- USB, orientation, I2C, audio ----------------------------------------------------------------------------------

static bsp_usb_mode_t usb_mode = BSP_USB_MODE_DEBUG;

esp_err_t bsp_usb_device_mode_set(bsp_usb_mode_t mode) {
    usb_mode = mode;
    return ESP_OK;
}

bsp_usb_mode_t bsp_usb_device_mode_get(void) {
    return usb_mode;
}

esp_err_t bsp_orientation_enable_gyroscope(void) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_orientation_disable_gyroscope(void) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_orientation_enable_accelerometer(void) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_orientation_disable_accelerometer(void) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_orientation_get(bool* out_gyro_ready, bool* out_accel_ready, float* out_gyro_x, float* out_gyro_y,
                              float* out_gyro_z, float* out_accel_x, float* out_accel_y, float* out_accel_z) {
    (void)out_gyro_x;
    (void)out_gyro_y;
    (void)out_gyro_z;
    (void)out_accel_x;
    (void)out_accel_y;
    (void)out_accel_z;
    if (out_gyro_ready) *out_gyro_ready = false;
    if (out_accel_ready) *out_accel_ready = false;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_i2c_primary_bus_get_handle(i2c_master_bus_handle_t* handle) {
    if (handle) *handle = NULL;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_i2c_primary_bus_get_semaphore(SemaphoreHandle_t* semaphore) {
    (void)semaphore;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_i2c_primary_bus_claim(void) {
    return ESP_OK;
}

esp_err_t bsp_i2c_primary_bus_release(void) {
    return ESP_OK;
}

static float audio_volume = 50.0f;

esp_err_t bsp_audio_set_rate(uint32_t rate) {
    (void)rate;
    return ESP_OK;
}

esp_err_t bsp_audio_get_volume(float* out_percentage) {
    if (out_percentage == NULL) return ESP_ERR_INVALID_ARG;
    *out_percentage = audio_volume;
    return ESP_OK;
}

esp_err_t bsp_audio_set_volume(float percentage) {
    audio_volume = percentage;
    return ESP_OK;
}

esp_err_t bsp_audio_set_amplifier(bool enable) {
    (void)enable;
    return ESP_OK;
}

esp_err_t bsp_audio_set_amplifier_force(bool force) {
    (void)force;
    return ESP_OK;
}

esp_err_t bsp_audio_get_i2s_handle(i2s_chan_handle_t* out_handle) {
    (void)out_handle;
    return ESP_ERR_NOT_SUPPORTED;
}
