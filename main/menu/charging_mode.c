#include "charging_mode.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/led.h"
#include "bsp/power.h"
#include "common/display.h"
#include "device_settings.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "gui_background.h"
#include "gui_style.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "pax_types.h"

static const char TAG[] = "charging mode";

#define SCREEN_TIMEOUT_MS      10000
#define POWER_OFF_DELAY_MS     30000
#define REFRESH_INTERVAL_MS    1000
#define PRECHARGE_THRESHOLD_MV 3000

static const char HINT[] = "Short press power button to return to menu";

typedef enum {
    POWER_OFF_NONE,
    POWER_OFF_DISCONNECTED,
    POWER_OFF_CHARGED,
} power_off_reason_t;

typedef struct {
    int  percentage;  // -1: unknown
    char status[96];
} charging_view_t;

static int battery_percentage(bool valid, bsp_power_battery_information_t const* info) {
    if (!valid || !info->battery_available) {
        return -1;
    }
    return (int)lround(fmin(fmax(info->remaining_percentage, 0.0), 100.0));
}

static bool charging_completed(bool valid, bsp_power_battery_information_t const* info) {
    return valid && info->power_supply_available && !info->charging_disabled && !info->battery_charging &&
           battery_percentage(valid, info) == 100;
}

static void describe(bool valid, bsp_power_battery_information_t const* info, power_off_reason_t power_off_reason,
                     TickType_t power_off_remaining, charging_view_t* out_view) {
    out_view->percentage = battery_percentage(valid, info);

    char*         status  = out_view->status;
    size_t        size    = sizeof(out_view->status);
    unsigned long seconds = (pdTICKS_TO_MS(power_off_remaining) + 999) / 1000;
    if (power_off_reason == POWER_OFF_DISCONNECTED) {
        snprintf(status, size, "Charger disconnected, device will power off in %lu second%s", seconds,
                 seconds == 1 ? "" : "s");
    } else if (power_off_reason == POWER_OFF_CHARGED) {
        snprintf(status, size, "Charging completed, device will power off in %lu second%s", seconds,
                 seconds == 1 ? "" : "s");
    } else if (!valid) {
        snprintf(status, size, "Battery status unavailable");
    } else if (!info->battery_available) {
        snprintf(status, size, "No battery detected");
    } else if (!info->power_supply_available) {
        snprintf(status, size, "Not charging, no charger connected");
    } else if (info->charging_disabled) {
        snprintf(status, size, "Charger connected, charging disabled");
    } else if (info->battery_charging) {
        char const* phase = info->voltage < PRECHARGE_THRESHOLD_MV ? "Pre-charging" : "Charging";
        if (info->current_charging_current > 0) {
            snprintf(status, size, "%s at %u mA", phase, info->current_charging_current);
        } else {
            snprintf(status, size, "%s", phase);
        }
    } else {
        snprintf(status, size, "Charger connected, not charging");
    }
}

static void fit_text(pax_font_t const* font, float size, char const* text, float max_width, char* out,
                     size_t out_size) {
    snprintf(out, out_size, "%s", text);
    if (pax_text_size(font, size, out).x <= max_width) {
        return;
    }
    size_t length = strlen(out);
    char*  split  = NULL;
    for (char* space = strchr(out, ' '); space != NULL; space = strchr(space + 1, ' ')) {
        if (split == NULL ||
            labs((long)(space - out) * 2 - (long)length) < labs((long)(split - out) * 2 - (long)length)) {
            split = space;
        }
    }
    if (split != NULL) {
        *split = '\n';
    }
}

