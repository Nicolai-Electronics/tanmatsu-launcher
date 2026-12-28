#include <sys/time.h>
#include <time.h>
#include "about.h"
#include "bsp/input.h"
#include "bsp/rtc.h"
#include "common/display.h"
#include "common/theme.h"
#include "esp_log.h"
#include "gui_element_footer.h"
#include "gui_style.h"
#include "icons.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "menu/message_dialog.h"
#include "ntp.h"
#include "nvs.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_text.h"
#include "pax_types.h"
#include "sdkconfig.h"
#include "settings_clock_timezone.h"
#include "timezone.h"

#if defined(GAMEPAD_UI)
#define FOOTER_LEFT_ITEMS \
    ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_B " Back"}, {NULL, MCH2022_SYM_MENU " Timezone"}})
#define FOOTER_LEFT_COUNT  2
#define FOOTER_RIGHT_ITEMS ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_SELECT " NTP"}})
#else
#define FOOTER_LEFT_ITEMS                                            \
    ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"},           \
                                {get_icon(ICON_F1), "Back"},         \
                                {get_icon(ICON_F2), "Set timezone"}, \
                                {get_icon(ICON_F3), "Toggle NTP"}})
#define FOOTER_LEFT_COUNT  4
#define FOOTER_RIGHT_ITEMS ((gui_element_icontext_t[]){{NULL, " ← / → Navigate ↑ / ↓ Modify value"}})
#endif
#define DATE_TEXT_SIZE 45
#define TIME_TEXT_SIZE 90

void adjust_date_time(uint8_t selection, int8_t delta) {
    time_t     now      = time(NULL);
    struct tm* timeinfo = localtime(&now);

    switch (selection) {
        case 0:
            timeinfo->tm_mday += delta;
            break;
        case 1:
            timeinfo->tm_mon += delta;
            break;
        case 2:
            timeinfo->tm_year += delta;
            break;
        case 3:
            timeinfo->tm_hour += delta;
            break;
        case 4:
            timeinfo->tm_min += delta;
            break;
        case 5:
            timeinfo->tm_sec += delta;
            break;
        default:
            break;
    }
    time_t new_time = mktime(timeinfo);

    if (new_time < 0) {
        new_time = 0;
    }

    struct timeval rtc_timeval = {
        .tv_sec  = new_time,
        .tv_usec = 0,
    };
    settimeofday(&rtc_timeval, NULL);
    bsp_rtc_set_time(new_time);
}

// ---- Date/time element: the date and time boxes with the selected field (0-2: day, month, year; 3-5: hour, minute,
// second) highlighted. Left/Right select a field, Up/Down change it. Drawn exactly as before.

typedef struct {
    uint8_t selection;
} clock_data_t;

static pgui_type_t* clock_type = NULL;

static pax_rect_t time_box_at(pax_vec2_t position, gui_theme_t const* theme) {
    float     box_width = position.x1 - position.x0;
    pax_vec2f time_size = pax_text_size(pax_font_sky_mono, TIME_TEXT_SIZE, "00:00:00");
    return (pax_rect_t){
        .x = position.x0 + (box_width / 2) - (time_size.x / 2),
        .y = position.y0 + time_size.y + theme->menu.vertical_padding,
        .w = time_size.x,
        .h = time_size.y,
    };
}

