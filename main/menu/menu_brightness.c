#include "menu_brightness.h"
#include <stdbool.h>
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/power.h"
#include "common/display.h"
#include "common/theme.h"
#include "device_settings.h"
#include "gui_menu.h"
#include "gui_style.h"
#include "icons.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "menu/message_dialog.h"
#include "nvs_settings.h"
#include "nvs_settings_helpers.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_types.h"

typedef enum {
    SETTING_NONE,
    SETTING_DISPLAY_BACKLIGHT_BRIGHTNESS,
    SETTING_KEYBOARD_BACKLIGHT_BRIGHTNESS,
    SETTING_LED_BRIGHTNESS,
    SETTING_LCD_VCOM,
} menu_setting_t;

#define NVS_KEY_LCD_VCOM "lcd_vcom"

// Test pattern in the bottom left corner, above the footer: only when the whole list still fits above it (on the
// small displays the pattern would cover the list and the header)
#define PATTERN_SIZE    128
#define PATTERN_SPACING 32

static bool pattern_fits(size_t item_count) {
    pax_buf_t*   buffer   = display_get_buffer();
    gui_theme_t* theme    = get_theme();
    pax_vec2_t   position = menu_calc_position(buffer, theme);
    return position.y1 - position.y0 - PATTERN_SIZE >= item_count * theme->menu.list_entry_height;
}

static void draw_pattern(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    if (!full || screen->reserve_bottom == 0) {
        return;
    }
    pax_vec2_t position  = menu_calc_position(buffer, get_theme());
    int        pattern_x = position.x0;
    int        pattern_y = position.y1 - PATTERN_SIZE;
    pax_simple_rect(buffer, 0xFF552075, pattern_x, pattern_y, PATTERN_SIZE, PATTERN_SIZE);
    int lines_x = pattern_x + PATTERN_SIZE + PATTERN_SPACING;
    for (int line = 0; line < PATTERN_SIZE; line++) {
        pax_simple_rect(buffer, (line & 1) ? 0xFFFFFFFF : 0xFF000000, lines_x, pattern_y + line, PATTERN_SIZE, 1);
    }
}

// The current values; read again every refresh and after every change
static void update_values(pgui_elem_t* list) {
    uint8_t display_brightness = 100;
    nvs_settings_get_display_brightness(&display_brightness, DEFAULT_DISPLAY_BRIGHTNESS);

    uint8_t keyboard_brightness = 0;
    nvs_settings_get_keyboard_brightness(&keyboard_brightness, DEFAULT_KEYBOARD_BRIGHTNESS);

    uint8_t led_brightness = 100;
    nvs_settings_get_led_brightness(&led_brightness, DEFAULT_LED_BRIGHTNESS);

    size_t position_index = 0;
    char   value_buffer[16];
    snprintf(value_buffer, sizeof(value_buffer), "%u%%", display_brightness);
    gui_item_set_value(pgui_child_get(list, position_index++), value_buffer);
    snprintf(value_buffer, sizeof(value_buffer), "%u%%", keyboard_brightness);
    gui_item_set_value(pgui_child_get(list, position_index++), value_buffer);
    snprintf(value_buffer, sizeof(value_buffer), "%u%%", led_brightness);
    gui_item_set_value(pgui_child_get(list, position_index++), value_buffer);
    uint8_t      lcd_vcom = 0;
    pgui_elem_t* vcom     = pgui_child_get(list, (ptrdiff_t)position_index);
    if (vcom != NULL && bsp_display_get_vcom(&lcd_vcom) == ESP_OK) {
        snprintf(value_buffer, sizeof(value_buffer), "%u", lcd_vcom);
        gui_item_set_value(vcom, value_buffer);
    }
}

static void adjust_lcd_vcom(int8_t direction) {
    uint8_t value = 0;
    if (bsp_display_get_vcom(&value) != ESP_OK) {
        return;
    }

    if (direction > 0 && value < 255) {
        value++;
    } else if (direction < 0 && value > 0) {
        value--;
    } else {
        return;
    }

    if (bsp_display_set_vcom(value) == ESP_OK) {
        nvs_settings_set_u8(NVS_KEY_LCD_VCOM, value);
    }
}

