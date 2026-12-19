// Checks that the pgui menu elements (components/gui/gui_elements.c) draw exactly what menu_render() and
// menu_render_grid() draw: the same menu is drawn both ways, then navigated, and both buffers are compared after
// every step (old: menu_navigate_*() + partial menu_render(); new: pgui_event() + pgui_redraw()).
#include <stdio.h>
#include <string.h>
#include "common/theme.h"
#include "gui_elements.h"
#include "gui_menu.h"
#include "gui_pgui.h"
#include "menu/menu_helpers.h"
#include "pax_gfx.h"
#include "unit_test.h"

#define WIDTH_MAX  1024
#define HEIGHT_MAX 1024

static pax_buf_t icon_small;  // A list icon
static pax_buf_t icon_large;  // A grid icon

static void make_icons(void) {
    pax_buf_init(&icon_small, NULL, 16, 16, PAX_BUF_32_8888ARGB);
    pax_background(&icon_small, 0);
    pax_draw_circle(&icon_small, 0xff102030, 8, 8, 6);
    pax_buf_init(&icon_large, NULL, 32, 32, PAX_BUF_32_8888ARGB);
    pax_background(&icon_large, 0);
    pax_simple_rect(&icon_large, 0xff304050, 4, 4, 24, 24);
}

static void item_text(size_t index, char* label, size_t size) {
    snprintf(label, size, "Item %zu with some text", index);
}

// Item i: every third has an icon; lists also get values (i % 4 == 1) or right-aligned text (i % 4 == 2)
static void build(menu_t* menu, pgui_elem_t* container, size_t count, bool grid) {
    menu_initialize(menu);
    for (size_t i = 0; i < count; i++) {
        char label[40];
        item_text(i, label, sizeof(label));
        pax_buf_t* icon  = i % 3 == 0 ? (grid ? &icon_large : &icon_small) : NULL;
        char const* value = (!grid && i % 4 == 1) ? "A value" : NULL;
        menu_insert_item_value_icon(menu, label, value, NULL, NULL, -1, icon);
        if (!grid && i % 4 == 2) {
            menu_set_right_aligned_text(menu, i, "right");
        }
        if (container == NULL) continue;  // Built from the menu_t with gui_menu_build()
        pgui_elem_t* item = grid ? gui_tile_new(label, icon) : gui_list_item_new(label, icon);
        if (value) gui_item_set_value(item, value);
        if (!grid && i % 4 == 2) gui_item_set_right_text(item, "right");
        pgui_child_append(container, item);
    }
}

static size_t compare(pax_buf_t* a, pax_buf_t* b) {
    size_t differing = 0;
    for (int y = 0; y < pax_buf_get_height(a); y++) {
        for (int x = 0; x < pax_buf_get_width(a); x++) {
            if (pax_get_pixel_raw(a, x, y) != pax_get_pixel_raw(b, x, y)) differing++;
        }
    }
    return differing;
}

typedef enum { KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT } key_t2;

