// Unit tests of launcher code that doesn't need a running launcher: the pgui glue (components/gui/gui_pgui.c).
// Exit code 0 if all checks pass.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "common/theme.h"
#include "gui_pgui.h"
#include "host.h"
#include "host_png.h"
#include "unit_test.h"

int unit_failures = 0;

// The unit tests run no launcher, so there is no frontend to wait for input or show frames
void host_frontend_wait_input(uint64_t timeout_us) {
    (void)timeout_us;
}

void host_frontend_display_updated(void) {
}

int unit_display_width(void) {
    return (int)host_display_get_info()->ui_width;
}

int unit_display_height(void) {
    return (int)host_display_get_info()->ui_height;
}

void unit_save_png(pax_buf_t* buffer, char const* test, char const* what) {
    int      w   = pax_buf_get_width(buffer), h = pax_buf_get_height(buffer);
    uint8_t* rgb = malloc((size_t)w * h * 3);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            pax_col_t c = pax_get_pixel(buffer, x, y);
            uint8_t*  p = rgb + ((size_t)y * w + x) * 3;
            p[0] = c >> 16;
            p[1] = c >> 8;
            p[2] = c;
        }
    }
    mkdir("unit-test", 0755);
    char path[256];
    snprintf(path, sizeof(path), "unit-test/%s-%s.png", test, what);
    host_png_write(path, rgb, w, h);
    free(rgb);
    printf("  saved %s\n", path);
}

static size_t nav(bsp_input_navigation_key_t key, bool state, uint32_t modifiers, pgui_event_t out[2]) {
    bsp_input_event_t event = {.type = INPUT_EVENT_TYPE_NAVIGATION,
                               .args_navigation = {.key = key, .modifiers = modifiers, .state = state}};
    return gui_pgui_event_from_bsp(&event, out);
}

static size_t chr(char c, uint32_t modifiers, pgui_event_t out[2]) {
    bsp_input_event_t event = {.type = INPUT_EVENT_TYPE_KEYBOARD, .args_keyboard = {.ascii = c, .modifiers = modifiers}};
    event.args_keyboard.utf8[0] = c;
    return gui_pgui_event_from_bsp(&event, out);
}

