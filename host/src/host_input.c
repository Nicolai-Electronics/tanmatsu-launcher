// SPDX-License-Identifier: MIT

#include "host_input.h"
#include <string.h>
#include <strings.h>
#include "host.h"

static const host_key_t keys[] = {
    {"up", BSP_INPUT_NAVIGATION_KEY_UP, BSP_INPUT_SCANCODE_ESCAPED_GREY_UP},
    {"down", BSP_INPUT_NAVIGATION_KEY_DOWN, BSP_INPUT_SCANCODE_ESCAPED_GREY_DOWN},
    {"left", BSP_INPUT_NAVIGATION_KEY_LEFT, BSP_INPUT_SCANCODE_ESCAPED_GREY_LEFT},
    {"right", BSP_INPUT_NAVIGATION_KEY_RIGHT, BSP_INPUT_SCANCODE_ESCAPED_GREY_RIGHT},
    {"return", BSP_INPUT_NAVIGATION_KEY_RETURN, BSP_INPUT_SCANCODE_ENTER},
    {"esc", BSP_INPUT_NAVIGATION_KEY_ESC, BSP_INPUT_SCANCODE_ESC},
    {"backspace", BSP_INPUT_NAVIGATION_KEY_BACKSPACE, BSP_INPUT_SCANCODE_BACKSPACE},
    {"tab", BSP_INPUT_NAVIGATION_KEY_TAB, BSP_INPUT_SCANCODE_TAB},
    {"super", BSP_INPUT_NAVIGATION_KEY_SUPER, BSP_INPUT_SCANCODE_ESCAPED_LEFTMETA},
    {"home", BSP_INPUT_NAVIGATION_KEY_HOME, BSP_INPUT_SCANCODE_ESCAPED_GREY_HOME},
    {"end", BSP_INPUT_NAVIGATION_KEY_END, BSP_INPUT_SCANCODE_ESCAPED_GREY_END},
    {"page_up", BSP_INPUT_NAVIGATION_KEY_PGUP, BSP_INPUT_SCANCODE_ESCAPED_GREY_PGUP},
    {"page_down", BSP_INPUT_NAVIGATION_KEY_PGDN, BSP_INPUT_SCANCODE_ESCAPED_GREY_PGDN},
    {"menu", BSP_INPUT_NAVIGATION_KEY_MENU, BSP_INPUT_SCANCODE_NONE},
    {"start", BSP_INPUT_NAVIGATION_KEY_START, BSP_INPUT_SCANCODE_NONE},
    {"select", BSP_INPUT_NAVIGATION_KEY_SELECT, BSP_INPUT_SCANCODE_NONE},
    {"space_left", BSP_INPUT_NAVIGATION_KEY_SPACE_L, BSP_INPUT_SCANCODE_NONE},
    {"space_middle", BSP_INPUT_NAVIGATION_KEY_SPACE_M, BSP_INPUT_SCANCODE_NONE},
    {"space_right", BSP_INPUT_NAVIGATION_KEY_SPACE_R, BSP_INPUT_SCANCODE_NONE},
    {"f1", BSP_INPUT_NAVIGATION_KEY_F1, BSP_INPUT_SCANCODE_F1},
    {"f2", BSP_INPUT_NAVIGATION_KEY_F2, BSP_INPUT_SCANCODE_F2},
    {"f3", BSP_INPUT_NAVIGATION_KEY_F3, BSP_INPUT_SCANCODE_F3},
    {"f4", BSP_INPUT_NAVIGATION_KEY_F4, BSP_INPUT_SCANCODE_F4},
    {"f5", BSP_INPUT_NAVIGATION_KEY_F5, BSP_INPUT_SCANCODE_F5},
    {"f6", BSP_INPUT_NAVIGATION_KEY_F6, BSP_INPUT_SCANCODE_F6},
    {"f7", BSP_INPUT_NAVIGATION_KEY_F7, BSP_INPUT_SCANCODE_F7},
    {"f8", BSP_INPUT_NAVIGATION_KEY_F8, BSP_INPUT_SCANCODE_F8},
    {"f9", BSP_INPUT_NAVIGATION_KEY_F9, BSP_INPUT_SCANCODE_F9},
    {"f10", BSP_INPUT_NAVIGATION_KEY_F10, BSP_INPUT_SCANCODE_F10},
    {"f11", BSP_INPUT_NAVIGATION_KEY_F11, BSP_INPUT_SCANCODE_F11},
    {"f12", BSP_INPUT_NAVIGATION_KEY_F12, BSP_INPUT_SCANCODE_F12},
    {"gamepad_a", BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A, BSP_INPUT_SCANCODE_NONE},
    {"gamepad_b", BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B, BSP_INPUT_SCANCODE_NONE},
    {"gamepad_x", BSP_INPUT_NAVIGATION_KEY_GAMEPAD_X, BSP_INPUT_SCANCODE_NONE},
    {"gamepad_y", BSP_INPUT_NAVIGATION_KEY_GAMEPAD_Y, BSP_INPUT_SCANCODE_NONE},
    {"joystick_press", BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS, BSP_INPUT_SCANCODE_NONE},
    {"volume_up", BSP_INPUT_NAVIGATION_KEY_VOLUME_UP, BSP_INPUT_SCANCODE_ESCAPED_VOLUME_UP},
    {"volume_down", BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN, BSP_INPUT_SCANCODE_ESCAPED_VOLUME_DOWN},
};

