#include "theme.h"
#include "chakrapetchmedium.h"
#include "common/display.h"
#include "device_information.h"
#include "gui_style.h"
#include "nvs_settings.h"
#include "nvs_settings_helpers.h"
#include "pax_gfx.h"
#include "rajdhani.h"
#include "theme_derive.h"
#include "theme_presets.h"
#include "sdkconfig.h"

gui_theme_t theme = {0};

void theme_get_automatic_colors(pax_col_t* out_base, pax_col_t* out_accent) {
    *out_base   = THEME_COLOR_BLACK;
    *out_accent = THEME_COLOR_NONE;
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    // Only Tanmatsu has the device identity (with the case color) in its eFuses
    device_identity_t identity = {0};
    if (read_device_identity(&identity) == ESP_OK) {
        theme_default_from_identity(identity.color, out_base, out_accent);
    }
#elif defined(CONFIG_BSP_TARGET_HACKADAY2025)
    *out_base   = THEME_COLOR_BLUE;
    *out_accent = THEME_COLOR_ORANGE;
#elif defined(CONFIG_BSP_TARGET_MCH2022)
    *out_base   = THEME_COLOR_BLACK;
    *out_accent = THEME_COLOR_PURPLE;
#endif
}

bool theme_get_automatic_dark(void) {
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    device_identity_t identity = {0};
    if (read_device_identity(&identity) == ESP_OK) {
        return theme_default_dark_from_identity(identity.color);
    }
    return true;
#elif defined(CONFIG_BSP_TARGET_MCH2022) || defined(CONFIG_BSP_TARGET_HACKADAY2025)
    return true;
#else
    return false;
#endif
}

void theme_get_input(theme_input_t* out) {
    pax_col_t auto_base, auto_accent;
    theme_get_automatic_colors(&auto_base, &auto_accent);
    uint32_t base   = THEME_COLOR_NONE;
    uint32_t accent = THEME_COLOR_NONE;
    bool     dark   = false;
    nvs_settings_get_theme_base(&base);
    nvs_settings_get_theme_accent(&accent);
    nvs_settings_get_theme_dark(theme_get_automatic_dark(), &dark);
    out->base   = base != THEME_COLOR_NONE ? base : auto_base;
    out->accent = accent != THEME_COLOR_NONE ? accent : auto_accent;
    out->dark   = dark && !display_is_epaper();  // E-paper is light only
}

