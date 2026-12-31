// SPDX-License-Identifier: MIT
// Interactive simulator: runs the launcher in an SDL2 window, in real time.
//
//   sim [--scale N] [--root DIR] [--fresh]
//     --scale N   Window scale (default: as large as fits in 1600x1000)
//     --root DIR  Folder for the simulated file systems and NVS (default: sim-root in the current folder)
//     --fresh     Start with a fresh internal partition, an empty SD card and empty NVS
//
// Keys on devices with a keyboard: arrows, Return, Esc, Backspace, Tab, Home, End, Page Up/Down, F1-F12, the
// Windows/Super key, and text. Keys on devices with buttons (mch2022, kami): arrows (joystick), Return (A),
// Backspace (B), Space (joystick press), Esc (Home), M (Menu), S (Start), Tab (Select).
// Print Screen saves the screen to sim-screenshot.png. Insert connects or disconnects a USB keyboard (targets with
// USB host); while one is connected, the PC keyboard types text like on a device with a keyboard.

#include <SDL.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "bsp/input.h"
#include "bsp/power.h"
#include "hid_keyboard.h"
#include "host.h"
#include "host_input.h"
#include "host_png.h"

// time() itself is redirected to the launcher's clock (see compat/host_time.c): this is the host's own.
time_t __real_time(time_t* out);

static SDL_Window*   window   = NULL;
static SDL_Renderer* renderer = NULL;
static SDL_Texture*  texture  = NULL;
static uint8_t*      rgb      = NULL;
static bool          gamepad  = false;  // The device has buttons, no keyboard

static void quit(void) {
    SDL_Quit();
    exit(0);
}

static void present(void) {
    const host_display_info_t* info = host_display_get_info();
    SDL_UpdateTexture(texture, NULL, rgb, info->ui_width * 3);
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

void host_frontend_display_updated(void) {
    host_display_get_rgb(rgb);
    present();
}

static uint32_t modifiers_from_sdl(SDL_Keymod mod) {
    uint32_t modifiers = 0;
    if (mod & KMOD_LSHIFT) modifiers |= BSP_INPUT_MODIFIER_SHIFT_L;
    if (mod & KMOD_RSHIFT) modifiers |= BSP_INPUT_MODIFIER_SHIFT_R;
    if (mod & KMOD_LCTRL) modifiers |= BSP_INPUT_MODIFIER_CTRL_L;
    if (mod & KMOD_RCTRL) modifiers |= BSP_INPUT_MODIFIER_CTRL_R;
    if (mod & KMOD_LALT) modifiers |= BSP_INPUT_MODIFIER_ALT_L;
    if (mod & KMOD_RALT) modifiers |= BSP_INPUT_MODIFIER_ALT_R;
    if (mod & KMOD_LGUI) modifiers |= BSP_INPUT_MODIFIER_SUPER_L;
    if (mod & KMOD_RGUI) modifiers |= BSP_INPUT_MODIFIER_SUPER_R;
    if (mod & KMOD_CAPS) modifiers |= BSP_INPUT_MODIFIER_CAPSLOCK;
    return modifiers;
}

static const char* key_name_for(SDL_Keycode keycode) {
    if (gamepad) {
        switch (keycode) {
            case SDLK_UP: return "up";
            case SDLK_DOWN: return "down";
            case SDLK_LEFT: return "left";
            case SDLK_RIGHT: return "right";
            case SDLK_RETURN: return "gamepad_a";
            case SDLK_BACKSPACE: return "gamepad_b";
            case SDLK_SPACE: return "joystick_press";
            case SDLK_ESCAPE: return "home";
            case SDLK_m: return "menu";
            case SDLK_s: return "start";
            case SDLK_TAB: return "select";
            default: return NULL;
        }
    }
    switch (keycode) {
        case SDLK_UP: return "up";
        case SDLK_DOWN: return "down";
        case SDLK_LEFT: return "left";
        case SDLK_RIGHT: return "right";
        case SDLK_RETURN: return "return";
        case SDLK_ESCAPE: return "esc";
        case SDLK_BACKSPACE: return "backspace";
        case SDLK_TAB: return "tab";
        case SDLK_HOME: return "home";
        case SDLK_END: return "end";
        case SDLK_PAGEUP: return "page_up";
        case SDLK_PAGEDOWN: return "page_down";
        case SDLK_LGUI: return "super";
        case SDLK_F1: return "f1";
        case SDLK_F2: return "f2";
        case SDLK_F3: return "f3";
        case SDLK_F4: return "f4";
        case SDLK_F5: return "f5";
        case SDLK_F6: return "f6";
        case SDLK_F7: return "f7";
        case SDLK_F8: return "f8";
        case SDLK_F9: return "f9";
        case SDLK_F10: return "f10";
        case SDLK_F11: return "f11";
        case SDLK_F12: return "f12";
        default: return NULL;
    }
}

static void save_screenshot(void) {
    const host_display_info_t* info = host_display_get_info();
    if (host_png_write("sim-screenshot.png", rgb, info->ui_width, info->ui_height)) {
        printf("Saved sim-screenshot.png\n");
    }
}

// Handles one SDL event. Returns true if it produced launcher input.
static bool handle_event(const SDL_Event* event) {
    switch (event->type) {
        case SDL_QUIT:
            quit();
            return false;
        case SDL_WINDOWEVENT:
            if (event->window.event == SDL_WINDOWEVENT_EXPOSED) present();
            return false;
        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            if (event->key.keysym.sym == SDLK_PRINTSCREEN) {
                if (event->type == SDL_KEYDOWN) save_screenshot();
                return false;
            }
            if (event->key.keysym.sym == SDLK_PAUSE) {
                if (event->key.repeat) return false;
                host_input_power_button(event->type == SDL_KEYDOWN);
                return true;
            }
            if (event->key.keysym.sym == SDLK_SCROLLLOCK) {
                if (event->type != SDL_KEYDOWN || event->key.repeat) return false;
                bsp_power_battery_information_t information = {0};
                bsp_power_get_battery_information(&information);
                host_bsp_set_power_supply_present(!information.power_supply_available);
                printf("Charger %s\n", information.power_supply_available ? "disconnected" : "connected");
                return false;
            }
            if (event->key.keysym.sym == SDLK_INSERT && host_usb_keyboard_supported()) {
                if (event->type != SDL_KEYDOWN || event->key.repeat) return false;
                bool connect = !hid_kbd_is_connected();
                host_usb_keyboard_set_connected(connect);
                gamepad      = bsp_input_needs_on_screen_keyboard() && !connect;
                printf("USB keyboard %s\n", connect ? "connected" : "disconnected");
                return true;
            }
            const char* name = key_name_for(event->key.keysym.sym);
            if (name == NULL || event->key.repeat) return false;
            host_input_key(host_key_by_name(name), event->type == SDL_KEYDOWN,
                           modifiers_from_sdl(event->key.keysym.mod));
            return true;
        }
        case SDL_TEXTINPUT: {
            if (gamepad) return false;
            bool produced = false;
            for (const char* c = event->text.text; *c; c++) {
                if (*c >= 0x20 && *c < 0x7f) {  // ASCII only, like the device keyboard
                    host_input_char(*c, modifiers_from_sdl(SDL_GetModState()));
                    produced = true;
                }
            }
            return produced;
        }
        default:
            return false;
    }
}

