#pragma once

// One event loop for screens built from pgui elements (step 1 of PLAN.md). Behaves like menu_run_list(): the status
// bar is drawn by render_base_screen_statusbar(), its icons and clock are refreshed every MENU_INPUT_REFRESH_TIMEOUT,
// the content is repainted only where pgui marked it dirty, and the buffer is blitted once per handled event.

#include <stdbool.h>
#include <stddef.h>
#include "bsp/input.h"
#include "gui_element_icontext.h"
#include "pax_gui.h"

#define GUI_SCREEN_RESULT_BACK (-1)  // gui_screen_run() result when the user left the screen with Back

typedef struct gui_screen gui_screen_t;

typedef enum {
    GUI_SCREEN_INPUT_PASS,     // Not handled: continue with the default handling and pgui
    GUI_SCREEN_INPUT_HANDLED,  // Handled: redraw what pgui marked dirty
    GUI_SCREEN_INPUT_REDRAW,   // Handled: redraw the whole screen (e.g. after opening another screen)
} gui_screen_input_t;

struct gui_screen {
    // Content, placed in the area between header and footer (menu_calc_position()). Not freed by gui_screen_run().
    pgui_elem_t* root;

    gui_element_icontext_t* header;
    size_t                  header_count;
    gui_element_icontext_t* footer_left;
    size_t                  footer_left_count;
    gui_element_icontext_t* footer_right;
    size_t                  footer_right_count;

    // Home leaves the screen (like menu_run_list()'s home_is_back). On devices with a keyboard Home first goes to the
    // selected element (e.g. a text field moves its cursor) and leaves the screen only if that ignores it.
    bool home_is_back;

    // Time between refreshes without input (on_refresh, status bar icons); 0: MENU_INPUT_REFRESH_TIMEOUT
    int refresh_ms;

    // Pixels at the top, bottom and right of the content area that the screen draws itself (in on_draw); root is laid
    // out in the rest.
    int reserve_top;
    int reserve_bottom;
    int reserve_right;

    // What happens to the text field being edited when the screen is left: false (default) saves its changes (screens
    // that save every change right away), true drops them (forms with an explicit save action; they call
    // gui_screen_commit_text() from that action first).
    bool discard_text_on_exit;

    // Optional: sees every input event first, for screen-level keys (F-keys, Menu, ...).
    gui_screen_input_t (*on_input)(gui_screen_t* screen, bsp_input_event_t const* event);
    // Optional: called every MENU_INPUT_REFRESH_TIMEOUT without input, before the status bar is refreshed. Can update
    // elements (they redraw if marked dirty).
    void (*on_refresh)(gui_screen_t* screen);
    // Optional: called before every draw (full: the whole screen will be redrawn), e.g. to pick the footer for the
    // selected element. Pointing footer_left or footer_right at another array redraws the whole screen.
    void (*on_before_draw)(gui_screen_t* screen, bool full);
    // Optional: draws extra content after the elements, before every blit (full: the whole screen was redrawn).
    void (*on_draw)(gui_screen_t* screen, pax_buf_t* buffer, bool full);
    void* user_ctx;

    // Internal state
    bool         exit;
    int          result;
    bool         full_redraw;
    pgui_theme_t theme;
};

// Runs the screen until gui_screen_exit() is called (from a callback) or the user goes back.
// Returns the result passed to gui_screen_exit(), or GUI_SCREEN_RESULT_BACK.
int gui_screen_run(gui_screen_t* screen);

// Leave the screen after the current event.
void gui_screen_exit(gui_screen_t* screen, int result);

// The pre-accept hook for forms: commits the text field being edited (if it has changes), editing continues.
void gui_screen_commit_text(gui_screen_t* screen);

// Redraw the whole screen after the current event (e.g. after a callback showed another screen or a dialog).
void gui_screen_request_redraw(gui_screen_t* screen);