void theme_initialize(void) {
    gui_palette_t palette;
    theme_input_t input;
    theme_get_input(&input);
    theme_derive(&input, &palette);

#if defined(CONFIG_BSP_TARGET_KAMI)
    // Override for e-paper (red/black) devices
    palette.color_foreground          = 1;
    palette.color_background          = 0;
    palette.color_active_foreground   = 2;
    palette.color_active_background   = 0;
    palette.color_highlight_primary   = 2;
    palette.color_highlight_secondary = 2;
    palette.color_highlight_tertiary  = 2;
#endif

#if defined(CONFIG_BSP_TARGET_CDC_BADGE)
    // Override for the black/white e-paper display (1 bit grey frame buffer): black on white,
    // the active item inverted
    palette.color_foreground          = 0xFF000000;
    palette.color_background          = 0xFFFFFFFF;
    palette.color_active_foreground   = 0xFFFFFFFF;
    palette.color_active_background   = 0xFF000000;
    palette.color_highlight_primary   = 0xFFFFFFFF;
    palette.color_highlight_secondary = 0xFFFFFFFF;
    palette.color_highlight_tertiary  = 0xFF000000;
#endif

    memcpy((void*)&theme.palette, &palette, sizeof(gui_palette_t));
    memcpy((void*)&theme.footer.palette, &palette, sizeof(gui_palette_t));
    memcpy((void*)&theme.header.palette, &palette, sizeof(gui_palette_t));
    memcpy((void*)&theme.menu.palette, &palette, sizeof(gui_palette_t));
    memcpy((void*)&theme.progressbar.palette, &palette, sizeof(gui_palette_t));
    memcpy((void*)&theme.chat.palette, &palette, sizeof(gui_palette_t));

    theme.footer.height                  = 32;
    theme.footer.vertical_margin         = 7;
    theme.footer.horizontal_margin       = 20;
    theme.footer.text_height             = 16;
    theme.footer.vertical_padding        = 20;
    theme.footer.horizontal_padding      = 0;
    theme.footer.text_font               = &chakrapetchmedium;
    theme.header.height                  = 32;
    theme.header.vertical_margin         = 7;
    theme.header.horizontal_margin       = 20;
    theme.header.text_height             = 16;
    theme.header.vertical_padding        = 20;
    theme.header.horizontal_padding      = 0;
    theme.header.text_font               = &chakrapetchmedium;
    theme.menu.height                    = 480 - 64;
    theme.menu.vertical_margin           = 20;
    theme.menu.horizontal_margin         = 30;
    theme.menu.text_height               = 16;
    theme.menu.vertical_padding          = 6;
    theme.menu.horizontal_padding        = 6;
    theme.menu.text_font                 = &chakrapetchmedium;
    theme.menu.list_entry_height         = 32;
    theme.menu.grid_horizontal_count     = 4;
    theme.menu.grid_vertical_count       = 3;
    theme.progressbar.vertical_margin    = 5;
    theme.progressbar.horizontal_margin  = 5;
    theme.progressbar.vertical_padding   = 5;
    theme.progressbar.horizontal_padding = 5;
    theme.progressbar.height             = 32;
    theme.chat.height                    = 480 - 64;
    theme.chat.vertical_margin           = 20;
    theme.chat.horizontal_margin         = 30;
    theme.chat.text_height               = 24;
    theme.chat.vertical_padding          = 6;
    theme.chat.horizontal_padding        = 6;
    theme.chat.text_font                 = &rajdhani;
    theme.chat.list_entry_height         = 64;

    theme.show_clock = true;

#if defined(CONFIG_BSP_TARGET_MCH2022)
    theme.footer.height             = 24;
    theme.footer.vertical_margin    = 0;
    theme.footer.horizontal_margin  = 0;
    theme.footer.text_height        = 18;
    theme.footer.vertical_padding   = 0;
    theme.footer.horizontal_padding = 0;
    theme.footer.text_font          = pax_font_saira_regular;

    theme.header.height             = 32;
    theme.header.vertical_margin    = 0;
    theme.header.horizontal_margin  = 0;
    theme.header.text_height        = 18;
    theme.header.vertical_padding   = 0;
    theme.header.horizontal_padding = 0;
    theme.header.text_font          = pax_font_saira_regular;

    theme.menu.height                = 240 - 32 - 16;
    theme.menu.vertical_margin       = 0;
    theme.menu.horizontal_margin     = 0;
    theme.menu.text_height           = 18;
    theme.menu.vertical_padding      = 3;
    theme.menu.horizontal_padding    = 3;
    theme.menu.text_font             = pax_font_saira_regular;
    theme.menu.list_entry_height     = 32;
    theme.menu.grid_horizontal_count = 3;
    theme.menu.grid_vertical_count   = 3;
#endif

#if defined(CONFIG_BSP_TARGET_KAMI)
    // The launcher font at its own size (16 px): no scaling, and it fits the 16 px header and footer
    theme.footer.height             = 16;
    theme.footer.vertical_margin    = 0;
    theme.footer.horizontal_margin  = 0;
    theme.footer.text_height        = 16;
    theme.footer.vertical_padding   = 0;
    theme.footer.horizontal_padding = 0;
    theme.footer.text_font          = &chakrapetchmedium;

    theme.header.height             = 16;
    theme.header.vertical_margin    = 0;
    theme.header.horizontal_margin  = 0;
    theme.header.text_height        = 16;
    theme.header.vertical_padding   = 0;
    theme.header.horizontal_padding = 0;
    theme.header.text_font          = &chakrapetchmedium;

    theme.menu.height                = 128 - 16 - 16;
    theme.menu.vertical_margin       = 0;
    theme.menu.horizontal_margin     = 0;
    theme.menu.text_height           = 16;
    theme.menu.vertical_padding      = 0;
    theme.menu.horizontal_padding    = 0;
    theme.menu.text_font             = &chakrapetchmedium;
    theme.menu.list_entry_height     = 32;
    theme.menu.grid_horizontal_count = 4;
    theme.menu.grid_vertical_count   = 2;

    theme.show_clock = false;
#endif

#if defined(CONFIG_BSP_TARGET_CDC_BADGE)
    // 296 x 128 landscape e-paper display
    theme.footer.height             = 16;
    theme.footer.vertical_margin    = 0;
    theme.footer.horizontal_margin  = 0;
    theme.footer.text_height        = 14;
    theme.footer.vertical_padding   = 0;
    theme.footer.horizontal_padding = 0;
    theme.footer.text_font          = pax_font_saira_regular;

    theme.header.height             = 16;
    theme.header.vertical_margin    = 0;
    theme.header.horizontal_margin  = 0;
    theme.header.text_height        = 14;
    theme.header.vertical_padding   = 0;
    theme.header.horizontal_padding = 0;
    theme.header.text_font          = pax_font_saira_regular;

    theme.menu.height                = 128 - 16 - 16;
    theme.menu.vertical_margin       = 0;
    theme.menu.horizontal_margin     = 0;
    theme.menu.text_height           = 16;
    theme.menu.vertical_padding      = 0;
    theme.menu.horizontal_padding    = 0;
    theme.menu.text_font             = pax_font_saira_regular;
    theme.menu.list_entry_height     = 24;
    theme.menu.grid_horizontal_count = 4;
    theme.menu.grid_vertical_count   = 2;

    theme.progressbar.height = 16;

    theme.chat.height            = 128 - 16 - 16;
    theme.chat.vertical_margin   = 0;
    theme.chat.horizontal_margin = 0;
    theme.chat.text_height       = 14;
    theme.chat.text_font         = pax_font_saira_regular;
    theme.chat.list_entry_height = 32;

    theme.show_clock = false;
#endif

#if defined(CONFIG_BSP_TARGET_HACKADAY2025)
    theme.footer.height             = 32;
    theme.footer.vertical_margin    = 0;
    theme.footer.horizontal_margin  = 0;
    theme.footer.text_height        = 16;
    theme.footer.vertical_padding   = 0;
    theme.footer.horizontal_padding = 0;
    theme.footer.text_font          = &chakrapetchmedium;

    theme.header.height             = 32;
    theme.header.vertical_margin    = 0;
    theme.header.horizontal_margin  = 0;
    theme.header.text_height        = 16;
    theme.header.vertical_padding   = 0;
    theme.header.horizontal_padding = 0;
    theme.header.text_font          = &chakrapetchmedium;

    theme.menu.height                = 240 - 32 - 16;
    theme.menu.vertical_margin       = 0;
    theme.menu.horizontal_margin     = 0;
    theme.menu.text_height           = 16;  // Chakra Petch Medium's own size
    theme.menu.vertical_padding      = 3;
    theme.menu.horizontal_padding    = 3;
    theme.menu.text_font             = &chakrapetchmedium;
    theme.menu.list_entry_height     = 32;
    theme.menu.grid_horizontal_count = 3;
    theme.menu.grid_vertical_count   = 1;
#endif

    theme.background_pattern = display_is_epaper() ? GUI_BACKGROUND_PLAIN : theme_get_background();
}

static uint8_t theme_get_automatic_background(void) {
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    device_identity_t identity = {0};
    if (read_device_identity(&identity) == ESP_OK) {
        return theme_default_background_from_identity(identity.color);
    }
    return GUI_BACKGROUND_PLAIN;
#elif defined(CONFIG_BSP_TARGET_HACKADAY2025) || defined(CONFIG_BSP_TARGET_MCH2022)
    return GUI_BACKGROUND_HEXAGONS;
#else
    return GUI_BACKGROUND_PLAIN;
#endif
}

uint8_t theme_get_background(void) {
    uint8_t automatic = theme_get_automatic_background();
    uint8_t pattern   = automatic;
    nvs_settings_get_u8("theme.pattern", automatic, &pattern);
    return pattern < GUI_BACKGROUND_COUNT ? pattern : automatic;
}

void theme_set_background(uint8_t pattern) {
    nvs_settings_set_u8("theme.pattern", pattern);
}

gui_theme_t* get_theme(void) {
    return (gui_theme_t*)&theme;
}
