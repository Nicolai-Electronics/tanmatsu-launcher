#include "lora_information.h"
#include <math.h>
#include <string.h>
#include "bsp/device.h"
#include "bsp/input.h"
#include "common/display.h"
#include "common/theme.h"
#include "esp_log.h"
#include "gui_style.h"
#include "icons.h"
#include "lora.h"
#include "gui_elements.h"
#include "menu/menu_helpers.h"
#include "menu/screen_run.h"
#include "menu/message_dialog.h"
#include "nvs_settings_lora.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_text.h"
#include "pax_types.h"

static const char TAG[] = "LoRa information menu";

extern lora_handle_t* lora_get_handle(void);

#if defined(GAMEPAD_UI)
#define FOOTER_LEFT_ITEMS \
    ((gui_element_icontext_t[]){{NULL, MCH2022_SYM_B " Back"}, {NULL, MCH2022_SYM_SELECT " Store offset"}})
#define FOOTER_LEFT_COUNT 2
#else
#define FOOTER_LEFT_ITEMS \
    ((gui_element_icontext_t[]){{get_icon(ICON_ESC), "/"}, {get_icon(ICON_F1), "Back"}, {get_icon(ICON_F4), "Store offset"}})
#define FOOTER_LEFT_COUNT 3
#endif
#define TEXT_FONT    pax_font_sky_mono
#define TEXT_SIZE    18

#define NUM_PACKETS 10

typedef struct {
    lora_protocol_lora_packet_t packets[NUM_PACKETS];  // The last one receives
    float                       frequency_error;
    float                       frequency_error_avg;
    float                       applied_frequency_offset;
} lora_screen_state_t;