static void clock_draw(pax_buf_t* buffer, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* pgui_theme,
                       uint32_t flags) {
    (void)pgui_theme;
    (void)flags;
    gui_theme_t const* theme     = gui_elements_get_theme();
    uint8_t            selection = ((clock_data_t*)pgui_get_custom_data(elem))->selection;
    pax_vec2i          size      = pgui_get_size(elem);
    pax_vec2_t         position  = {pos.x, pos.y, pos.x + size.x, pos.y + size.y};

    float date_font_size = DATE_TEXT_SIZE;
    float time_font_size = TIME_TEXT_SIZE;

    char text_buffer[80];

    time_t     now      = time(NULL);
    struct tm* timeinfo = localtime(&now);

    float box_width = position.x1 - position.x0;

    pax_vec2f date_selection_size =
        (selection < 3) ? pax_text_size(pax_font_sky_mono, date_font_size, selection < 2 ? "00" : "0000")
                        : ((pax_vec2f){0});
    pax_vec2f date_selection_offset_element = pax_text_size(pax_font_sky_mono, date_font_size, "00-");
    float     date_selection_offset         = date_selection_offset_element.x * selection;

    pax_vec2f date_size = pax_text_size(pax_font_sky_mono, date_font_size, "00-00-0000");
    strftime(text_buffer, sizeof(text_buffer), "%d-%m-%Y", timeinfo);

    pax_rect_t date_box = {
        .x = position.x0 + (box_width / 2) - (date_size.x / 2),
        .y = position.y0,
        .w = date_size.x,
        .h = date_size.y,
    };

    pax_draw_rect(buffer, theme->palette.color_active_background, date_box.x, date_box.y, date_box.w, date_box.h);
    if (selection < 3) {
        pax_draw_rect(buffer, theme->palette.color_highlight_secondary, date_box.x + date_selection_offset, date_box.y,
                      date_selection_size.x, date_box.h);
    }
    pax_draw_text(buffer, theme->palette.color_active_foreground, pax_font_sky_mono, date_font_size, date_box.x,
                  date_box.y, text_buffer);

    pax_vec2f time_selection_size =
        (selection >= 3) ? pax_text_size(pax_font_sky_mono, time_font_size, "00") : ((pax_vec2f){0});
    pax_vec2f time_selection_offset_element = pax_text_size(pax_font_sky_mono, time_font_size, "00:");
    float     time_selection_offset         = time_selection_offset_element.x * (selection - 3);
    strftime(text_buffer, sizeof(text_buffer), "%H:%M:%S", timeinfo);

    pax_rect_t time_box = time_box_at(position, theme);

    pax_draw_rect(buffer, theme->palette.color_active_background, time_box.x, time_box.y, time_box.w, time_box.h);
    if (selection >= 3) {
        pax_draw_rect(buffer, theme->palette.color_highlight_secondary, time_box.x + time_selection_offset, time_box.y,
                      time_selection_size.x, time_box.h);
    }
    pax_draw_text(buffer, theme->palette.color_foreground, pax_font_sky_mono, time_font_size, time_box.x, time_box.y,
                  text_buffer);
}

static pgui_resp_t clock_event(pax_vec2i gfx_size, pax_vec2i pos, pgui_elem_t* elem, pgui_theme_t const* theme,
                               uint32_t flags, pgui_event_t event) {
    (void)gfx_size;
    (void)pos;
    (void)theme;
    (void)flags;
    if (event.type != PGUI_EVENT_TYPE_PRESS) {
        return PGUI_RESP_IGNORED;
    }
    clock_data_t* data = pgui_get_custom_data(elem);
    switch (event.input) {
        case PGUI_INPUT_LEFT:
            if (data->selection > 0) {
                data->selection--;
            }
            break;
        case PGUI_INPUT_RIGHT:
            if (data->selection < 5) {
                data->selection++;
            }
            break;
        case PGUI_INPUT_UP:
            adjust_date_time(data->selection, 1);
            break;
        case PGUI_INPUT_DOWN:
            adjust_date_time(data->selection, -1);
            break;
        default:
            return PGUI_RESP_IGNORED;
    }
    pgui_enable_flags(elem, PGUI_FLAG_DIRTY);
    return PGUI_RESP_CAPTURED;
}

static pgui_elem_t* clock_new(void) {
    if (clock_type == NULL) {
        clock_type = pgui_type_create("clock", PGUI_TYPE_ID_CUSTOM, sizeof(clock_data_t));
        pgui_type_set_draw(clock_type, clock_draw);
        pgui_type_set_event(clock_type, clock_event);
    }
    pgui_elem_t* elem = pgui_new_custom(clock_type);
    if (elem != NULL) {
        pgui_enable_flags(elem, PGUI_FLAG_NOBACKGROUND | PGUI_FLAG_NOBORDER | PGUI_FLAG_NOPADDING);
    }
    return elem;
}