void host_frontend_wait_input(uint64_t timeout_us) {
    uint64_t start = host_time_us();
    for (;;) {
        uint64_t elapsed = host_time_us() - start;
        if (timeout_us != UINT64_MAX && elapsed >= timeout_us) return;
        uint64_t remaining_ms = timeout_us == UINT64_MAX ? 100 : (timeout_us - elapsed + 999) / 1000;
        SDL_Event event;
        if (SDL_WaitEventTimeout(&event, remaining_ms > 100 ? 100 : (int)remaining_ms)) {
            bool produced = handle_event(&event);
            while (SDL_PollEvent(&event)) produced |= handle_event(&event);
            if (produced) return;
        }
    }
}

int main(int argc, char** argv) {
    int         scale    = 0;
    const char* root_dir = "sim-root";
    bool        fresh    = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            scale = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
            root_dir = argv[++i];
        } else if (strcmp(argv[i], "--fresh") == 0) {
            fresh = true;
        } else {
            fprintf(stderr, "usage: %s [--scale N] [--root DIR] [--fresh]\n", argv[0]);
            return 2;
        }
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    const host_display_info_t* info = host_display_get_info();
    if (scale <= 0) {
        scale = 1;
        while ((int)info->ui_width * (scale + 1) <= 1600 && (int)info->ui_height * (scale + 1) <= 1000) scale++;
    }
    gamepad = bsp_input_needs_on_screen_keyboard();

    char title[128];
    snprintf(title, sizeof(title), "%s (simulator)", info->name);
    window   = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, info->ui_width * scale,
                                info->ui_height * scale, 0);
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC);
    texture  = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, info->ui_width,
                                 info->ui_height);
    rgb      = calloc(info->ui_width * info->ui_height, 3);
    if (window == NULL || renderer == NULL || texture == NULL || rgb == NULL) {
        fprintf(stderr, "Cannot create the window: %s\n", SDL_GetError());
        return 1;
    }
    SDL_StartTextInput();

    char nvs_path[PATH_MAX];
    snprintf(nvs_path, sizeof(nvs_path), "%s/nvs.txt", root_dir);
    host_vfs_init(root_dir, fresh);
    if (fresh) remove(nvs_path);
    host_nvs_init(nvs_path);
    host_time_init(true, __real_time(NULL));
    host_app_run();
    quit();
    return 0;
}
