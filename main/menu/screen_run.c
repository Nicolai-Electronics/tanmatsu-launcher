#include "screen_run.h"
#include "common/device.h"
#include "common/display.h"
#include "common/theme.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "gamepad_ui.h"
#include "gui_elements.h"
#include "gui_pgui.h"
#include "menu_helpers.h"
#include "message_dialog.h"
#include "pax_gfx.h"
#include "textedit.h"

void gui_screen_exit(gui_screen_t* screen, int result) {
    screen->exit   = true;
    screen->result = result;
}

void gui_screen_request_redraw(gui_screen_t* screen) {
    screen->full_redraw = true;
}

void gui_screen_commit_text(gui_screen_t* screen) {
    gui_text_field_commit_selected(screen->root);
}

// Text fields without in-place editing: the on-screen keyboard
static bool edit_text(char const* title, char* text, size_t size) {
    bool accepted = false;
    menu_textedit(display_get_buffer(), get_theme(), title, text, size, &accepted);
    return accepted;
}

// Theme and layout: done before every full redraw, because a callback may have changed the theme
static void prepare_layout(gui_screen_t* screen, pax_buf_t* buffer) {
    gui_theme_t* theme = get_theme();
    gui_pgui_theme_from(theme, &screen->theme);
    gui_elements_set_theme(theme);
    gui_text_field_set_inline(device_text_entry_inline());
    pax_vec2_t area = menu_calc_position(buffer, theme);
    pgui_set_pos2(screen->root, (int)area.x0, (int)area.y0 + screen->reserve_top);
    pgui_set_size2(screen->root, (int)(area.x1 - area.x0) - screen->reserve_right,
                   (int)(area.y1 - area.y0) - screen->reserve_top - screen->reserve_bottom);
    pgui_enable_flags(screen->root, PGUI_FLAG_FIX_WIDTH | PGUI_FLAG_FIX_HEIGHT);
    pax_vec2i gfx_size = {(int)pax_buf_get_width(buffer), (int)pax_buf_get_height(buffer)};
    pgui_calc_layout(gfx_size, screen->root, &screen->theme);
}

// Default handling of keys that leave the screen, before pgui sees the event. Returns true if the screen should exit.
static bool leaves_screen_before_pgui(gui_screen_t* screen, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return false;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_F1:
            return true;
#if defined(GAMEPAD_UI)
        case BSP_INPUT_NAVIGATION_KEY_HOME:  // The Home button, not a text cursor key
            return screen->home_is_back;
#endif
        default:
            return false;
    }
}

static void handle_event(gui_screen_t* screen, pax_buf_t* buffer, bsp_input_event_t const* event) {
    if (screen->on_input) {
        gui_screen_input_t handled = screen->on_input(screen, event);
        if (handled == GUI_SCREEN_INPUT_REDRAW) {
            screen->full_redraw = true;
        }
        if (handled != GUI_SCREEN_INPUT_PASS || screen->exit) {
            return;
        }
    }

    if (device_text_entry_mode_changed(event)) {
        screen->full_redraw = true;  // Footer hints and text fields may change
        return;
    }

    if (leaves_screen_before_pgui(screen, event)) {
        gui_screen_exit(screen, GUI_SCREEN_RESULT_BACK);
        return;
    }

    pgui_event_t pevents[2];
    size_t       count    = gui_pgui_event_from_bsp(event, pevents);
    pax_vec2i    gfx_size = {(int)pax_buf_get_width(buffer), (int)pax_buf_get_height(buffer)};
    for (size_t i = 0; i < count && !screen->exit; i++) {
        pgui_resp_t resp = pgui_event(gfx_size, screen->root, &screen->theme, pevents[i]);
        bool        press = pevents[i].type == PGUI_EVENT_TYPE_PRESS;
        if (resp == PGUI_RESP_CAPTURED_DIRTY) {
            screen->full_redraw = true;  // E.g. a closed dropdown: its list was drawn outside its own area
        } else if (resp == PGUI_RESP_IGNORED && press) {
            if (pevents[i].input == PGUI_INPUT_BACK ||
                (pevents[i].input == PGUI_INPUT_HOME && screen->home_is_back)) {
                gui_screen_exit(screen, GUI_SCREEN_RESULT_BACK);
            }
        } else if (resp != PGUI_RESP_IGNORED && press && pevents[i].input == PGUI_INPUT_ACCEPT) {
            // The element's callback may have shown another screen (as menu_run_list() does after an action)
            screen->full_redraw = true;
        }
    }
}

int gui_screen_run(gui_screen_t* screen) {
    pax_buf_t*    buffer            = display_get_buffer();
    QueueHandle_t input_event_queue = NULL;
    ESP_ERROR_CHECK(bsp_input_get_queue(&input_event_queue));

    gui_text_field_set_editor(edit_text);
    screen->exit        = false;
    screen->result      = GUI_SCREEN_RESULT_BACK;
    screen->full_redraw = true;
    bool refresh_icons  = true;

    while (1) {
        bool full = screen->full_redraw;
        if (screen->on_before_draw) {
            gui_element_icontext_t* footer_left  = screen->footer_left;
            gui_element_icontext_t* footer_right = screen->footer_right;
            screen->on_before_draw(screen, full);
            if (screen->footer_left != footer_left || screen->footer_right != footer_right) {
                full = true;  // The footer changed: the status bar is drawn only on full redraws
            }
        }
        if (full) {
            prepare_layout(screen, buffer);
        }
        if (full || refresh_icons) {
            render_base_screen_statusbar(buffer, get_theme(), full, true, full, screen->header, screen->header_count,
                                         screen->footer_left, screen->footer_left_count, screen->footer_right,
                                         screen->footer_right_count);
        }
        if (full) {
            pgui_draw(buffer, screen->root, &screen->theme);
        } else {
            pgui_redraw(buffer, screen->root, &screen->theme);
        }
        if (screen->on_draw) {
            screen->on_draw(screen, buffer, full);
        }
        display_blit_buffer(buffer);
        screen->full_redraw = false;
        refresh_icons       = false;

        bsp_input_event_t event;
        if (xQueueReceive(input_event_queue, &event,
                          pdMS_TO_TICKS(screen->refresh_ms > 0 ? screen->refresh_ms : MENU_INPUT_REFRESH_TIMEOUT)) == pdTRUE) {
            handle_event(screen, buffer, &event);
        } else {
            if (screen->on_refresh) {
                screen->on_refresh(screen);
            }
            refresh_icons = true;
        }
        if (screen->exit) {
            pgui_elem_t* field = gui_text_field_selected(screen->root);
            if (screen->discard_text_on_exit) {
                gui_text_field_discard(field);
            } else {
                gui_text_field_finish(field);
            }
            return screen->result;
        }
    }
}
