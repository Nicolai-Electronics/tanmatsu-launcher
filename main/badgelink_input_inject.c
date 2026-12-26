#include "badgelink_input_inject.h"
#include <string.h>
#include "bsp/input.h"
#include "esp_err.h"

bool badgelink_inject_input_event(badgelink_input_event_t const* event) {
    bsp_input_event_t bsp_event = {0};

    switch (event->type) {
        case BADGELINK_INPUT_EVENT_NAVIGATION:
            bsp_event.type                      = INPUT_EVENT_TYPE_NAVIGATION;
            bsp_event.args_navigation.key       = (bsp_input_navigation_key_t)event->navigation.key;
            bsp_event.args_navigation.modifiers = event->navigation.modifiers;
            bsp_event.args_navigation.state     = event->navigation.state;
            break;
        case BADGELINK_INPUT_EVENT_KEYBOARD:
            bsp_event.type = INPUT_EVENT_TYPE_KEYBOARD;
            strlcpy(bsp_event.args_keyboard.utf8, event->keyboard.utf8, sizeof(bsp_event.args_keyboard.utf8));
            bsp_event.args_keyboard.ascii     = (event->keyboard.utf8[0] & 0x80) ? '\0' : event->keyboard.utf8[0];
            bsp_event.args_keyboard.modifiers = event->keyboard.modifiers;
            break;
        case BADGELINK_INPUT_EVENT_ACTION:
            bsp_event.type              = INPUT_EVENT_TYPE_ACTION;
            bsp_event.args_action.type  = (bsp_input_action_type_t)event->action.type;
            bsp_event.args_action.state = event->action.state;
            break;
        case BADGELINK_INPUT_EVENT_SCANCODE:
            bsp_event.type = INPUT_EVENT_TYPE_SCANCODE;
            bsp_event.args_scancode.scancode =
                (bsp_input_scancode_t)(event->scancode.scancode |
                                       (event->scancode.state ? 0 : BSP_INPUT_SCANCODE_RELEASE_MODIFIER));
            break;
        default:
            return false;
    }

    return bsp_input_inject_event(&bsp_event) == ESP_OK;
}
