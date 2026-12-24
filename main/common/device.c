#include "device.h"
#include "bsp/input.h"
#include "sdkconfig.h"
#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S31)
#include "hid_keyboard.h"
#define DEVICE_HAS_USB_HOST 1
#endif

bool device_has_lora(void) {
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    return true;
#else
    return false;
#endif
}

bool device_has_rtc(void) {
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    return true;
#else
    return false;
#endif
}

bool device_has_usb_switching(void) {
#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S3)
    return true;
#else
    return false;
#endif
}

bool device_has_provisioning(void) {
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    return true;
#else
    return false;
#endif
}

bool device_has_sdcard(void) {
#if defined(CONFIG_BSP_TARGET_TANMATSU) || defined(CONFIG_BSP_TARGET_KAMI) || defined(CONFIG_BSP_TARGET_MCH2022) || \
    defined(CONFIG_BSP_TARGET_ESP32_P4_FUNCTION_EV_BOARD) || defined(CONFIG_BSP_TARGET_ESP32_S31_KORVO_1)
    return true;
#else
    return false;
#endif
}

bool device_text_entry_inline(void) {
#ifdef DEVICE_HAS_USB_HOST
    if (hid_kbd_is_connected()) {
        return true;  // A USB keyboard overrides the BSP's on-screen keyboard flag
    }
#endif
    return !bsp_input_needs_on_screen_keyboard();
}

bool device_text_entry_mode_changed(bsp_input_event_t const* event) {
#ifdef DEVICE_HAS_USB_HOST
    return event->type == INPUT_EVENT_TYPE_ACTION && event->args_action.type == HID_KBD_ACTION_TYPE_CONNECTED;
#else
    (void)event;
    return false;
#endif
}
