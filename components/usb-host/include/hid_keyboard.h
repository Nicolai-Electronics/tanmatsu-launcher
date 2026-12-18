#pragma once

#include <stdbool.h>
#include "bsp/input.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Initialize USB host + HID host for boot keyboards
esp_err_t hid_kbd_init(void);

// True while at least one USB keyboard is connected
bool hid_kbd_is_connected(void);

// Action event (INPUT_EVENT_TYPE_ACTION) sent through the BSP input queue when the first USB keyboard is connected
// (state true) or the last one is disconnected (state false). Above the BSP's own action types; the same value as
// ASP_INPUT_ACTION_TYPE_USB_KEYBOARD in the plugin API.
#define HID_KBD_ACTION_TYPE_CONNECTED ((bsp_input_action_type_t)0x107)

#ifdef __cplusplus
}
#endif