static void test_input(void) {
    pgui_event_t e[2];
    static const struct {
        bsp_input_navigation_key_t key;
        pgui_input_t               input;
    } mapped[] = {
        {BSP_INPUT_NAVIGATION_KEY_UP, PGUI_INPUT_UP},           {BSP_INPUT_NAVIGATION_KEY_DOWN, PGUI_INPUT_DOWN},
        {BSP_INPUT_NAVIGATION_KEY_LEFT, PGUI_INPUT_LEFT},       {BSP_INPUT_NAVIGATION_KEY_RIGHT, PGUI_INPUT_RIGHT},
        {BSP_INPUT_NAVIGATION_KEY_TAB, PGUI_INPUT_NEXT},        {BSP_INPUT_NAVIGATION_KEY_HOME, PGUI_INPUT_HOME},
        {BSP_INPUT_NAVIGATION_KEY_END, PGUI_INPUT_END},         {BSP_INPUT_NAVIGATION_KEY_PGUP, PGUI_INPUT_PGUP},
        {BSP_INPUT_NAVIGATION_KEY_PGDN, PGUI_INPUT_PGDN},       {BSP_INPUT_NAVIGATION_KEY_RETURN, PGUI_INPUT_ACCEPT},
        {BSP_INPUT_NAVIGATION_KEY_GAMEPAD_A, PGUI_INPUT_ACCEPT}, {BSP_INPUT_NAVIGATION_KEY_JOYSTICK_PRESS, PGUI_INPUT_ACCEPT},
        {BSP_INPUT_NAVIGATION_KEY_ESC, PGUI_INPUT_BACK},        {BSP_INPUT_NAVIGATION_KEY_GAMEPAD_B, PGUI_INPUT_BACK},
    };
    for (size_t i = 0; i < sizeof(mapped) / sizeof(mapped[0]); i++) {
        CHECK(nav(mapped[i].key, true, 0, e) == 1 && e[0].input == mapped[i].input && e[0].type == PGUI_EVENT_TYPE_PRESS &&
                  e[0].value == 0,
              "navigation key %d press", mapped[i].key);
        CHECK(nav(mapped[i].key, false, 0, e) == 1 && e[0].input == mapped[i].input &&
                  e[0].type == PGUI_EVENT_TYPE_RELEASE,
              "navigation key %d release", mapped[i].key);
    }

    static const bsp_input_navigation_key_t dropped[] = {
        BSP_INPUT_NAVIGATION_KEY_F1,      BSP_INPUT_NAVIGATION_KEY_F6,      BSP_INPUT_NAVIGATION_KEY_MENU,
        BSP_INPUT_NAVIGATION_KEY_START,   BSP_INPUT_NAVIGATION_KEY_SELECT,  BSP_INPUT_NAVIGATION_KEY_SUPER,
        BSP_INPUT_NAVIGATION_KEY_SPACE_L, BSP_INPUT_NAVIGATION_KEY_SPACE_M, BSP_INPUT_NAVIGATION_KEY_SPACE_R,
        BSP_INPUT_NAVIGATION_KEY_VOLUME_UP, BSP_INPUT_NAVIGATION_KEY_GAMEPAD_X,
    };
    for (size_t i = 0; i < sizeof(dropped) / sizeof(dropped[0]); i++) {
        CHECK(nav(dropped[i], true, 0, e) == 0, "navigation key %d should not reach pgui", dropped[i]);
    }

    CHECK(nav(BSP_INPUT_NAVIGATION_KEY_BACKSPACE, true, 0, e) == 1 && e[0].value == '\b' &&
              e[0].input == PGUI_INPUT_NONE && e[0].type == PGUI_EVENT_TYPE_PRESS,
          "Backspace");
    CHECK(nav(BSP_INPUT_NAVIGATION_KEY_BACKSPACE, true, BSP_INPUT_MODIFIER_SHIFT_L, e) == 1 && e[0].value == 0x7F,
          "Shift+Backspace deletes after the cursor");

    CHECK(chr('a', 0, e) == 2 && e[0].value == 'a' && e[0].type == PGUI_EVENT_TYPE_PRESS && e[1].value == 'a' &&
              e[1].type == PGUI_EVENT_TYPE_RELEASE && e[0].input == PGUI_INPUT_NONE,
          "character: press and release");
    CHECK(chr(' ', 0, e) == 2 && e[0].value == ' ', "space character");
    CHECK(chr('~', 0, e) == 2, "last printable character");
    // Keys that also send a navigation event: their character must not arrive twice
    CHECK(chr('\b', 0, e) == 0, "backspace character dropped");
    CHECK(chr('\t', 0, e) == 0, "tab character dropped");
    CHECK(chr('\n', 0, e) == 0 && chr('\r', 0, e) == 0, "newline characters dropped");
    CHECK(chr(0x1B, 0, e) == 0 && chr(0x7F, 0, e) == 0, "escape and delete characters dropped");
    CHECK(chr((char)0xC3, 0, e) == 0, "non-ASCII dropped");

    CHECK(gui_pgui_modkeys_from_bsp(BSP_INPUT_MODIFIER_SHIFT_R | BSP_INPUT_MODIFIER_CTRL_L | BSP_INPUT_MODIFIER_ALT_R |
                                    BSP_INPUT_MODIFIER_CAPSLOCK) ==
              (PGUI_MODKEY_R_SHIFT | PGUI_MODKEY_L_CTRL | PGUI_MODKEY_R_ALT | PGUI_MODKEY_CAPS),
          "modifiers");
    CHECK(chr('A', BSP_INPUT_MODIFIER_SHIFT_L, e) == 2 && e[0].modkeys == PGUI_MODKEY_L_SHIFT, "character modifiers");

    bsp_input_event_t other = {.type = INPUT_EVENT_TYPE_SCANCODE};
    CHECK(gui_pgui_event_from_bsp(&other, e) == 0, "scancode events dropped");
    other.type = INPUT_EVENT_TYPE_ACTION;
    CHECK(gui_pgui_event_from_bsp(&other, e) == 0, "action events dropped");
}

static bool in_palette(pax_col_t color, gui_palette_t const* palette) {
    pax_col_t const* colors = (pax_col_t const*)palette;
    for (size_t i = 0; i < sizeof(*palette) / sizeof(pax_col_t); i++) {
        if (colors[i] == color) return true;
    }
    return false;
}

static void test_theme(void) {
    theme_initialize();
    gui_theme_t const* theme = get_theme();
    pgui_theme_t       out;
    gui_pgui_theme_from(theme, &out);

    CHECK(out.font == theme->menu.text_font && out.font_size == theme->menu.text_height, "font from the menu style");
    CHECK(out.dims.rounding == 0, "no rounding");
    CHECK(in_palette(out.scroll.bg_col, &theme->menu.palette) && in_palette(out.scroll.fg_col, &theme->menu.palette),
          "scrollbar colors from the menu palette");
    for (int v = 0; v < PGUI_NUM_VARIANTS; v++) {
        gui_palette_t const* source  = v == PGUI_VARIANT_PANEL ? &theme->header.palette : &theme->menu.palette;
        pax_col_t const*     colors  = (pax_col_t const*)&out.palette[v];
        for (size_t i = 0; i < sizeof(pgui_palette_t) / sizeof(pax_col_t); i++) {
            CHECK(in_palette(colors[i], source), "variant %d color %zu (0x%08x) is not a launcher theme color", v, i,
                  (unsigned)colors[i]);
        }
    }
}

int main(void) {
    test_input();
    test_theme();
    test_gui_elements();
    printf("%s: %s\n", HOST_DEVICE, unit_failures ? "FAILED" : "all checks passed");
    return unit_failures ? 1 : 0;
}
