// SPDX-License-Identifier: MIT
// Input as the device's BSP produces it, shared by the test runner and the simulator.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "bsp/input.h"

typedef struct {
    const char*                name;      // BadgeLink key name (tools/badgelink.sh input key --help)
    bsp_input_navigation_key_t key;
    bsp_input_scancode_t       scancode;  // BSP_INPUT_SCANCODE_NONE if the device sends none
} host_key_t;

const host_key_t* host_key_by_name(const char* name);
const host_key_t* host_key_by_navigation_key(bsp_input_navigation_key_t key);

// Parse a BadgeLink modifier name ("shift", "ctrl_r", "alt", "super", "fn", "capslock", ...); 0 if unknown.
uint32_t host_modifier_by_name(const char* name);

// Press or release a key: a scancode event (if the key has one), then a navigation event.
void host_input_key(const host_key_t* key, bool pressed, uint32_t modifiers);

// Type one character: a keyboard event, as the BSP sends when a text key is pressed.
void host_input_char(char ascii, uint32_t modifiers);

// Press or release the power button: an action event, as the BSP sends it.
void host_input_power_button(bool pressed);
