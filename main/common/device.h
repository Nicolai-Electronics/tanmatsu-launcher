#pragma once

#include <stdbool.h>
#include "bsp/device.h"
#include "bsp/input.h"
#include "esp_err.h"

bool device_has_lora(void);
bool device_has_rtc(void);
bool device_has_usb_switching(void);
bool device_has_provisioning(void);
bool device_has_sdcard(void);

// True if text is edited in place with a keyboard: the device has one, or a USB keyboard is connected.
// False if it needs the on-screen keyboard. Can change while a screen is open: the USB keyboard component then sends
// an INPUT_EVENT_TYPE_ACTION event of type HID_KBD_ACTION_TYPE_CONNECTED (on targets with USB host).
bool device_text_entry_inline(void);

// True if this input event means that device_text_entry_inline() may have changed (a USB keyboard was connected or
// disconnected). Screens then redraw, e.g. their footer.
bool device_text_entry_mode_changed(bsp_input_event_t const* event);
