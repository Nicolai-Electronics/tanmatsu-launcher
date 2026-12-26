#include "about.h"
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "gui_style.h"
#include "icons.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "pax_types.h"

void menu_about(void) {
    gui_theme_t* theme = get_theme();
    pgui_elem_t* text  = gui_text_new(theme->footer.text_font, theme->footer.text_font->default_size,
                                      theme->footer.text_font->default_size + 2);
    if (text != NULL) {
        gui_text_add_line(text, "Tanmatsu launcher firmware");
        gui_text_add_line(text, "Copyright Nicolai Electronics 2025");
        gui_text_add_line(text, "Library authors:");
        gui_text_add_line(text, " - Copyright (c) 2021-2023 Julian Scheffers");
        gui_text_add_line(text, " - Copyright (c) 2024 Orange-Murker");
        gui_text_add_line(text, " - Jeroen Domburg");
    }
    menu_run_text(text, ((gui_element_icontext_t[]){{get_icon(ICON_INFO), "About"}}), 1, MENU_FOOTER_BACK_ONLY, NULL,
                  0, NULL);
}