static void render(pax_buf_t* buffer, gui_theme_t* theme, charging_view_t const* view) {
    pax_col_t            fg             = theme->palette.color_foreground;
    pax_col_t            bg             = theme->palette.color_background;
    gui_element_style_t* footer         = &theme->footer;
    float                width          = pax_buf_get_width(buffer);
    float                height         = pax_buf_get_height(buffer);
    float                max_text_width = width - 2 * fmaxf(footer->horizontal_margin, 4);

    gui_background_fill(buffer, theme, 0, 0, width, height);

    char hint[sizeof(HINT)];
    fit_text(footer->text_font, footer->text_height, HINT, max_text_width, hint, sizeof(hint));
    float box_height  = footer->height + footer->vertical_margin * 2;
    float hint_height = pax_text_size(footer->text_font, footer->text_height, hint).y;
    float hint_y = height - box_height + (box_height - footer->text_height) / 2 - (hint_height - footer->text_height);

    char status[sizeof(view->status)];
    fit_text(footer->text_font, footer->text_height, view->status, max_text_width, status, sizeof(status));
    float status_height = pax_text_size(footer->text_font, footer->text_height, status).y;

    pax_font_t const* percentage_font = theme->header.text_font;
    float             base_size       = percentage_font->default_size;

    float bar_width   = roundf(width * 0.55f);
    float bar_height  = roundf(height / 8);
    float border      = fmaxf(2, roundf(bar_height / 20));
    float gap         = fmaxf(2, roundf(bar_height / 12));
    bar_height        = fmaxf(bar_height, ceilf(base_size * 1.25f) + 2 * (border + gap));
    float nub_width   = fmaxf(3, roundf(bar_height / 8));
    float nub_height  = roundf(bar_height * 0.4f);
    float spacing     = roundf(bar_height / 4);
    float bar_x       = roundf((width - bar_width) / 2);
    float bar_y       = roundf((hint_y - bar_height - spacing - status_height) / 2);
    float fill_x      = bar_x + border + gap;
    float fill_y      = bar_y + border + gap;
    float fill_width  = bar_width - 2 * (border + gap);
    float fill_height = bar_height - 2 * (border + gap);
    float filled      = view->percentage > 0 ? roundf(fill_width * view->percentage / 100.0f) : 0;

    pax_simple_rect(buffer, fg, bar_x, bar_y, bar_width, bar_height);
    pax_simple_rect(buffer, fg, bar_x + bar_width, bar_y + roundf((bar_height - nub_height) / 2), nub_width,
                    nub_height);
    pax_simple_rect(buffer, bg, bar_x + border, bar_y + border, bar_width - 2 * border, bar_height - 2 * border);
    pax_simple_rect(buffer, fg, fill_x, fill_y, filled, fill_height);

    char percentage[16];
    if (view->percentage >= 0) {
        snprintf(percentage, sizeof(percentage), "%d%%", view->percentage);
    } else {
        snprintf(percentage, sizeof(percentage), "--%%");
    }
    float     percentage_size = base_size * fmaxf(1, floorf(fill_height * 0.75f / base_size));
    pax_vec2f percentage_dims = pax_text_size(percentage_font, percentage_size, percentage);
    float     text_x          = roundf(fill_x + (fill_width - percentage_dims.x) / 2);
    float     text_y          = roundf(fill_y + (fill_height - percentage_dims.y) / 2);
    pax_clip(buffer, fill_x, fill_y, filled, fill_height);
    pax_draw_text(buffer, bg, percentage_font, percentage_size, text_x, text_y, percentage);
    pax_clip(buffer, fill_x + filled, fill_y, fill_width - filled, fill_height);
    pax_draw_text(buffer, fg, percentage_font, percentage_size, text_x, text_y, percentage);
    pax_noclip(buffer);

    pax_center_text(buffer, fg, footer->text_font, footer->text_height, roundf(width / 2), bar_y + bar_height + spacing,
                    status);

    pax_right_text(buffer, fg, footer->text_font, footer->text_height, width - fmaxf(footer->horizontal_margin, 4),
                   hint_y, hint);

    display_blit_buffer(buffer);
}

static void blank(pax_buf_t* buffer) {
    bsp_display_set_backlight_brightness(0);
    pax_background(buffer, 0xFF000000);
    display_blit_buffer(buffer);
}

static bool is_key_press(bsp_input_event_t const* event) {
    switch (event->type) {
        case INPUT_EVENT_TYPE_NAVIGATION:
            return event->args_navigation.state;
        case INPUT_EVENT_TYPE_KEYBOARD:
            return true;
        case INPUT_EVENT_TYPE_SCANCODE:
            return (event->args_scancode.scancode & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) == 0;
        default:
            return false;
    }
}

static bool deadline_passed(TickType_t now, TickType_t deadline) {
    return (int32_t)(now - deadline) >= 0;
}

static TickType_t ticks_until(TickType_t now, TickType_t deadline) {
    return deadline_passed(now, deadline) ? 0 : deadline - now;
}

typedef struct {
    power_off_reason_t reason;
    TickType_t         at;
    bool               charger_connected;
} power_off_timer_t;

static void power_off_start(power_off_timer_t* timer, power_off_reason_t reason, TickType_t now) {
    timer->reason = reason;
    timer->at     = now + pdMS_TO_TICKS(POWER_OFF_DELAY_MS);
    ESP_LOGI(TAG, "%s, powering off in %d seconds",
             reason == POWER_OFF_DISCONNECTED ? "Charger disconnected" : "Charging completed",
             POWER_OFF_DELAY_MS / 1000);
}