void adjust_setting(menu_setting_t setting, int8_t direction) {
    uint8_t value = 0;
    switch (setting) {
        case SETTING_DISPLAY_BACKLIGHT_BRIGHTNESS:
            nvs_settings_get_display_brightness(&value, DEFAULT_DISPLAY_BRIGHTNESS);
            break;
        case SETTING_KEYBOARD_BACKLIGHT_BRIGHTNESS:
            nvs_settings_get_keyboard_brightness(&value, DEFAULT_KEYBOARD_BRIGHTNESS);
            break;
        case SETTING_LED_BRIGHTNESS:
            nvs_settings_get_led_brightness(&value, DEFAULT_LED_BRIGHTNESS);
            break;
        case SETTING_LCD_VCOM:
            adjust_lcd_vcom(direction);
            return;
        default:
            return;
    }

    if (direction > 0 && value < 100) {
        value += (value >= 5) ? 5 : 1;
        if (value > 100) {
            value = 100;
        }
    } else if (direction < 0 && value > 0) {
        value -= (value > 5) ? 5 : 1;
    }

    switch (setting) {
        case SETTING_DISPLAY_BACKLIGHT_BRIGHTNESS:
            nvs_settings_set_display_brightness(value);
            break;
        case SETTING_KEYBOARD_BACKLIGHT_BRIGHTNESS:
            nvs_settings_set_keyboard_brightness(value);
            break;
        case SETTING_LED_BRIGHTNESS:
            nvs_settings_set_led_brightness(value);
            break;
        default:
            break;
    }
    device_settings_apply();
}

// Left/Right change the selected setting; the whole screen is redrawn, as before
static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION) {
        return GUI_SCREEN_INPUT_PASS;
    }
    int8_t direction = 0;
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_LEFT:
            direction = -1;
            break;
        case BSP_INPUT_NAVIGATION_KEY_RIGHT:
            direction = 1;
            break;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
    if (!event->args_navigation.state) {
        return GUI_SCREEN_INPUT_HANDLED;
    }
    pgui_elem_t* item = pgui_child_get(screen->root, pgui_get_selection(screen->root));
    if (item != NULL) {
        adjust_setting((menu_setting_t)pgui_get_userdata(item), direction);
    }
    update_values(screen->root);
    return GUI_SCREEN_INPUT_REDRAW;
}

static void on_refresh(gui_screen_t* screen) {
    update_values(screen->root);
}

void menu_settings_brightness(void) {
    menu_t menu = {0};
    menu_initialize(&menu);
    menu_insert_item_value(&menu, "Display backlight brightness", "", NULL, (void*)SETTING_DISPLAY_BACKLIGHT_BRIGHTNESS,
                           -1);
    menu_insert_item_value(&menu, "Keyboard backlight brightness", "", NULL,
                           (void*)SETTING_KEYBOARD_BACKLIGHT_BRIGHTNESS, -1);
    menu_insert_item_value(&menu, "LED brightness", "", NULL, (void*)SETTING_LED_BRIGHTNESS, -1);
    uint8_t lcd_vcom = 0;
    if (bsp_display_get_vcom(&lcd_vcom) == ESP_OK) {
        menu_insert_item_value(&menu, "Display VCOM", "", NULL, (void*)SETTING_LCD_VCOM, -1);
    }
    size_t       item_count = menu_get_length(&menu);
    pgui_elem_t* list       = gui_menu_build(&menu, false);
    menu_free(&menu);
    if (list == NULL) {
        return;
    }
    update_values(list);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Select"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
    gui_element_icontext_t footer_right[] = {
        {NULL, FOOTER_TEXT("↑ / ↓ | ← / → Change brightness | ⏎ Select", "← / → Change | ⏎ Select")}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_BRIGHTNESS), "Brightness"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
        .home_is_back       = true,
        .reserve_bottom     = pattern_fits(item_count) ? PATTERN_SIZE : 0,
        .on_input           = on_input,
        .on_refresh         = on_refresh,
        .on_draw            = draw_pattern,
    };
    gui_screen_run(&screen);
    pgui_delete_recursive(list);
}
