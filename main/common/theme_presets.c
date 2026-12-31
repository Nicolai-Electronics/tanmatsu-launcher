#include "theme_presets.h"
#include <stddef.h>
#include "device_information.h"
#include "gui_style.h"

theme_preset_t const theme_base_presets[] = {
    {"Black", THEME_COLOR_BLACK},   {"Red", THEME_COLOR_RED},       {"Green", THEME_COLOR_GREEN},
    {"Blue", THEME_COLOR_BLUE},     {"Purple", THEME_COLOR_PURPLE}, {"Yellow", THEME_COLOR_YELLOW},
    {"Orange", THEME_COLOR_ORANGE},
};
size_t const theme_base_preset_count = sizeof(theme_base_presets) / sizeof(theme_base_presets[0]);

theme_preset_t const theme_accent_presets[] = {
    {"Black", THEME_COLOR_BLACK},   {"Red", THEME_COLOR_RED},       {"Green", THEME_COLOR_GREEN},
    {"Blue", THEME_COLOR_BLUE},     {"Purple", THEME_COLOR_PURPLE}, {"Yellow", THEME_COLOR_YELLOW},
    {"Orange", THEME_COLOR_ORANGE}, {"Gold", THEME_COLOR_GOLD},
};
size_t const theme_accent_preset_count = sizeof(theme_accent_presets) / sizeof(theme_accent_presets[0]);

char const* theme_preset_name(pax_col_t color) {
    for (size_t i = 0; i < theme_accent_preset_count; i++) {
        if (theme_accent_presets[i].color == color) {
            return theme_accent_presets[i].name;
        }
    }
    if (color == THEME_COLOR_COMMODORE_BLUE) {
        return "Commodore blue";
    }
    if (color == THEME_COLOR_COMMODORE_RED) {
        return "Commodore red";
    }
    return NULL;
}

void theme_default_from_identity(uint8_t identity_color, pax_col_t* out_base, pax_col_t* out_accent) {
    pax_col_t base   = THEME_COLOR_BLACK;
    pax_col_t accent = THEME_COLOR_NONE;
    switch ((device_variant_color_t)identity_color) {
        case DEVICE_VARIANT_COLOR_CYBERDECK:
        case DEVICE_VARIANT_COLOR_WHITE_CYBERDECK:
        case DEVICE_VARIANT_COLOR_WHITE_BLACK_CYBERDECK:
            accent = THEME_COLOR_GOLD;
            break;
        case DEVICE_VARIANT_COLOR_RED:
        case DEVICE_VARIANT_COLOR_RED_BLACK:
        case DEVICE_VARIANT_COLOR_RED_BLUE:
        case DEVICE_VARIANT_COLOR_RED_WHITE:
            base = THEME_COLOR_RED;
            break;
        case DEVICE_VARIANT_COLOR_RED_CYBERDECK:
            base   = THEME_COLOR_RED;
            accent = THEME_COLOR_GOLD;
            break;
        case DEVICE_VARIANT_COLOR_GREEN:
        case DEVICE_VARIANT_COLOR_GREEN_BLUE:
            base = THEME_COLOR_GREEN;
            break;
        case DEVICE_VARIANT_COLOR_BLACK_GREEN:
            accent = THEME_COLOR_GREEN;
            break;
        case DEVICE_VARIANT_COLOR_BLUE:
            base = THEME_COLOR_BLUE;
            break;
        case DEVICE_VARIANT_COLOR_BLACK_BLUE:
            accent = THEME_COLOR_BLUE;
            break;
        case DEVICE_VARIANT_COLOR_COMMODORE:
            base   = THEME_COLOR_COMMODORE_BLUE;
            accent = THEME_COLOR_COMMODORE_RED;
            break;
        case DEVICE_VARIANT_COLOR_DEFEEST:
            base   = THEME_COLOR_BLUE;
            accent = THEME_COLOR_YELLOW;
            break;
        case DEVICE_VARIANT_COLOR_PURPLE:
        case DEVICE_VARIANT_COLOR_WHITE_PURPLE:
            base = THEME_COLOR_PURPLE;
            break;
        case DEVICE_VARIANT_COLOR_BLACK_PURPLE:
            accent = THEME_COLOR_PURPLE;
            break;
        case DEVICE_VARIANT_COLOR_YELLOW:
            base = THEME_COLOR_YELLOW;
            break;
        case DEVICE_VARIANT_COLOR_YELLOW_RED:
            base   = THEME_COLOR_YELLOW;
            accent = THEME_COLOR_RED;
            break;
        case DEVICE_VARIANT_COLOR_ORANGE_BLACK:
        case DEVICE_VARIANT_COLOR_ORANGE_CYBERDECK:
            base = THEME_COLOR_ORANGE;
            break;
        default:  // None, black, white, black and white, custom, unknown
            break;
    }
    *out_base   = base;
    *out_accent = accent;
}

uint8_t theme_default_background_from_identity(uint8_t identity_color) {
    switch ((device_variant_color_t)identity_color) {
        case DEVICE_VARIANT_COLOR_BLACK:
        case DEVICE_VARIANT_COLOR_BLUE:
        case DEVICE_VARIANT_COLOR_RED:
        case DEVICE_VARIANT_COLOR_GREEN:
        case DEVICE_VARIANT_COLOR_PURPLE:
        case DEVICE_VARIANT_COLOR_YELLOW:
        case DEVICE_VARIANT_COLOR_WHITE:
        case DEVICE_VARIANT_COLOR_COMMODORE:
        case DEVICE_VARIANT_COLOR_DEFEEST:
        case DEVICE_VARIANT_COLOR_BLACK_PURPLE:
        case DEVICE_VARIANT_COLOR_ORANGE_BLACK:
        case DEVICE_VARIANT_COLOR_WHITE_PURPLE:
        case DEVICE_VARIANT_COLOR_BLACK_WHITE:
        case DEVICE_VARIANT_COLOR_GREEN_BLUE:
        case DEVICE_VARIANT_COLOR_BLACK_GREEN:
        case DEVICE_VARIANT_COLOR_YELLOW_RED:
        case DEVICE_VARIANT_COLOR_RED_BLUE:
        case DEVICE_VARIANT_COLOR_RED_BLACK:
        case DEVICE_VARIANT_COLOR_BLACK_BLUE:
        case DEVICE_VARIANT_COLOR_RED_WHITE:
            return GUI_BACKGROUND_HEXAGONS;
        default:  // None, custom, unknown and the cyberdeck variants
            return GUI_BACKGROUND_PLAIN;
    }
}