static void power_off_update(power_off_timer_t* timer, bool valid, bsp_power_battery_information_t const* info,
                             TickType_t now) {
    if (!valid) {
        return;
    }
    bool connected = info->power_supply_available;
    if (timer->charger_connected && !connected) {
        power_off_start(timer, POWER_OFF_DISCONNECTED, now);
    } else if (timer->reason == POWER_OFF_DISCONNECTED && connected) {
        timer->reason = POWER_OFF_NONE;
        ESP_LOGI(TAG, "Charger connected again, power off cancelled");
    } else if (timer->reason == POWER_OFF_CHARGED && info->battery_charging) {
        timer->reason = POWER_OFF_NONE;
        ESP_LOGI(TAG, "Charging again, power off cancelled");
    }
    if (timer->reason == POWER_OFF_NONE && charging_completed(valid, info)) {
        power_off_start(timer, POWER_OFF_CHARGED, now);
    }
    timer->charger_connected = connected;
}

void charging_mode(pax_buf_t* buffer, gui_theme_t* theme) {
    QueueHandle_t input_event_queue = NULL;
    ESP_ERROR_CHECK(bsp_input_get_queue(&input_event_queue));

    bool    always_on          = display_is_epaper();
    uint8_t display_brightness = 100;
    bsp_display_get_backlight_brightness(&display_brightness);

    bsp_power_battery_information_t information        = {0};
    bool                            valid              = bsp_power_get_battery_information(&information) == ESP_OK;
    bool                            screen_on          = true;
    bool                            power_button_latch = false;
    TickType_t                      now                = xTaskGetTickCount();
    TickType_t                      screen_off_at      = now + pdMS_TO_TICKS(SCREEN_TIMEOUT_MS);
    TickType_t                      next_refresh       = now + pdMS_TO_TICKS(REFRESH_INTERVAL_MS);
    power_off_timer_t               power_off          = {
        .reason            = POWER_OFF_NONE,
        .charger_connected = valid && information.power_supply_available,
    };
    power_off_update(&power_off, valid, &information, now);

    charging_view_t view = {0};
    describe(valid, &information, power_off.reason, ticks_until(now, power_off.at), &view);
    charging_view_t shown = view;

    bsp_input_set_backlight_brightness(0);
    bsp_led_set_brightness(3);
    render(buffer, theme, &view);

    while (1) {
        TickType_t wait = ticks_until(now, next_refresh);
        if (screen_on && !always_on) {
            TickType_t remaining = ticks_until(now, screen_off_at);
            wait                 = remaining < wait ? remaining : wait;
        }
        if (power_off.reason != POWER_OFF_NONE) {
            TickType_t remaining = ticks_until(now, power_off.at);
            wait                 = remaining < wait ? remaining : wait;
        }

        bsp_input_event_t event;
        bool              wake = false;
        if (xQueueReceive(input_event_queue, &event, wait) == pdTRUE) {
            if (event.type == INPUT_EVENT_TYPE_ACTION && event.args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON) {
                if (event.args_action.state) {
                    power_button_latch = true;
                } else if (power_button_latch) {
                    device_settings_apply();
                    return;
                }
            } else if (is_key_press(&event)) {
                wake = true;
            }
        }
        now = xTaskGetTickCount();

        if (deadline_passed(now, next_refresh)) {
            valid = bsp_power_get_battery_information(&information) == ESP_OK;
            power_off_update(&power_off, valid, &information, now);
            next_refresh = now + pdMS_TO_TICKS(REFRESH_INTERVAL_MS);
        }

        if (power_off.reason != POWER_OFF_NONE && deadline_passed(now, power_off.at)) {
            ESP_LOGI(TAG, "Powering off");
            esp_err_t res = bsp_power_off(false);
            ESP_LOGE(TAG, "Failed to power off: %s", esp_err_to_name(res));
            power_off.reason = POWER_OFF_NONE;
        }

        if (wake) {
            screen_off_at = now + pdMS_TO_TICKS(SCREEN_TIMEOUT_MS);
        }

        if (!always_on && screen_on && !wake && deadline_passed(now, screen_off_at)) {
            screen_on = false;
            blank(buffer);
            continue;
        }

        if (screen_on || wake) {
            describe(valid, &information, power_off.reason, ticks_until(now, power_off.at), &view);
            if (!screen_on || view.percentage != shown.percentage || strcmp(view.status, shown.status) != 0) {
                render(buffer, theme, &view);
                shown = view;
            }
            if (!screen_on) {
                bsp_display_set_backlight_brightness(display_brightness);
                screen_on = true;
            }
        }
    }
}
