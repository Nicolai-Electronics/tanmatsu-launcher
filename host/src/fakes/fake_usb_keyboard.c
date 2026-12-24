// USB keyboard (components/usb-host): connected or not, as a test or the simulator sets it
#include <stdatomic.h>
#include "bsp/input.h"
#include "hid_keyboard.h"
#include "host.h"
#include "sdkconfig.h"

static atomic_bool connected = false;

esp_err_t hid_kbd_init(void) {
    return ESP_OK;
}

bool hid_kbd_is_connected(void) {
    return atomic_load(&connected);
}

bool host_usb_keyboard_supported(void) {
#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S31)
    return true;
#else
    return false;
#endif
}

void host_usb_keyboard_set_connected(bool state) {
    if (atomic_exchange(&connected, state) == state) return;
    // Like the real component: an action event when the first keyboard is connected or the last one disconnected
    bsp_input_event_t event = {
        .type        = INPUT_EVENT_TYPE_ACTION,
        .args_action = {.type = HID_KBD_ACTION_TYPE_CONNECTED, .state = state},
    };
    host_input_push(&event);
}
