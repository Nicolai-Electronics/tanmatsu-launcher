#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "common/display.h"
#include "common/theme.h"
#include "common/theme_presets.h"
#include "device_information.h"
#include "gui_elements.h"
#include "gui_menu.h"
#include "icons.h"
#include "menu/color_editor.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "nvs_settings.h"
#include "pax_gfx.h"

// The theme settings (see THEMES.md, section 5): light or dark, base color, accent color, reset. A change applies
// right away. The color rows are only shown on full-color displays and the mode row not on e-paper (light only).

typedef enum {
    ROW_DARK,
    ROW_BASE,
    ROW_ACCENT,
    ROW_BACKGROUND,
    ROW_RESET,
} row_t;

typedef enum {
    PICK_BASE,
    PICK_ACCENT,
} pick_t;

// A choice in a color list. THEME_COLOR_NONE is "Automatic".
typedef struct {
    char const* name;
    pax_col_t   color;
    pax_col_t   accent;  // Combinations (Commodore) also set the accent; THEME_COLOR_NONE: only the color
    bool        custom;  // Opens the custom color editor
} choice_t;

#define MAX_CHOICES 12

static gui_screen_t* theme_screen = NULL;
static pax_buf_t     base_swatch;
static pax_buf_t     accent_swatch;
static pax_buf_t     no_swatch;  // An empty space of the same size, so the labels line up
static pax_buf_t     choice_swatches[MAX_CHOICES];
static choice_t      choices[MAX_CHOICES];
static size_t        choice_count = 0;
static pick_t        picking      = PICK_BASE;

// ---- Helpers -------------------------------------------------------------------------------------------------------

static int swatch_size(void) {
    return get_theme()->menu.list_entry_height * 5 / 8;
}

// A square of the color with a border in the text color. Frees the buffer's previous swatch.
static void make_swatch(pax_buf_t* swatch, pax_col_t color) {
    if (pax_buf_get_width(swatch) > 0) {
        pax_buf_destroy(swatch);
    }
    int size = swatch_size();
    if (!pax_buf_init(swatch, NULL, size, size, PAX_BUF_32_8888ARGB)) {
        memset(swatch, 0, sizeof(*swatch));
        return;
    }
    pax_background(swatch, get_theme()->palette.color_foreground);
    pax_draw_rect(swatch, color | 0xFF000000, 1, 1, size - 2, size - 2);
}

static void free_swatch(pax_buf_t* swatch) {
    if (pax_buf_get_width(swatch) > 0) {
        pax_buf_destroy(swatch);
    }
    memset(swatch, 0, sizeof(*swatch));
}

static uint32_t stored_color(pick_t pick) {
    uint32_t color = THEME_COLOR_NONE;
    if (pick == PICK_BASE) {
        nvs_settings_get_theme_base(&color);
    } else {
        nvs_settings_get_theme_accent(&color);
    }
    return color;
}

// The color as the theme uses it (automatic colors resolved; THEME_COLOR_NONE for the default accent)
static pax_col_t effective_color(pick_t pick) {
    pax_col_t auto_base, auto_accent;
    theme_get_automatic_colors(&auto_base, &auto_accent);
    uint32_t stored = stored_color(pick);
    if (stored != THEME_COLOR_NONE) {
        return stored;
    }
    return pick == PICK_BASE ? auto_base : auto_accent;
}

// "Red", "Custom #3A7F00"
static void color_name(pax_col_t color, char* out, size_t size) {
    char const* name = theme_preset_name(color);
    if (name != NULL) {
        snprintf(out, size, "%s", name);
    } else {
        snprintf(out, size, "Custom #%06X", (unsigned)(color & 0xFFFFFF));
    }
}

// "Red (auto)", "Automatic", "Red", "Custom #3A7F00" (short: it is a value, next to the label)
static void setting_name(pick_t pick, char* out, size_t size) {
    pax_col_t color = effective_color(pick);
    if (stored_color(pick) != THEME_COLOR_NONE) {
        color_name(color, out, size);
    } else if (color == THEME_COLOR_NONE) {
        snprintf(out, size, "Automatic");
    } else {
        char name[32];
        color_name(color, name, sizeof(name));
        snprintf(out, size, "%s (auto)", name);
    }
}

