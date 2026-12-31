// Unit tests of launcher code that doesn't need a running launcher: the pgui glue (components/gui/gui_pgui.c), themes
// and the repository cache (unit_repository_cache.c).
// Exit code 0 if all checks pass.
#include <stdio.h>
#include <string.h>
#include "common/theme.h"
#include "common/theme_derive.h"
#include "common/theme_presets.h"
#include "device_information.h"
#include "gui_pgui.h"
#include "host.h"
#include "unit_test.h"

int unit_failures = 0;

// The unit tests run no launcher, so there is no frontend to wait for input or show frames
void host_frontend_wait_input(uint64_t timeout_us) {
    (void)timeout_us;
}

void host_frontend_display_updated(void) {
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

static bool same_palette(gui_palette_t const* a, gui_palette_t const* b) {
    return memcmp(a, b, sizeof(*a)) == 0;
}

static void print_palette(char const* label, gui_palette_t const* p) {
    printf("  %s: fg %08x bg %08x afg %08x abg %08x hl %08x %08x %08x\n", label, (unsigned)p->color_foreground,
           (unsigned)p->color_background, (unsigned)p->color_active_foreground, (unsigned)p->color_active_background,
           (unsigned)p->color_highlight_primary, (unsigned)p->color_highlight_secondary,
           (unsigned)p->color_highlight_tertiary);
}

// The themes that existed before derivation: (base, dark) must give exactly the old hand-written palette
static void test_theme_derive_fixed(void) {
#define OLD_LIGHT(c) {c, 0xFFEEEAEE, c, 0xFFFFFFFF, 0xFF01BC99, 0xFFFFCF53, 0xFFFF017F}
    static const struct {
        char const*   name;
        theme_input_t input;
        gui_palette_t expected;
    } old[] = {
        {"light", {THEME_COLOR_BLACK, THEME_COLOR_NONE, false}, OLD_LIGHT(0xFF340132)},
        {"dark",
         {THEME_COLOR_BLACK, THEME_COLOR_NONE, true},
         {0xFFFFFFFF, 0xFF000000, 0xFFFFFFFF, 0xFF000000, 0xFF71B7B4, 0xFFCFED58, 0xFFFE6158}},
        {"red", {THEME_COLOR_RED, THEME_COLOR_NONE, false}, OLD_LIGHT(0xFFC62828)},
        {"blue", {THEME_COLOR_BLUE, THEME_COLOR_NONE, false}, OLD_LIGHT(0xFF283593)},
        {"purple", {THEME_COLOR_PURPLE, THEME_COLOR_NONE, false}, OLD_LIGHT(0xFF6A1B9A)},
        {"orange", {THEME_COLOR_ORANGE, THEME_COLOR_NONE, false}, OLD_LIGHT(0xFFEF6C00)},
        {"green", {THEME_COLOR_GREEN, THEME_COLOR_NONE, false}, OLD_LIGHT(0xFF2E7D32)},
        {"commodore blue", {THEME_COLOR_COMMODORE_BLUE, THEME_COLOR_NONE, false}, OLD_LIGHT(0xFF081FB8)},
    };
#undef OLD_LIGHT
    for (size_t i = 0; i < sizeof(old) / sizeof(old[0]); i++) {
        gui_palette_t out;
        theme_derive(&old[i].input, &out);
        CHECK(same_palette(&out, &old[i].expected), "old theme %s changed", old[i].name);
        if (!same_palette(&out, &old[i].expected)) {
            print_palette("got", &out);
            print_palette("expected", &old[i].expected);
        }
    }

    // An accent replaces only the primary highlight of a fixed palette
    gui_palette_t plain, accented;
    theme_derive(&(theme_input_t){THEME_COLOR_BLACK, THEME_COLOR_NONE, false}, &plain);
    theme_derive(&(theme_input_t){THEME_COLOR_BLACK, THEME_COLOR_GOLD, false}, &accented);
    CHECK(accented.color_highlight_primary != plain.color_highlight_primary, "gold accent applied");
    accented.color_highlight_primary = plain.color_highlight_primary;
    CHECK(same_palette(&plain, &accented), "accent changes only the primary highlight");
}

// Other base and accent colors are derived: check the contrast rules over a spread of colors
static void test_theme_derive_rules(void) {
    static const pax_col_t colors[] = {0xFF000000, 0xFFFFFFFF, 0xFF808080, 0xFFFF0000, 0xFF00FF00, 0xFF0000FF,
                                       0xFFFFFF00, 0xFF00FFFF, 0xFFFF00FF, 0xFF3A7F00, 0xFF123456, 0xFFFEDCBA,
                                       0xFF7F7F00, 0xFFC0C0C0, 0xFF202020, THEME_COLOR_GOLD};
    size_t const     count    = sizeof(colors) / sizeof(colors[0]);
    for (int dark = 0; dark <= 1; dark++) {
        for (size_t b = 0; b < count; b++) {
            for (size_t a = 0; a <= count; a++) {
                theme_input_t in = {colors[b], a == count ? THEME_COLOR_NONE : colors[a], dark};
                gui_palette_t p;
                theme_derive(&in, &p);
                CHECK(theme_contrast(p.color_foreground, p.color_background) >= 7.0f &&
                          theme_contrast(p.color_active_foreground, p.color_active_background) >= 7.0f,
                      "text contrast, base %08x accent %08x dark %d", (unsigned)in.base, (unsigned)in.accent, dark);
                CHECK(theme_contrast(p.color_highlight_primary, p.color_active_background) >= 3.0f,
                      "accent contrast, base %08x accent %08x dark %d", (unsigned)in.base, (unsigned)in.accent, dark);
            }
        }
    }
}

// Device identity color → default base and accent (THEMES.md, section 2)
static void test_theme_identity(void) {
    static const struct {
        uint8_t   identity;
        pax_col_t base;
        pax_col_t accent;
    } cases[] = {
        {DEVICE_VARIANT_COLOR_NONE, THEME_COLOR_BLACK, THEME_COLOR_NONE},
        {DEVICE_VARIANT_COLOR_BLACK, THEME_COLOR_BLACK, THEME_COLOR_NONE},
        {DEVICE_VARIANT_COLOR_WHITE, THEME_COLOR_BLACK, THEME_COLOR_NONE},
        {DEVICE_VARIANT_COLOR_CYBERDECK, THEME_COLOR_BLACK, THEME_COLOR_GOLD},
        {DEVICE_VARIANT_COLOR_RED, THEME_COLOR_BLACK, THEME_COLOR_RED},
        {DEVICE_VARIANT_COLOR_GREEN, THEME_COLOR_BLACK, THEME_COLOR_GREEN},
        {DEVICE_VARIANT_COLOR_BLUE, THEME_COLOR_BLACK, THEME_COLOR_BLUE},
        {DEVICE_VARIANT_COLOR_PURPLE, THEME_COLOR_BLACK, THEME_COLOR_PURPLE},
        {DEVICE_VARIANT_COLOR_YELLOW, THEME_COLOR_BLACK, THEME_COLOR_YELLOW},
        {DEVICE_VARIANT_COLOR_RED_CYBERDECK, THEME_COLOR_RED, THEME_COLOR_GOLD},
        {DEVICE_VARIANT_COLOR_RED_WHITE, THEME_COLOR_BLACK, THEME_COLOR_RED},
        {DEVICE_VARIANT_COLOR_RED_BLACK, THEME_COLOR_BLACK, THEME_COLOR_RED},
        {DEVICE_VARIANT_COLOR_RED_BLUE, THEME_COLOR_BLACK, THEME_COLOR_RED},
        {DEVICE_VARIANT_COLOR_GREEN_BLUE, THEME_COLOR_BLACK, THEME_COLOR_GREEN},
        {DEVICE_VARIANT_COLOR_WHITE_PURPLE, THEME_COLOR_BLACK, THEME_COLOR_PURPLE},
        {DEVICE_VARIANT_COLOR_BLACK_GREEN, THEME_COLOR_BLACK, THEME_COLOR_GREEN},
        {DEVICE_VARIANT_COLOR_COMMODORE, THEME_COLOR_BLACK, THEME_COLOR_COMMODORE_BLUE},
        {DEVICE_VARIANT_COLOR_DEFEEST, THEME_COLOR_BLUE, THEME_COLOR_YELLOW},
        {DEVICE_VARIANT_COLOR_YELLOW_RED, THEME_COLOR_YELLOW, THEME_COLOR_RED},
        {DEVICE_VARIANT_COLOR_ORANGE_BLACK, THEME_COLOR_BLACK, THEME_COLOR_ORANGE},
        {DEVICE_VARIANT_COLOR_ORANGE_CYBERDECK, THEME_COLOR_BLACK, THEME_COLOR_ORANGE},
        {DEVICE_VARIANT_COLOR_CUSTOM, THEME_COLOR_BLACK, THEME_COLOR_NONE},
        {0x7F, THEME_COLOR_BLACK, THEME_COLOR_NONE},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        pax_col_t base, accent;
        theme_default_from_identity(cases[i].identity, &base, &accent);
        CHECK(base == cases[i].base && accent == cases[i].accent, "identity color 0x%02x: base %08x accent %08x",
              cases[i].identity, (unsigned)base, (unsigned)accent);
    }
    CHECK(!theme_default_dark_from_identity(DEVICE_VARIANT_COLOR_ORANGE_CYBERDECK), "orange cyberdeck: light");
    CHECK(theme_default_dark_from_identity(DEVICE_VARIANT_COLOR_ORANGE_BLACK), "orange and black: dark");
}

int main(void) {
    test_input();
    test_theme();
    test_theme_derive_fixed();
    test_theme_derive_rules();
    test_theme_identity();
    test_repository_cache();
    printf("%s: %s\n", HOST_DEVICE, unit_failures ? "FAILED" : "all checks passed");
    return unit_failures ? 1 : 0;
}