// ---- Screen

typedef struct {
    const timezone_t* zone;
    bool              ntp;
} clock_screen_state_t;

static void get_timezone(const timezone_t** zone) {
    char timezone_name[32] = {0};
    timezone_nvs_get("system", "timezone", timezone_name, sizeof(timezone_name));
    timezone_get_name(timezone_name, zone);
}

// Timezone and NTP lines under the time box (full redraws only, as before)
static void draw_settings(gui_screen_t* screen, pax_buf_t* buffer, bool full) {
    if (!full) {
        return;
    }
    clock_screen_state_t* state      = screen->user_ctx;
    gui_theme_t*          theme      = get_theme();
    pax_vec2_t            position   = menu_calc_position(buffer, theme);
    pax_rect_t            time_box   = time_box_at(position, theme);
    char                  text_buffer[80];
    if (state->zone != NULL) {
        snprintf(text_buffer, sizeof(text_buffer), "Timezone: %s", state->zone->name);
        pax_draw_text(buffer, theme->palette.color_foreground, theme->menu.text_font,
                      theme->menu.text_font->default_size, position.x0,
                      time_box.y + time_box.h + theme->menu.vertical_padding + 40, text_buffer);
    }
    snprintf(text_buffer, sizeof(text_buffer), "NTP: %s", state->ntp ? "Enabled" : "Disabled");
    pax_draw_text(buffer, theme->palette.color_foreground, theme->menu.text_font, theme->menu.text_font->default_size,
                  position.x0,
                  time_box.y + time_box.h + theme->menu.vertical_padding * 2 + theme->menu.text_font->default_size + 40,
                  text_buffer);
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    clock_screen_state_t* state = screen->user_ctx;
    if (event->type != INPUT_EVENT_TYPE_NAVIGATION || !event->args_navigation.state) {
        return GUI_SCREEN_INPUT_PASS;
    }
    switch (event->args_navigation.key) {
        case BSP_INPUT_NAVIGATION_KEY_F2:
        case BSP_INPUT_NAVIGATION_KEY_MENU:
            menu_clock_timezone(display_get_buffer(), get_theme());
            get_timezone(&state->zone);
            return GUI_SCREEN_INPUT_REDRAW;
        case BSP_INPUT_NAVIGATION_KEY_F3:
        case BSP_INPUT_NAVIGATION_KEY_SELECT:
            state->ntp = !state->ntp;
            ntp_set_enabled(state->ntp);
            return GUI_SCREEN_INPUT_REDRAW;
        default:
            return GUI_SCREEN_INPUT_PASS;
    }
}

// The clock ticks: redraw the boxes
static void on_refresh(gui_screen_t* screen) {
    pgui_enable_flags(screen->root, PGUI_FLAG_DIRTY);
}

void menu_settings_clock(void) {
    clock_screen_state_t state = {.zone = NULL, .ntp = ntp_get_enabled()};
    get_timezone(&state.zone);

    pgui_elem_t* clock = clock_new();
    if (clock == NULL) {
        return;
    }
    gui_screen_t screen = {
        .root               = clock,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_CLOCK), "Clock configuration"}}),
        .header_count       = 1,
        .footer_left        = FOOTER_LEFT_ITEMS,
        .footer_left_count  = FOOTER_LEFT_COUNT,
        .footer_right       = FOOTER_RIGHT_ITEMS,
        .footer_right_count = 1,
        .home_is_back       = true,
        .refresh_ms         = 500,
        .on_input           = on_input,
        .on_refresh         = on_refresh,
        .on_draw            = draw_settings,
        .user_ctx           = &state,
    };
    gui_screen_run(&screen);
    pgui_delete(clock);
}