// The swatch color of a setting: the default accent is shown as the theme's primary highlight
static pax_col_t swatch_color(pick_t pick) {
    pax_col_t color = effective_color(pick);
    return color != THEME_COLOR_NONE ? color : get_theme()->palette.color_highlight_primary;
}

static void apply_theme(void) {
    theme_initialize();
    unload_icons();
    load_icons(get_theme()->palette.color_foreground);
}

// ---- Color list ----------------------------------------------------------------------------------------------------

static void add_choice(char const* name, pax_col_t color, pax_col_t accent) {
    if (choice_count < MAX_CHOICES) {
        choices[choice_count++] = (choice_t){name, color, accent, false};
    }
}

static void on_choice(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item == NULL) {
        return;
    }
    choice_t const* choice = &choices[(size_t)pgui_get_userdata(item)];
    if (choice->custom) {
        // Start from the current color (the custom one, or what the theme uses now)
        pax_col_t color = choice->color;
        if (!menu_color_editor(picking == PICK_BASE ? "Custom color" : "Custom accent", picking == PICK_ACCENT,
                               &color)) {
            gui_screen_request_redraw(theme_screen);
            return;  // Back in the list
        }
        if (picking == PICK_BASE) {
            nvs_settings_set_theme_base(color);
        } else {
            nvs_settings_set_theme_accent(color);
        }
        apply_theme();
        gui_screen_exit(theme_screen, 0);
        return;
    }
    if (picking == PICK_BASE) {
        nvs_settings_set_theme_base(choice->color);
        if (choice->accent != THEME_COLOR_NONE) {
            nvs_settings_set_theme_accent(choice->accent);
        }
    } else {
        nvs_settings_set_theme_accent(choice->color);
    }
    apply_theme();
    gui_screen_exit(theme_screen, 0);
}

// Runs a list of choices (radio items) until one is picked or the user goes back, then deletes it
static void run_choice_list(pgui_elem_t* list, char* title) {
#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Select"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, "↑ / ↓ | ⏎ Select"}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_COLORS), title}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
    };
    gui_screen_t* parent = theme_screen;
    theme_screen         = &screen;
    gui_screen_run(&screen);
    theme_screen = parent;
    pgui_delete_recursive(list);
}

