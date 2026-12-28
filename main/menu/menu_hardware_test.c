#include "menu_hardware_test.h"
#include <stdbool.h>
#include "bsp/input.h"
#include "bsp/orientation.h"
#include "bsp/power.h"
#include "common/display.h"
#include "common/theme.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "menu/message_dialog.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"
#include "sdkconfig.h"
#include "test_keyboard.h"
#include "test_keyboard_stuck_keys.h"
#include "test_led.h"
#ifdef CONFIG_ENABLE_AUDIOMIXER
#include "test_audio.h"
#endif

typedef enum {
    ACTION_NONE,
    ACTION_KEYBOARD_STUCK_KEYS,
    ACTION_KEYBOARD,
    ACTION_TOGGLE_USB_HOST_POWER,
    ACTION_TOGGLE_KEYBOARD_BACKLIGHT,
    ACTION_TOGGLE_RADIO_MODE,
    ACTION_TOGGLE_GYROSCOPE,
    ACTION_TOGGLE_ACCELEROMETER,
    ACTION_LED,
    ACTION_AUDIO,
} menu_home_action_t;

static void execute_action(pgui_elem_t* list, menu_home_action_t action) {
    switch (action) {
        case ACTION_KEYBOARD_STUCK_KEYS: {
            char result_buffer[128];
            bool test_result = test_keyboard_stuck_keys(result_buffer, sizeof(result_buffer));
            if (test_result) {
                gui_item_set_value(pgui_child_get(list, 0), "PASS");
            } else {
                gui_item_set_value(pgui_child_get(list, 0), "FAIL");
                message_dialog(get_icon(ICON_ERROR), HEADER_TITLE("Keyboard: stuck keys test", "Stuck keys test"),
                               result_buffer, "OK");
            }
            break;
        }
        case ACTION_KEYBOARD: {
            test_keyboard();
            break;
        }
        case ACTION_TOGGLE_USB_HOST_POWER: {
            bool usb_enabled = false;
            bsp_power_get_usb_host_boost_enabled(&usb_enabled);
            usb_enabled = !usb_enabled;
            bsp_power_set_usb_host_boost_enabled(usb_enabled);
            printf("USB host port power: %s\r\n", usb_enabled ? "On" : "Off");
            break;
        }
        case ACTION_TOGGLE_KEYBOARD_BACKLIGHT: {
            uint8_t kb_backlight = 0;
            bsp_input_get_backlight_brightness(&kb_backlight);
            if (kb_backlight == 0) {
                kb_backlight = 100;
            } else {
                kb_backlight = 0;
            }
            bsp_input_set_backlight_brightness(kb_backlight);
            printf("Keyboard backlight: %u%%\r\n", kb_backlight);
            break;
        }
        case ACTION_TOGGLE_RADIO_MODE: {
            bsp_radio_state_t radio_state = BSP_POWER_RADIO_STATE_OFF;
            bsp_power_get_radio_state(&radio_state);
            switch (radio_state) {
                case BSP_POWER_RADIO_STATE_OFF:
                    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_APPLICATION);
                    printf("Radio mode: Application\r\n");
                    break;
                case BSP_POWER_RADIO_STATE_APPLICATION:
                    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_BOOTLOADER);
                    printf("Radio mode: Bootloader\r\n");
                    break;
                case BSP_POWER_RADIO_STATE_BOOTLOADER:
                    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
                    printf("Radio mode: Off\r\n");
                    break;
                default:
                    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
                    printf("Radio mode: Off\r\n");
                    break;
            }
            break;
        }
        case ACTION_TOGGLE_GYROSCOPE: {
            static bool gyro_enabled = false;
            gyro_enabled             = !gyro_enabled;
            if (gyro_enabled) {
                if (bsp_orientation_enable_gyroscope() == ESP_OK) {
                    printf("Gyroscope: Enabled\r\n");
                } else {
                    gyro_enabled = false;
                    message_dialog(get_icon(ICON_ERROR), "Error", "Failed to enable gyroscope", "OK");
                }
            } else {
                if (bsp_orientation_disable_gyroscope() == ESP_OK) {
                    printf("Gyroscope: Disabled\r\n");
                } else {
                    gyro_enabled = true;
                    message_dialog(get_icon(ICON_ERROR), "Error", "Failed to disable gyroscope", "OK");
                }
            }
            break;
        }
        case ACTION_TOGGLE_ACCELEROMETER: {
            static bool accel_enabled = false;
            accel_enabled             = !accel_enabled;
            if (accel_enabled) {
                if (bsp_orientation_enable_accelerometer() == ESP_OK) {
                    printf("Accelerometer: Enabled\r\n");
                } else {
                    accel_enabled = false;
                    message_dialog(get_icon(ICON_ERROR), "Error", "Failed to enable accelerometer", "OK");
                }
            } else {
                if (bsp_orientation_disable_accelerometer() == ESP_OK) {
                    printf("Accelerometer: Disabled\r\n");
                } else {
                    accel_enabled = true;
                    message_dialog(get_icon(ICON_ERROR), "Error", "Failed to disable accelerometer", "OK");
                }
            }
            break;
        }
        case ACTION_LED: {
            test_led();
            break;
        }