static void run_case(char const* name, bool grid, size_t count, key_t2 const* keys, size_t key_count, bool from_menu) {
    gui_theme_t* theme = get_theme();
    pax_buf_t    old_buf, new_buf;
    int          w = unit_display_width(), h = unit_display_height();
    pax_buf_init(&old_buf, NULL, w, h, PAX_BUF_24_888RGB);
    pax_buf_init(&new_buf, NULL, w, h, PAX_BUF_24_888RGB);
    pax_background(&old_buf, theme->palette.color_background);
    pax_background(&new_buf, theme->palette.color_background);

    pax_vec2_t   area = menu_calc_position(&old_buf, theme);
    menu_t       menu = {0};
    pgui_elem_t* root = NULL;
    if (from_menu) {
        build(&menu, NULL, count, grid);
        menu_set_position(&menu, count / 2);  // Starts with another item selected
        menu_set_position(&menu, count / 2);
        root = gui_menu_build(&menu, grid);
    } else {
        root = grid ? gui_grid_new() : gui_list_new();
        build(&menu, root, count, grid);
    }

    pgui_theme_t ptheme;
    gui_pgui_theme_from(theme, &ptheme);
    gui_elements_set_theme(theme);
    pgui_set_pos2(root, (int)area.x0, (int)area.y0);
    pgui_set_size2(root, (int)(area.x1 - area.x0), (int)(area.y1 - area.y0));
    pgui_enable_flags(root, PGUI_FLAG_FIX_WIDTH | PGUI_FLAG_FIX_HEIGHT);
    pax_vec2i gfx_size = {w, h};
    pgui_calc_layout(gfx_size, root, &ptheme);

    if (grid) menu_render_grid(&old_buf, &menu, area, theme, false);
    else menu_render(&old_buf, &menu, area, theme, false);
    pgui_draw(&new_buf, root, &ptheme);
    size_t diff = compare(&old_buf, &new_buf);
    CHECK(diff == 0, "%s: first draw: %zu pixels differ", name, diff);
    if (diff) {
        unit_save_png(&old_buf, name, "first-old");
        unit_save_png(&new_buf, name, "first-new");
    }

    for (size_t k = 0; k < key_count && diff == 0; k++) {
        pgui_input_t input = PGUI_INPUT_NONE;
        switch (keys[k]) {
            case KEY_UP:
                if (grid) menu_navigate_previous_row(&menu, theme);
                else menu_navigate_previous(&menu);
                input = PGUI_INPUT_UP;
                break;
            case KEY_DOWN:
                if (grid) menu_navigate_next_row(&menu, theme);
                else menu_navigate_next(&menu);
                input = PGUI_INPUT_DOWN;
                break;
            case KEY_LEFT:
                if (grid) menu_navigate_previous(&menu);
                input = PGUI_INPUT_LEFT;
                break;
            case KEY_RIGHT:
                if (grid) menu_navigate_next(&menu);
                input = PGUI_INPUT_RIGHT;
                break;
        }
        if (grid) menu_render_grid(&old_buf, &menu, area, theme, true);
        else menu_render(&old_buf, &menu, area, theme, true);
        pgui_event(gfx_size, root, &ptheme, (pgui_event_t){.type = PGUI_EVENT_TYPE_PRESS, .input = input});
        pgui_event(gfx_size, root, &ptheme, (pgui_event_t){.type = PGUI_EVENT_TYPE_RELEASE, .input = input});
        pgui_redraw(&new_buf, root, &ptheme);
        CHECK((size_t)pgui_get_selection(root) == menu_get_position(&menu), "%s: key %zu: selection %td, expected %zu",
              name, k, pgui_get_selection(root), menu_get_position(&menu));
        diff = compare(&old_buf, &new_buf);
        CHECK(diff == 0, "%s: after key %zu: %zu pixels differ", name, k, diff);
        if (diff) {
            unit_save_png(&old_buf, name, "old");
            unit_save_png(&new_buf, name, "new");
        }
    }

    pgui_delete_recursive(root);
    menu_free(&menu);
    pax_buf_destroy(&old_buf);
    pax_buf_destroy(&new_buf);
}

void test_gui_elements(void) {
    make_icons();
    gui_theme_t* theme = get_theme();
    size_t       cells = theme->menu.grid_horizontal_count * theme->menu.grid_vertical_count;

    key_t2 down_up[64];
    size_t n = 0;
    for (int i = 0; i < 30; i++) down_up[n++] = KEY_DOWN;
    for (int i = 0; i < 30; i++) down_up[n++] = KEY_UP;
    run_case("list_short", false, 3, down_up, n, false);
    run_case("list_scrolling", false, 25, down_up, n, false);
    run_case("list_one", false, 1, down_up, 4, false);

    key_t2 grid_keys[64];
    n = 0;
    for (int i = 0; i < 12; i++) grid_keys[n++] = KEY_RIGHT;
    for (int i = 0; i < 6; i++) grid_keys[n++] = KEY_DOWN;
    for (int i = 0; i < 12; i++) grid_keys[n++] = KEY_LEFT;
    for (int i = 0; i < 6; i++) grid_keys[n++] = KEY_UP;
    grid_keys[n++] = KEY_LEFT;  // Wrap from the first item to the last
    grid_keys[n++] = KEY_DOWN;
    run_case("grid_short_row", true, cells > 1 ? cells - 1 : 1, grid_keys, n, false);
    run_case("grid_full", true, cells, grid_keys, n, false);
    run_case("grid_scrolling", true, cells * 2 + 1, grid_keys, n, false);
    run_case("list_from_menu", false, 25, down_up, 60, true);
    run_case("grid_from_menu", true, cells * 2 + 1, grid_keys, n, true);
    pax_buf_destroy(&icon_small);
    pax_buf_destroy(&icon_large);
}