// All lines: status, configuration, errors (red) and the last received packets (half size, half pitch)
static void fill(pgui_elem_t* text, size_t num_packets, lora_protocol_lora_packet_t* packets, float frequency_error,
                 float frequency_error_avg, float applied_frequency_offset) {
    gui_text_clear(text);
    char text_buffer[256];

    lora_protocol_status_params_t status = {0};
    esp_err_t                     res    = lora_get_status(lora_get_handle(), &status);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read LoRa radio status: %s", esp_err_to_name(res));
        snprintf(text_buffer, sizeof(text_buffer), "Failed to read LoRa radio status");
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "%s", esp_err_to_name(res));
        gui_text_add_line(text, "%s", text_buffer);
    } else {
        snprintf(text_buffer, sizeof(text_buffer), "Radio identification: %s", status.version_string);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Radio type:           %s",
                 status.chip_type == LORA_PROTOCOL_CHIP_SX1268 ? "SX1268 (410 - 493 MHz)" : "SX1262 (850 - 930 MHz)");
        gui_text_add_line(text, "%s", text_buffer);
    }

    lora_protocol_mode_t mode = LORA_PROTOCOL_MODE_UNKNOWN;
    res                       = lora_get_mode(lora_get_handle(), &mode);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to get LoRa mode: %s", esp_err_to_name(res));
        snprintf(text_buffer, sizeof(text_buffer), "Failed to get LoRa mode");
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "%s", esp_err_to_name(res));
        gui_text_add_line(text, "%s", text_buffer);
    } else {
        snprintf(text_buffer, sizeof(text_buffer), "Current mode:         %s",
                 mode == LORA_PROTOCOL_MODE_STANDBY_RC     ? "Standby (RC)"
                 : mode == LORA_PROTOCOL_MODE_STANDBY_XOSC ? "Standby (XOSC)"
                 : mode == LORA_PROTOCOL_MODE_FS           ? "FS"
                 : mode == LORA_PROTOCOL_MODE_TX           ? "TX"
                 : mode == LORA_PROTOCOL_MODE_RX           ? "RX"
                                                           : "Unknown");
        gui_text_add_line(text, "%s", text_buffer);
    }

    lora_protocol_config_params_t config = {0};
    res                                  = lora_get_config(lora_get_handle(), &config);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read LoRa radio config: %s", esp_err_to_name(res));
        snprintf(text_buffer, sizeof(text_buffer), "Failed to read LoRa radio config");
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "%s", esp_err_to_name(res));
        gui_text_add_line(text, "%s", text_buffer);
    } else {
        snprintf(text_buffer, sizeof(text_buffer), "Frequency:            %.3f MHz",
                 (float)(config.frequency) / 1000000.0);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Spreading factor:     SF%d", config.spreading_factor);
        gui_text_add_line(text, "%s", text_buffer);
        float bandwidth_float = config.bandwidth;
        if (config.bandwidth == 7) bandwidth_float = 7.8;
        if (config.bandwidth == 10) bandwidth_float = 10.4;
        if (config.bandwidth == 15) bandwidth_float = 15.6;
        if (config.bandwidth == 20) bandwidth_float = 20.8;
        if (config.bandwidth == 31) bandwidth_float = 31.25;
        if (config.bandwidth == 41) bandwidth_float = 41.7;
        if (config.bandwidth == 62) bandwidth_float = 62.5;
        snprintf(text_buffer, sizeof(text_buffer), "Bandwidth:            %.1f kHz", bandwidth_float);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Coding rate:          4/%d", config.coding_rate);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Power:                %d dBm", config.power);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "CRC enabled:          %s", config.crc_enabled ? "Yes" : "No");
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Invert IQ:            %s", config.invert_iq ? "Yes" : "No");
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Low data rate opt. :  %s",
                 config.low_data_rate_optimization ? "Yes" : "No");
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Frequency error    :  %0.2f Hz (avg. %0.2f Hz)", frequency_error,
                 frequency_error_avg);
        gui_text_add_line(text, "%s", text_buffer);
        snprintf(text_buffer, sizeof(text_buffer), "Applied freq offset:  %0.2f Hz", applied_frequency_offset);
        gui_text_add_line(text, "%s", text_buffer);

        gui_text_set_color(text, 0xFFFF0000);
        if (status.errors & SX126X_ERROR_RC64K_CALIB_ERR)
            gui_text_add_line(text, "RC64K calibration error");
        if (status.errors & SX126X_ERROR_RC13M_CALIB_ERR)
            gui_text_add_line(text, "RC13M calibration error");
        if (status.errors & SX126X_ERROR_PLL_CALIB_ERR)
            gui_text_add_line(text, "PLL calibration error");
        if (status.errors & SX126X_ERROR_ADC_CALIB_ERR)
            gui_text_add_line(text, "ADC calibration error");
        if (status.errors & SX126X_ERROR_IMG_CALIB_ERR)
            gui_text_add_line(text, "Image calibration error");
        if (status.errors & SX126X_XOSC_START_ERR)
            gui_text_add_line(text, "XOSC start error");
        if (status.errors & SX126X_PLL_LOCK_ERR)
            gui_text_add_line(text, "PLL lock error");
        if (status.errors & SX126X_PA_RAMP_ERR)
            gui_text_add_line(text, "PA ramp error");
        gui_text_set_color(text, 0);
    }

    gui_text_add_blank(text);

    gui_text_set_style(text, TEXT_FONT, TEXT_SIZE / 2, TEXT_SIZE / 2);

    for (size_t i = 0; i < num_packets; i++) {
        lora_protocol_lora_packet_t* packet = &packets[i];
        if (packet->length > 0) {
            memset(text_buffer, '\0', sizeof(text_buffer));
            for (size_t j = 0; j < packet->length && j < sizeof(packet->data); j++) {
                char byte_str[3];
                snprintf(byte_str, sizeof(byte_str), "%02X", packet->data[j]);
                strncat(text_buffer, byte_str, sizeof(text_buffer) - strlen(text_buffer) - 1);
            }
        } else {
            snprintf(text_buffer, sizeof(text_buffer), "(no data)");
        }

        gui_text_add_line(text, "%s", text_buffer);
    }
}

void test_tx(void) {
    lora_protocol_lora_packet_t packet = {
        .length = 16,
        .data   = {0x42, 0x42, 0xDE, 0xAD, 0xBE, 0xEF, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42},
    };
    esp_err_t res = lora_send_packet(lora_get_handle(), &packet);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to send LoRa packet: %s", esp_err_to_name(res));
    } else {
        ESP_LOGI(TAG, "LoRa packet sent");
    }
}