#ifdef CONFIG_ENABLE_AUDIOMIXER
        case ACTION_AUDIO: {
            test_audio();
            break;
        }
#endif
        default:
            break;
    }
}

// The live values (rows 2 to 5), read again on every refresh and after every action
static void update_values(pgui_elem_t* list) {
    uint8_t position_index = 2;

    bool usb_enabled = false;
    bsp_power_get_usb_host_boost_enabled(&usb_enabled);
    gui_item_set_check(pgui_child_get(list, position_index++), GUI_CHECK_BOX, usb_enabled);

    uint8_t kb_backlight = 0;
    bsp_input_get_backlight_brightness(&kb_backlight);
    char kb_backlight_str[6];
    snprintf(kb_backlight_str, sizeof(kb_backlight_str), "%u%%", kb_backlight);
    gui_item_set_value(pgui_child_get(list, position_index++), kb_backlight_str);

    bsp_radio_state_t radio_state = BSP_POWER_RADIO_STATE_OFF;
    bsp_power_get_radio_state(&radio_state);
    const char* radio_state_str = NULL;
    switch (radio_state) {
        case BSP_POWER_RADIO_STATE_OFF:
            radio_state_str = "Off";
            break;
        case BSP_POWER_RADIO_STATE_APPLICATION:
            radio_state_str = "Application";
            break;
        case BSP_POWER_RADIO_STATE_BOOTLOADER:
            radio_state_str = "Bootloader";
            break;
        default:
            radio_state_str = "Unknown";
            break;
    }
    // gui_item_set_value(pgui_child_get(list, position_index++), radio_state_str);

    bool  gyro_enabled  = false;
    bool  accel_enabled = false;
    float gyro_x, gyro_y, gyro_z;
    float accel_x, accel_y, accel_z;
    bsp_orientation_get(&gyro_enabled, &accel_enabled, &gyro_x, &gyro_y, &gyro_z, &accel_x, &accel_y, &accel_z);
    char gyro_string[32] = {0};
    snprintf(gyro_string, sizeof(gyro_string), "%4.2f, %4.2f, %4.2f dps", gyro_x, gyro_y, gyro_z);
    char accel_string[32] = {0};
    snprintf(accel_string, sizeof(accel_string), "%4.2f, %4.2f, %4.2f m/s²", accel_x, accel_y, accel_z);
    gui_item_set_value(pgui_child_get(list, position_index++), gyro_enabled ? gyro_string : "Disabled");
    gui_item_set_value(pgui_child_get(list, position_index++), accel_enabled ? accel_string : "Disabled");

    (void)radio_state_str;
}

static void on_accept(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item != NULL) {
        execute_action(list, (menu_home_action_t)pgui_get_userdata(item));
    }
    update_values(list);
}

static void on_refresh(gui_screen_t* screen) {
    update_values(screen->root);
}

void menu_hardware_test(void) {
    menu_t menu = {0};
    menu_initialize(&menu);
    menu_insert_item_value(&menu, "Keyboard: stuck keys", "", NULL, (void*)ACTION_KEYBOARD_STUCK_KEYS, -1);
    menu_set_value(&menu, 0, "Click to run");
    menu_insert_item_value(&menu, "Keyboard", "", NULL, (void*)ACTION_KEYBOARD, -1);
    menu_set_value(&menu, 1, "Click to run");
    menu_insert_item_value(&menu, "USB host port power", "", NULL, (void*)ACTION_TOGGLE_USB_HOST_POWER, -1);
    menu_insert_item_value(&menu, "Keyboard backlight", "", NULL, (void*)ACTION_TOGGLE_KEYBOARD_BACKLIGHT, -1);
    // menu_insert_item_value(&menu, "Radio mode", "", NULL, (void*)ACTION_TOGGLE_RADIO_MODE, -1);
    menu_insert_item_value(&menu, "Gyroscope", "", NULL, (void*)ACTION_TOGGLE_GYROSCOPE, -1);
    menu_insert_item_value(&menu, "Accelerometer", "", NULL, (void*)ACTION_TOGGLE_ACCELEROMETER, -1);
    // Keep the tests below last: update_values() walks the value columns of the rows
    // above by index, starting at position_index = 2.
    menu_insert_item_value(&menu, "LED test", "", NULL, (void*)ACTION_LED, -1);
    menu_set_value(&menu, 6, "Click to run");
#ifdef CONFIG_ENABLE_AUDIOMIXER
    menu_insert_item_value(&menu, "Audio test", "", NULL, (void*)ACTION_AUDIO, -1);
    menu_set_value(&menu, 7, "Click to run");
#endif

    pgui_elem_t* list = gui_menu_build(&menu, false);
    menu_free(&menu);
    if (list == NULL) {
        return;
    }
    pgui_set_callback(list, on_accept);
    update_values(list);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Select"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, "↑ / ↓ | ⏎ Select"}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_BUG_REPORT), "Hardware test"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
        .home_is_back       = true,
        .on_refresh         = on_refresh,
    };
    gui_screen_run(&screen);
    pgui_delete_recursive(list);
}