const host_key_t* host_key_by_name(const char* name) {
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (strcasecmp(keys[i].name, name) == 0) {
            return &keys[i];
        }
    }
    return NULL;
}

const host_key_t* host_key_by_navigation_key(bsp_input_navigation_key_t key) {
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (keys[i].key == key) {
            return &keys[i];
        }
    }
    return NULL;
}

uint32_t host_modifier_by_name(const char* name) {
    static const struct {
        const char* name;
        uint32_t    modifier;
    } modifiers[] = {
        // The same names as BadgeLink's "input key --modifiers"
        {"capslock", BSP_INPUT_MODIFIER_CAPSLOCK}, {"shift", BSP_INPUT_MODIFIER_SHIFT_L},
        {"shift_l", BSP_INPUT_MODIFIER_SHIFT_L},   {"shift_r", BSP_INPUT_MODIFIER_SHIFT_R},
        {"ctrl", BSP_INPUT_MODIFIER_CTRL_L},       {"ctrl_l", BSP_INPUT_MODIFIER_CTRL_L},
        {"ctrl_r", BSP_INPUT_MODIFIER_CTRL_R},     {"alt", BSP_INPUT_MODIFIER_ALT_L},
        {"alt_l", BSP_INPUT_MODIFIER_ALT_L},       {"alt_r", BSP_INPUT_MODIFIER_ALT_R},
        {"super", BSP_INPUT_MODIFIER_SUPER_L},     {"super_l", BSP_INPUT_MODIFIER_SUPER_L},
        {"super_r", BSP_INPUT_MODIFIER_SUPER_R},   {"fn", BSP_INPUT_MODIFIER_FUNCTION},
        {"function", BSP_INPUT_MODIFIER_FUNCTION},
    };
    for (size_t i = 0; i < sizeof(modifiers) / sizeof(modifiers[0]); i++) {
        if (strcasecmp(modifiers[i].name, name) == 0) {
            return modifiers[i].modifier;
        }
    }
    return 0;
}

void host_input_key(const host_key_t* key, bool pressed, uint32_t modifiers) {
    if (key->scancode != BSP_INPUT_SCANCODE_NONE) {
        bsp_input_event_t event = {
            .type                   = INPUT_EVENT_TYPE_SCANCODE,
            .args_scancode.scancode = key->scancode | (pressed ? 0 : BSP_INPUT_SCANCODE_RELEASE_MODIFIER),
        };
        host_input_push(&event);
    }
    bsp_input_event_t event = {
        .type                      = INPUT_EVENT_TYPE_NAVIGATION,
        .args_navigation.key       = key->key,
        .args_navigation.modifiers = modifiers,
        .args_navigation.state     = pressed,
    };
    host_input_push(&event);
}

void host_input_char(char ascii, uint32_t modifiers) {
    bsp_input_event_t event = {
        .type                    = INPUT_EVENT_TYPE_KEYBOARD,
        .args_keyboard.ascii     = ascii,
        .args_keyboard.utf8      = {ascii, '\0'},
        .args_keyboard.modifiers = modifiers,
    };
    host_input_push(&event);
}

void host_input_power_button(bool pressed) {
    bsp_input_event_t event = {
        .type              = INPUT_EVENT_TYPE_ACTION,
        .args_action.type  = BSP_INPUT_ACTION_TYPE_POWER_BUTTON,
        .args_action.state = pressed,
    };
    host_input_push(&event);
}
