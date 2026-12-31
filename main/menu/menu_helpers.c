#include "menu_helpers.h"
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "gui_style.h"
#include "icons.h"
#include "menu/message_dialog.h"
#include "menu/screen_run.h"
#include "gui_elements.h"
#include "pax_gfx.h"

pax_vec2_t menu_calc_position(pax_buf_t* buffer, gui_theme_t* theme) {
    int        header_height = theme->header.height + (theme->header.vertical_margin * 2);
    int        footer_height = theme->footer.height + (theme->footer.vertical_margin * 2);
    pax_vec2_t position      = {
        .x0 = theme->menu.horizontal_margin + theme->menu.horizontal_padding,
        .y0 = header_height + theme->menu.vertical_margin + theme->menu.vertical_padding,
        .x1 = pax_buf_get_width(buffer) - theme->menu.horizontal_margin - theme->menu.horizontal_padding,
        .y1 = pax_buf_get_height(buffer) - footer_height - theme->menu.vertical_margin - theme->menu.vertical_padding,
    };
    return position;
}

typedef enum {
    MENU_RUN_MODE_LIST,
    MENU_RUN_MODE_GRID,
} menu_run_mode_t;

typedef struct {
    gui_screen_t     screen;
    menu_t*          menu;
    menu_action_cb_t action_cb;
    void*            user_ctx;
} menu_run_ctx_t;

// Actions may change the menu_t (e.g. the Theme screen moves its "X" with menu_set_value()): copy that to the items
static void menu_run_sync_items(menu_run_ctx_t* ctx) {
    for (size_t index = 0; index < menu_get_length(ctx->menu); index++) {
        pgui_elem_t* item = pgui_child_get(ctx->screen.root, (ptrdiff_t)index);
        if (item == NULL) break;
        gui_item_set_value(item, menu_get_value(ctx->menu, index));
        gui_item_set_right_text(item, menu_get_right_aligned_text(ctx->menu, index));
    }
}

// Accept on the list or grid: run the action for the selected item; it may leave the menu
static void menu_run_on_accept(pgui_elem_t* container) {
    menu_run_ctx_t* ctx  = pgui_get_userdata(container);
    pgui_elem_t*    item = pgui_child_get(container, pgui_get_selection(container));
    if (ctx->action_cb && item != NULL) {
        if (ctx->action_cb(pgui_get_userdata(item), ctx->user_ctx)) {
            gui_screen_exit(&ctx->screen, 0);
        } else {
            menu_run_sync_items(ctx);
        }
    }
}

static void menu_run_internal(menu_t* menu, gui_element_icontext_t* header, size_t header_count,
                              gui_element_icontext_t* footer_left, size_t footer_left_count,
                              gui_element_icontext_t* footer_right, size_t footer_right_count,
                              menu_action_cb_t action_cb, void* user_ctx, bool home_is_back, menu_run_mode_t mode) {
    menu_run_ctx_t ctx = {
        .screen =
            {
                .root               = gui_menu_build(menu, mode == MENU_RUN_MODE_GRID),
                .header             = header,
                .header_count       = header_count,
                .footer_left        = footer_left,
                .footer_left_count  = footer_left_count,
                .footer_right       = footer_right,
                .footer_right_count = footer_right_count,
                .home_is_back       = home_is_back,
            },
        .menu      = menu,
        .action_cb = action_cb,
        .user_ctx  = user_ctx,
    };
    if (ctx.screen.root == NULL) {
        menu_free(menu);
        return;
    }
    pgui_set_userdata(ctx.screen.root, &ctx);
    pgui_set_callback(ctx.screen.root, menu_run_on_accept);
    gui_screen_run(&ctx.screen);
    pgui_delete_recursive(ctx.screen.root);
    menu_free(menu);
}

void menu_run_list(menu_t* menu, gui_element_icontext_t* header, size_t header_count,
                   gui_element_icontext_t* footer_left, size_t footer_left_count, gui_element_icontext_t* footer_right,
                   size_t footer_right_count, menu_action_cb_t action_cb, void* user_ctx, bool home_is_back) {
    menu_run_internal(menu, header, header_count, footer_left, footer_left_count, footer_right, footer_right_count,
                      action_cb, user_ctx, home_is_back, MENU_RUN_MODE_LIST);
}

void menu_run_grid(menu_t* menu, gui_element_icontext_t* header, size_t header_count,
                   gui_element_icontext_t* footer_left, size_t footer_left_count, gui_element_icontext_t* footer_right,
                   size_t footer_right_count, menu_action_cb_t action_cb, void* user_ctx, bool home_is_back) {
#ifdef CONFIG_LAUNCHER_MENU_AS_LIST
    menu_run_mode_t mode = MENU_RUN_MODE_LIST;
#else
    menu_run_mode_t mode = MENU_RUN_MODE_GRID;
#endif
    menu_run_internal(menu, header, header_count, footer_left, footer_left_count, footer_right, footer_right_count,
                      action_cb, user_ctx, home_is_back, mode);
}

void menu_run_text(pgui_elem_t* text, gui_element_icontext_t* header, size_t header_count,
                   gui_element_icontext_t* footer_left, size_t footer_left_count, gui_element_icontext_t* footer_right,
                   size_t footer_right_count, void (*on_refresh)(gui_screen_t* screen)) {
    if (text == NULL) {
        return;
    }
    gui_screen_t screen = {
        .root               = text,
        .header             = header,
        .header_count       = header_count,
        .footer_left        = footer_left,
        .footer_left_count  = footer_left_count,
        .footer_right       = footer_right,
        .footer_right_count = footer_right_count,
        .on_refresh         = on_refresh,
    };
    gui_screen_run(&screen);
    pgui_delete(text);
}