static void pick_color(pick_t pick) {
    picking      = pick;
    choice_count = 0;

    char      automatic[48];
    pax_col_t auto_base, auto_accent;
    theme_get_automatic_colors(&auto_base, &auto_accent);
    pax_col_t auto_color = pick == PICK_BASE ? auto_base : auto_accent;
    if (auto_color == THEME_COLOR_NONE) {
        snprintf(automatic, sizeof(automatic), "Automatic");
    } else {
        char name[32];
        color_name(auto_color, name, sizeof(name));
        snprintf(automatic, sizeof(automatic), "Automatic (%s)", name);
    }
    add_choice(automatic, THEME_COLOR_NONE, THEME_COLOR_NONE);

    theme_preset_t const* presets = pick == PICK_BASE ? theme_base_presets : theme_accent_presets;
    size_t preset_count           = pick == PICK_BASE ? theme_base_preset_count : theme_accent_preset_count;
    for (size_t i = 0; i < preset_count; i++) {
        add_choice(presets[i].name, presets[i].color, THEME_COLOR_NONE);
    }

#if defined(CONFIG_BSP_TARGET_TANMATSU)
    // The Commodore combination only on Commodore devices
    device_identity_t identity = {0};
    if (read_device_identity(&identity) == ESP_OK && identity.color == DEVICE_VARIANT_COLOR_COMMODORE) {
        if (pick == PICK_BASE) {
            add_choice("Commodore", THEME_COLOR_COMMODORE_BLUE, THEME_COLOR_COMMODORE_RED);
        } else {
            add_choice("Commodore red", THEME_COLOR_COMMODORE_RED, THEME_COLOR_NONE);
        }
    }
#endif

    // The custom color: marked when the stored color is none of the above
    uint32_t stored        = stored_color(pick);
    bool     stored_custom = stored != THEME_COLOR_NONE;
    for (size_t i = 0; i < choice_count; i++) {
        if (choices[i].color == stored) {
            stored_custom = false;
        }
    }
    static char custom_name[32];
    if (stored_custom) {
        snprintf(custom_name, sizeof(custom_name), "Custom #%06X", (unsigned)(stored & 0xFFFFFF));
    } else {
        snprintf(custom_name, sizeof(custom_name), "Custom color");
    }
    pax_col_t custom_start = stored_custom ? stored : effective_color(pick);
    if (custom_start == THEME_COLOR_NONE) {
        custom_start = get_theme()->palette.color_highlight_primary;
    }
    if (choice_count < MAX_CHOICES) {
        choices[choice_count++] = (choice_t){custom_name, custom_start, THEME_COLOR_NONE, true};
    }

    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return;
    }
    size_t selected = 0;
    for (size_t i = 0; i < choice_count; i++) {
        pax_col_t swatch = choices[i].color;
        if (swatch == THEME_COLOR_NONE) {
            swatch = auto_color != THEME_COLOR_NONE ? auto_color : get_theme()->palette.color_highlight_primary;
        }
        make_swatch(&choice_swatches[i], swatch);
        pgui_elem_t* item = gui_list_item_new(choices[i].name,
                                              pax_buf_get_width(&choice_swatches[i]) > 0 ? &choice_swatches[i] : NULL);
        if (item == NULL) {
            continue;
        }
        pgui_set_userdata(item, (void*)i);
        bool marked = choices[i].custom ? stored_custom : (!stored_custom && choices[i].color == stored);
        gui_item_set_check(item, GUI_CHECK_RADIO, marked);
        if (marked) {
            selected = i;
        }
        pgui_child_append(list, item);
    }
    gui_container_select(list, selected);
    pgui_set_callback(list, on_choice);

    run_choice_list(list, pick == PICK_BASE ? "Color" : "Accent");
    for (size_t i = 0; i < choice_count; i++) {
        free_swatch(&choice_swatches[i]);
    }
}

// ---- Background list -----------------------------------------------------------------------------------------------

static char const* const background_names[GUI_BACKGROUND_COUNT] = {"Plain", "Hexagons"};

static void on_background(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item != NULL) {
        theme_set_background((uintptr_t)pgui_get_userdata(item));
        apply_theme();
    }
    gui_screen_exit(theme_screen, 0);
}

static void pick_background(void) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return;
    }
    uint8_t current = theme_get_background();
    for (uintptr_t i = 0; i < GUI_BACKGROUND_COUNT; i++) {
        pgui_elem_t* item = gui_list_item_new(background_names[i], NULL);
        if (item != NULL) {
            pgui_set_userdata(item, (void*)i);
            gui_item_set_check(item, GUI_CHECK_RADIO, i == current);
            pgui_child_append(list, item);
        }
    }
    gui_container_select(list, current);
    pgui_set_callback(list, on_background);
    run_choice_list(list, "Background");
}

// ---- Settings list -------------------------------------------------------------------------------------------------

static void update_rows(pgui_elem_t* list) {
    char text[48];
    for (ptrdiff_t i = 0; pgui_child_get(list, i) != NULL; i++) {
        pgui_elem_t* item = pgui_child_get(list, i);
        switch ((row_t)(size_t)pgui_get_userdata(item)) {
            case ROW_DARK: {
                bool dark = false;
                nvs_settings_get_theme_dark(theme_get_automatic_dark(), &dark);
                gui_item_set_check(item, GUI_CHECK_BOX, dark);
                break;
            }
            case ROW_BASE:
                setting_name(PICK_BASE, text, sizeof(text));
                gui_item_set_value(item, text);
                make_swatch(&base_swatch, swatch_color(PICK_BASE));
                gui_item_set_icon(item, pax_buf_get_width(&base_swatch) > 0 ? &base_swatch : NULL);
                break;
            case ROW_ACCENT:
                setting_name(PICK_ACCENT, text, sizeof(text));
                gui_item_set_value(item, text);
                make_swatch(&accent_swatch, swatch_color(PICK_ACCENT));
                gui_item_set_icon(item, pax_buf_get_width(&accent_swatch) > 0 ? &accent_swatch : NULL);
                break;
            case ROW_BACKGROUND:
                gui_item_set_value(item, background_names[theme_get_background()]);
                break;
            default:
                break;
        }
    }
}

