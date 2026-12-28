#include <math.h>
#include "bsp/input.h"
#include "common/display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "gui_osk_edit.h"
#include "gui_style.h"
#include "icons.h"
#include "message_dialog.h"
#include "pax_gfx.h"
#include "pax_types.h"

#if defined(GAMEPAD_UI)
#define FOOTER_LEFT  ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_HOME " Back"}}), 1
#define FOOTER_RIGHT ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_B " Delete"}, {NULL, MCH2022_SYM_A " Type"}}), 2
#else
#define FOOTER_LEFT  ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}}), 2
#define FOOTER_RIGHT ((gui_element_icontext_t[]){{NULL, "⏎ Accept"}}), 1
#endif

static void render(pax_buf_t* buffer, gui_theme_t* theme, bool partial, bool icons, const char* title) {
    render_base_screen_statusbar(buffer, theme, !partial, !partial || icons, !partial,
                                 ((gui_element_icontext_t[]){{get_icon(ICON_EXTENSION), (char*)title}}), 1, FOOTER_LEFT,
                                 FOOTER_RIGHT);
}

// The on-screen keyboard, for text fields on devices without a keyboard (gui_text_field's editor hook). Text fields
// are edited in place when there is a keyboard.
void menu_textedit(pax_buf_t* buffer, gui_theme_t* theme, const char* title, char* text, size_t size,
                   bool* out_accepted) {
    QueueHandle_t input_event_queue = NULL;
    ESP_ERROR_CHECK(bsp_input_get_queue(&input_event_queue));
    render(buffer, theme, false, true, title);

    // The keyboard window between the header and footer; where it has to be smaller than usual (kami) it leaves out
    // its title bar and hint line (the header shows the title)
    gui_osk_ctx_t kb_ctx    = {0};
    float         top       = theme->header.height + theme->header.vertical_margin * 2;
    float         available = pax_buf_get_height(buffer) - top - theme->footer.height - theme->footer.vertical_margin * 2;
    float         w         = fminf(260, pax_buf_get_width(buffer));
    float         h         = fminf(180, available);
    float         x         = (pax_buf_get_width(buffer) - w) / 2;
    float         y         = h < 180 ? top + (available - h) / 2 : (pax_buf_get_height(buffer) - h) / 2;
    gui_osk_edit_init(&kb_ctx, buffer, x, y, w, h, h < 180 ? NULL : title, h < 180 ? NULL : "", text, size);
#if defined(CONFIG_BSP_TARGET_KAMI)
    // The keyboard's own blues don't exist on the e-paper: the theme's black, white and red (palette indices there)
    kb_ctx.text_col     = theme->palette.color_foreground;
    kb_ctx.bg_col       = theme->palette.color_background;
    kb_ctx.sel_col      = theme->menu.palette.color_highlight_primary;
    kb_ctx.sel_text_col = theme->palette.color_background;
#endif
    gui_osk_edit_loop(&kb_ctx, buffer, NULL);
    display_blit_buffer(buffer);

    while (1) {
        bool              force_flush = false;
        bsp_input_event_t event;
        if (xQueueReceive(input_event_queue, &event, pdMS_TO_TICKS(MENU_INPUT_REFRESH_TIMEOUT)) == pdTRUE) {
            switch (event.type) {
                case INPUT_EVENT_TYPE_NAVIGATION: {
                    switch (event.args_navigation.key) {
                        case BSP_INPUT_NAVIGATION_KEY_ESC:
                        case BSP_INPUT_NAVIGATION_KEY_F1:
                        case BSP_INPUT_NAVIGATION_KEY_HOME: {
                            if (event.args_navigation.state) {
                                gui_osk_edit_destroy(&kb_ctx, out_accepted, text, size);
                                return;
                            }
                            break;
                        }
                        case BSP_INPUT_NAVIGATION_KEY_F2:
                        case BSP_INPUT_NAVIGATION_KEY_SELECT:
                            gui_osk_edit_navigation_event(&kb_ctx, GUI_OSK_MODESELECT, event.args_navigation.state);
                            break;
                        case BSP_INPUT_NAVIGATION_KEY_UP:
                            gui_osk_edit_navigation_event(&kb_ctx, GUI_OSK_UP, event.args_navigation.state);
                            break;
                        case BSP_INPUT_NAVIGATION_KEY_DOWN: {
                            gui_osk_edit_navigation_event(&kb_ctx, GUI_OSK_DOWN, event.args_navigation.state);
                            break;
                        }
                        case BSP_INPUT_NAVIGATION_KEY_LEFT:
                            gui_osk_edit_navigation_event(&kb_ctx, GUI_OSK_LEFT, event.args_navigation.state);
                            break;
                        case BSP_INPUT_NAVIGATION_KEY_RIGHT: {
                            gui_osk_edit_navigation_event(&kb_ctx, GUI_OSK_RIGHT, event.args_navigation.state);
                            break;
                        }
                        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B:
                        case BSP_INPUT_NAVIGATION_KEY_BACKSPACE: {
                            if (event.args_navigation.modifiers & BSP_INPUT_MODIFIER_SHIFT) {
                                gui_osk_edit_navigation_event(&kb_ctx, GUI_OSK_DELETE_AFTER,
                                                              event.args_navigation.state);
                            } else {
                                gui_osk_edit_navigation_event(&kb_ctx, GUI_OSK_DELETE_BEFORE,
                                                              event.args_navigation.state);
                            }
                            break;
                        }
                        case BSP_INPUT_NAVIGATION_KEY_RETURN:
                        case BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A:
                        case BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS: {
                            gui_osk_edit_navigation_event(&kb_ctx, GUI_OSK_CHARSELECT, event.args_navigation.state);
                            break;
                        }
                        default:
                            break;
                    }
                    break;
                }
                default:
                    break;
            }
        } else {
            force_flush = true;
            render(buffer, theme, true, true, title);
        }
        bool flush = false;
        gui_osk_edit_loop(&kb_ctx, buffer, &flush);
        if (flush || force_flush) {
            display_blit_buffer(buffer);
        }

        bool accepted = false;
        gui_osk_edit_get_accepted(&kb_ctx, &accepted);
        if (accepted) {
            gui_osk_edit_destroy(&kb_ctx, out_accepted, text, size);
            return;
        }
    }
}
