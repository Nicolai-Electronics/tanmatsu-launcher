// SPDX-License-Identifier: MIT
// Internal interface of the host platform: shared by the compat layer, the host BSP and the two front ends
// (gui_test.c: headless and scripted, sim.c: interactive SDL window).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp/input.h"

// ---- Virtual clock (compat/host_time.c) ----------------------------------------------------------------------------
// All launcher time (esp_timer, FreeRTOS ticks, time(), gettimeofday()) comes from this clock.
// In headless mode it only advances when the launcher waits (vTaskDelay, queue timeouts), so runs are repeatable.
// In real-time mode (the simulator) it follows the host's monotonic clock.

void     host_time_init(bool real_time, int64_t epoch_seconds);
uint64_t host_time_us(void);              // Microseconds since start
void     host_time_advance_us(uint64_t);  // Headless: move the clock forward. Real time: sleep.
bool     host_time_is_real_time(void);

// ---- Front end (implemented by gui_test.c or sim.c) ----------------------------------------------------------------

// Called when the launcher waits for input on an empty input queue. Push events with host_input_push(), or let time
// pass with host_time_advance_us(). Must return once an event was pushed or timeout_us has passed
// (UINT64_MAX: no timeout).
void host_frontend_wait_input(uint64_t timeout_us);

// Called after every blit to the display.
void host_frontend_display_updated(void);

// ---- Host BSP (bsp/host_bsp.c) -------------------------------------------------------------------------------------

typedef struct {
    const char* name;           // Device name, as the BSP reports it
    size_t      panel_width;    // Panel resolution, before rotation
    size_t      panel_height;
    size_t      ui_width;       // Resolution as the UI sees it, after rotation
    size_t      ui_height;
    int         bits_per_pixel;
} host_display_info_t;

const host_display_info_t* host_display_get_info(void);

// Convert the last blitted frame to 24-bit RGB (ui_width x ui_height, rotated as the user sees it).
void host_display_get_rgb(uint8_t* out_rgb);

// Queue an input event, as the BSP's input driver would (input hooks run first).
void host_input_push(const bsp_input_event_t* event);

// Simulated hardware state, for tests that need it.
void host_bsp_set_sd_card_present(bool present);
void host_bsp_set_power_supply_present(bool present);     // Charger connected (default: yes)
void host_bsp_set_charging(bool enabled);                  // Charging while the charger is connected (default: no)
void host_bsp_set_battery_percentage(double percentage);  // Remaining battery charge (default: 80%)

// USB keyboard (fakes/fake_usb_keyboard.c): only on targets with USB host (ESP32-P4/S31)
bool host_usb_keyboard_supported(void);
void host_usb_keyboard_set_connected(bool connected);

// Plugins (fakes/fake_launcher.c): with CONFIG_ENABLE_LAUNCHERPLUGINS, three fake plugins are installed when on
bool host_plugins_supported(void);
void host_plugins_set_installed(bool installed);

// Network (fakes/fake_http.c): when connected, Wi-Fi reports a connection and HTTP requests are answered from the
// fixture repository in host/repository; otherwise there is no connection and requests time out.
void host_network_set_connected(bool connected);
bool host_network_connected(void);

// ---- File system (compat/host_vfs.c) -------------------------------------------------------------------------------

// Map the launcher's mount points to host folders. The internal FAT partition (/int) starts as a copy of
// fat/<device> in root_dir/int; the SD card (/sd) is root_dir/sd.
void host_vfs_init(const char* root_dir, bool fresh);

// Install the test apps of host/apps in /int/apps, or remove /int/apps
void host_vfs_set_test_apps(bool installed);

// ---- NVS (compat/host_nvs.c) ---------------------------------------------------------------------------------------

// Use a file to keep NVS between runs (NULL: in memory only, starts empty).
void host_nvs_init(const char* path);

// ---- Startup (host_app.c) ------------------------------------------------------------------------------------------

// Initialize the BSP, display and launcher state like app_main(), then run the home menu (does not return).
void host_app_run(void);