static void on_accept(pgui_elem_t* list) {
    pgui_elem_t* item = pgui_child_get(list, pgui_get_selection(list));
    if (item == NULL) {
        return;
    }
    switch ((row_t)(size_t)pgui_get_userdata(item)) {
        case ROW_DARK: {
            bool dark = false;
            nvs_settings_get_theme_dark(theme_get_automatic_dark(), &dark);
            nvs_settings_set_theme_dark(!dark);
            apply_theme();
            break;
        }
        case ROW_BASE:
            pick_color(PICK_BASE);
            break;
        case ROW_ACCENT:
            pick_color(PICK_ACCENT);
            break;
        case ROW_BACKGROUND:
            pick_background();
            break;
        case ROW_RESET:
            nvs_settings_set_theme_dark(theme_get_automatic_dark());
            nvs_settings_set_theme_base(THEME_COLOR_NONE);
            nvs_settings_set_theme_accent(THEME_COLOR_NONE);
            apply_theme();
            break;
    }
    update_rows(list);
    gui_screen_request_redraw(theme_screen);
}

static void add_row(pgui_elem_t* list, char const* label, row_t row) {
    bool         swatch = row == ROW_BASE || row == ROW_ACCENT;
    pgui_elem_t* item   = gui_list_item_new(label, !swatch && pax_buf_get_width(&no_swatch) > 0 ? &no_swatch : NULL);
    if (item != NULL) {
        pgui_set_userdata(item, (void*)row);
        pgui_child_append(list, item);
    }
}

void menu_settings_theme(void) {
    pgui_elem_t* list = gui_list_new();
    if (list == NULL) {
        return;
    }
    if (display_has_color()) {
        // Only rows next to swatches need the empty space
        int size = swatch_size();
        if (pax_buf_init(&no_swatch, NULL, size, size, PAX_BUF_32_8888ARGB)) {
            pax_background(&no_swatch, 0x00000000);
        } else {
            memset(&no_swatch, 0, sizeof(no_swatch));
        }
    }
    if (!display_is_epaper()) {
        add_row(list, "Dark mode", ROW_DARK);
    }
    if (display_has_color()) {
        add_row(list, "Color", ROW_BASE);
        add_row(list, "Accent", ROW_ACCENT);
    }
    if (!display_is_epaper()) {
        add_row(list, "Background", ROW_BACKGROUND);
    }
    add_row(list, "Reset to automatic", ROW_RESET);

    update_rows(list);
    gui_container_select(list, 0);
    pgui_set_callback(list, on_accept);

#if defined(GAMEPAD_UI)
    gui_element_icontext_t footer_left[]  = {{NULL, MCH2022_SYM_B " Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, MCH2022_SYM_A " Select"}};
#else
    gui_element_icontext_t footer_left[]  = {{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}};
    gui_element_icontext_t footer_right[] = {{NULL, "↑ / ↓ | ⏎ Select"}};
#endif
    gui_screen_t screen = {
        .root               = list,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_COLORS), "Theme"}}),
        .header_count       = 1,
        .footer_left        = footer_left,
        .footer_left_count  = sizeof(footer_left) / sizeof(footer_left[0]),
        .footer_right       = footer_right,
        .footer_right_count = sizeof(footer_right) / sizeof(footer_right[0]),
    };
    theme_screen = &screen;
    gui_screen_run(&screen);
    theme_screen = NULL;
    pgui_delete_recursive(list);
    free_swatch(&base_swatch);
    free_swatch(&accent_swatch);
    free_swatch(&no_swatch);
}