static void store_offset(void) {
    float applied_frequency_offset = 0;
    lora_get_frequency_offset(lora_get_handle(), NULL, NULL, &applied_frequency_offset);
    nvs_settings_set_lora_offset(applied_frequency_offset);
    message_dialog(get_icon(ICON_WORKSPACES), "LoRa information", "Frequency offset stored", "OK");
}

// Takes in the received packets (the old loop polled once per event or timeout, and again right away after a packet),
// then refills the lines; the whole screen is redrawn, as before
static void poll_and_fill(gui_screen_t* screen) {
    lora_screen_state_t* state = screen->user_ctx;
    while (lora_receive_packet(lora_get_handle(), &state->packets[NUM_PACKETS - 1], 0) == ESP_OK) {
        lora_protocol_lora_packet_t* packet = &state->packets[NUM_PACKETS - 1];
        for (size_t i = 1; i < NUM_PACKETS; i++) {
            memcpy(&state->packets[i - 1], &state->packets[i], sizeof(lora_protocol_lora_packet_t));
        }
        lora_get_frequency_offset(lora_get_handle(), &state->frequency_error, &state->frequency_error_avg,
                                  &state->applied_frequency_offset);
        printf("Received LoRa packet: length: %d, frequency error: %0.2f (avg. %0.2f, applied offset: %0.2f), data: ",
               packet->length, state->frequency_error, state->frequency_error_avg, state->applied_frequency_offset);
        for (size_t j = 0; j < packet->length && j < sizeof(packet->data); j++) {
            printf("%02X", packet->data[j]);
        }
        printf("\r\n");
    }
    fill(screen->root, NUM_PACKETS - 1, state->packets, state->frequency_error, state->frequency_error_avg,
         state->applied_frequency_offset);
    gui_screen_request_redraw(screen);
}

static gui_screen_input_t on_input(gui_screen_t* screen, bsp_input_event_t const* event) {
    gui_screen_input_t result = GUI_SCREEN_INPUT_PASS;
    if (event->type == INPUT_EVENT_TYPE_NAVIGATION && event->args_navigation.state) {
        switch (event->args_navigation.key) {
            case BSP_INPUT_NAVIGATION_KEY_F4:
            case BSP_INPUT_NAVIGATION_KEY_SELECT:
                store_offset();
                result = GUI_SCREEN_INPUT_REDRAW;
                break;
            case BSP_INPUT_NAVIGATION_KEY_F6:
            case BSP_INPUT_NAVIGATION_KEY_MENU:
                test_tx();
                result = GUI_SCREEN_INPUT_REDRAW;
                break;
            default:
                break;
        }
    }
    poll_and_fill(screen);  // After every event, as before
    return result;
}

static void on_refresh(gui_screen_t* screen) {
    poll_and_fill(screen);
}

void menu_lora_information(void) {
    lora_screen_state_t state = {0};

    pgui_elem_t* text = gui_text_new(TEXT_FONT, TEXT_SIZE, TEXT_SIZE + 2);
    if (text == NULL) {
        return;
    }
    // The first frame shows the frequency values as unknown, as before
    fill(text, NUM_PACKETS - 1, state.packets, NAN, NAN, NAN);
    lora_get_frequency_offset(lora_get_handle(), &state.frequency_error, &state.frequency_error_avg,
                              &state.applied_frequency_offset);

    gui_screen_t screen = {
        .root               = text,
        .header             = ((gui_element_icontext_t[]){{get_icon(ICON_WORKSPACES), "LoRa information"}}),
        .header_count       = 1,
        .footer_left        = FOOTER_LEFT_ITEMS,
        .footer_left_count  = FOOTER_LEFT_COUNT,
        .footer_right       = NULL,
        .footer_right_count = 0,
        .on_input           = on_input,
        .on_refresh         = on_refresh,
        .user_ctx           = &state,
    };
    gui_screen_run(&screen);
    pgui_delete(text);
}
