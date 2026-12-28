#include "gui_pgui.h"
#include <string.h>

static pgui_palette_t palette_from(gui_palette_t const* palette) {
    return (pgui_palette_t){
        .bg_col            = palette->color_background,
        .fg_col            = palette->color_foreground,
        .input_col         = palette->color_background,
        .active_col        = palette->color_active_background,
        .button_col        = palette->color_background,
        .button_active_col = palette->color_active_background,
        .pressed_col       = palette->color_active_background,
        .border_col        = palette->color_foreground,
        .highlight_col     = palette->color_highlight_primary,
    };
}

void gui_pgui_theme_from(gui_theme_t const* theme, pgui_theme_t* out) {
    memset(out, 0, sizeof(*out));  // Nothing from a built-in pgui theme: its ARGB colors aren't valid palette indices

    gui_element_style_t const* menu = &theme->menu;
    out->dims = (pgui_size_prop_t){
        .min_size            = {0, 0},
        .min_input_size      = {0, menu->list_entry_height},
        .min_label_size      = {0, menu->text_height},
        .border_thickness    = 1,
        .highlight_thickness = 1,
        .rounding            = 0,
        .padding = {menu->horizontal_padding, menu->horizontal_padding, menu->vertical_padding, menu->vertical_padding},
    };
    out->font      = menu->text_font;
    out->font_size = menu->text_height;
    out->scroll    = (pgui_scroll_prop_t){
           .bg_col   = menu->palette.color_active_background,
           .fg_col   = menu->palette.color_highlight_primary,
           .width    = theme->scrollbar.width,
           .min_size = theme->scrollbar.width,
           .offset   = 1,
           .rounding = 0,
    };

    pgui_palette_t menu_palette              = palette_from(&menu->palette);
    out->palette[PGUI_VARIANT_DEFAULT]       = menu_palette;
    out->palette[PGUI_VARIANT_LIST]          = menu_palette;
    out->palette[PGUI_VARIANT_ACCEPT]        = menu_palette;
    out->palette[PGUI_VARIANT_ACCEPT].highlight_col = menu->palette.color_highlight_secondary;
    out->palette[PGUI_VARIANT_CANCEL]        = menu_palette;
    out->palette[PGUI_VARIANT_CANCEL].highlight_col = menu->palette.color_highlight_tertiary;
    out->palette[PGUI_VARIANT_PANEL]         = palette_from(&theme->header.palette);
}

uint32_t gui_pgui_modkeys_from_bsp(uint32_t bsp_modifiers) {
    uint32_t out = 0;
    if (bsp_modifiers & BSP_INPUT_MODIFIER_SHIFT_L) out |= PGUI_MODKEY_L_SHIFT;
    if (bsp_modifiers & BSP_INPUT_MODIFIER_SHIFT_R) out |= PGUI_MODKEY_R_SHIFT;
    if (bsp_modifiers & BSP_INPUT_MODIFIER_CTRL_L) out |= PGUI_MODKEY_L_CTRL;
    if (bsp_modifiers & BSP_INPUT_MODIFIER_CTRL_R) out |= PGUI_MODKEY_R_CTRL;
    if (bsp_modifiers & BSP_INPUT_MODIFIER_ALT_L) out |= PGUI_MODKEY_L_ALT;
    if (bsp_modifiers & BSP_INPUT_MODIFIER_ALT_R) out |= PGUI_MODKEY_R_ALT;
    if (bsp_modifiers & BSP_INPUT_MODIFIER_CAPSLOCK) out |= PGUI_MODKEY_CAPS;
    return out;
}

static pgui_input_t input_from_navigation_key(bsp_input_navigation_key_t key) {
    switch (key) {
        case BSP_INPUT_NAVIGATION_KEY_UP:
            return PGUI_INPUT_UP;
        case BSP_INPUT_NAVIGATION_KEY_DOWN:
            return PGUI_INPUT_DOWN;
        case BSP_INPUT_NAVIGATION_KEY_LEFT:
            return PGUI_INPUT_LEFT;
        case BSP_INPUT_NAVIGATION_KEY_RIGHT:
            return PGUI_INPUT_RIGHT;
        case BSP_INPUT_NAVIGATION_KEY_TAB:
            return PGUI_INPUT_NEXT;
        case BSP_INPUT_NAVIGATION_KEY_HOME:
            return PGUI_INPUT_HOME;
        case BSP_INPUT_NAVIGATION_KEY_END:
            return PGUI_INPUT_END;
        case BSP_INPUT_NAVIGATION_KEY_PGUP:
            return PGUI_INPUT_PGUP;
        case BSP_INPUT_NAVIGATION_KEY_PGDN:
            return PGUI_INPUT_PGDN;
        case BSP_INPUT_NAVIGATION_KEY_RETURN:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
        case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS:
            return PGUI_INPUT_ACCEPT;
        case BSP_INPUT_NAVIGATION_KEY_ESC:
        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
            return PGUI_INPUT_BACK;
        default:
            return PGUI_INPUT_NONE;
    }
}

size_t gui_pgui_event_from_bsp(bsp_input_event_t const* event, pgui_event_t out[2]) {
    switch (event->type) {
        case INPUT_EVENT_TYPE_NAVIGATION: {
            bsp_input_event_args_navigation_t const* nav = &event->args_navigation;
            pgui_event_t pevent = {
                .type    = nav->state ? PGUI_EVENT_TYPE_PRESS : PGUI_EVENT_TYPE_RELEASE,
                .input   = PGUI_INPUT_NONE,
                .value   = 0,
                .modkeys = gui_pgui_modkeys_from_bsp(nav->modifiers),
            };
            if (nav->key == BSP_INPUT_NAVIGATION_KEY_BACKSPACE) {
                pevent.value = (nav->modifiers & BSP_INPUT_MODIFIER_SHIFT) ? 0x7F : '\b';
            } else {
                pevent.input = input_from_navigation_key(nav->key);
                if (pevent.input == PGUI_INPUT_NONE) {
                    return 0;
                }
            }
            out[0] = pevent;
            return 1;
        }
        case INPUT_EVENT_TYPE_KEYBOARD: {
            char c = event->args_keyboard.ascii;
            if (c < 0x20 || c > 0x7E) {
                return 0;
            }
            uint32_t modkeys = gui_pgui_modkeys_from_bsp(event->args_keyboard.modifiers);
            out[0] = (pgui_event_t){.type = PGUI_EVENT_TYPE_PRESS, .input = PGUI_INPUT_NONE, .value = c, .modkeys = modkeys};
            out[1] = out[0];
            out[1].type = PGUI_EVENT_TYPE_RELEASE;
            return 2;
        }
        default:
            return 0;
    }
}
