#include "radio_sdio_port.h"

#if defined(CONFIG_BSP_TARGET_TANMATSU)

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bsp/power.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char* TAG = "radio_sdio";

#define RADIO_SDIO_SLOT SDMMC_HOST_SLOT_1

static esp_loader_error_t map_err(esp_err_t err) {
    if (err == ESP_OK) {
        return ESP_LOADER_SUCCESS;
    }
    if (err == ESP_ERR_TIMEOUT) {
        return ESP_LOADER_ERROR_TIMEOUT;
    }
    return ESP_LOADER_ERROR_FAIL;
}

static esp_loader_error_t port_init(esp_loader_port_t* port) {
    radio_sdio_port_t* p = container_of(port, radio_sdio_port_t, port);

    p->host              = (sdmmc_host_t)SDMMC_HOST_DEFAULT();
    p->host.flags        = SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_ALLOC_ALIGNED_BUF;
    p->host.max_freq_khz = p->max_freq_khz;
    p->host.slot         = RADIO_SDIO_SLOT;

    esp_err_t res = sdmmc_host_init();  // Returns ESP_OK when the controller already exists (SD card on slot 0)
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize SDMMC host: %s", esp_err_to_name(res));
        return ESP_LOADER_ERROR_FAIL;
    }

    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.flags               = SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    slot_config.width               = 4;
    slot_config.clk                 = CONFIG_ESP_HOSTED_SDIO_PIN_CLK;
    slot_config.cmd                 = CONFIG_ESP_HOSTED_SDIO_PIN_CMD;
    slot_config.d0                  = CONFIG_ESP_HOSTED_SDIO_PIN_D0;
    slot_config.d1                  = CONFIG_ESP_HOSTED_SDIO_PIN_D1;
    slot_config.d2                  = CONFIG_ESP_HOSTED_SDIO_PIN_D2;
    slot_config.d3                  = CONFIG_ESP_HOSTED_SDIO_PIN_D3;

    res = sdmmc_host_init_slot(RADIO_SDIO_SLOT, &slot_config);
    if (res == ESP_ERR_INVALID_STATE) {
        // ESP-Hosted registers slot 1 at startup (esp_hosted_init() runs from a constructor), even when it never
        // connects. Reuse that registration: card init uses our own sdmmc_card_t and clock.
        ESP_LOGI(TAG, "SDMMC slot %d already registered, reusing it", RADIO_SDIO_SLOT);
        p->slot_initialized = false;
        return ESP_LOADER_SUCCESS;
    }
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize SDMMC slot %d: %s", RADIO_SDIO_SLOT, esp_err_to_name(res));
        return ESP_LOADER_ERROR_FAIL;
    }
    p->slot_initialized = true;
    return ESP_LOADER_SUCCESS;
}

static void port_deinit(esp_loader_port_t* port) {
    radio_sdio_port_t* p = container_of(port, radio_sdio_port_t, port);
    free(p->card.host.dma_aligned_buffer);
    p->card.host.dma_aligned_buffer = NULL;
    if (p->slot_initialized) {
        sdmmc_host_deinit_slot(RADIO_SDIO_SLOT);  // Leave the controller (and the SD card on slot 0) alone
        p->slot_initialized = false;
    }
}

static void port_enter_bootloader(esp_loader_port_t* port) {
    (void)port;
    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
    vTaskDelay(pdMS_TO_TICKS(50));
    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_BOOTLOADER);
    vTaskDelay(pdMS_TO_TICKS(100));  // Give the ROM time to set up the SDIO slave
}

static void port_reset_target(esp_loader_port_t* port) {
    (void)port;
    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
    vTaskDelay(pdMS_TO_TICKS(50));
    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_APPLICATION);
}

static void port_start_timer(esp_loader_port_t* port, uint32_t ms) {
    radio_sdio_port_t* p = container_of(port, radio_sdio_port_t, port);
    p->time_end          = esp_timer_get_time() + (int64_t)ms * 1000;
}

static uint32_t port_remaining_time(esp_loader_port_t* port) {
    radio_sdio_port_t* p         = container_of(port, radio_sdio_port_t, port);
    int64_t            remaining = (p->time_end - esp_timer_get_time()) / 1000;
    return (remaining > 0) ? (uint32_t)remaining : 0;
}

static void port_delay_ms(esp_loader_port_t* port, uint32_t ms) {
    (void)port;
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

static void port_log(esp_loader_port_t* port, esp_loader_log_level_t level, const char* fmt, va_list args) {
    (void)port;
    char message[160];
    vsnprintf(message, sizeof(message), fmt, args);
    switch (level) {
        case ESP_LOADER_LOG_LEVEL_ERROR:
            ESP_LOGE(TAG, "%s", message);
            break;
        case ESP_LOADER_LOG_LEVEL_WARN:
            ESP_LOGW(TAG, "%s", message);
            break;
        case ESP_LOADER_LOG_LEVEL_INFO:
            ESP_LOGI(TAG, "%s", message);
            break;
        default:
            ESP_LOGD(TAG, "%s", message);
            break;
    }
}

static esp_loader_error_t port_sdio_write(esp_loader_port_t* port, uint32_t function, uint32_t addr,
                                          const uint8_t* data, uint16_t size, uint32_t timeout) {
    radio_sdio_port_t* p = container_of(port, radio_sdio_port_t, port);
    (void)timeout;  // The SDMMC driver has its own command timeout
    if (data == NULL) {
        return ESP_LOADER_ERROR_INVALID_PARAM;
    }
    return map_err(sdmmc_io_write_bytes(&p->card, function, addr, data, size));
}

static esp_loader_error_t port_sdio_read(esp_loader_port_t* port, uint32_t function, uint32_t addr, uint8_t* data,
                                         uint16_t size, uint32_t timeout) {
    radio_sdio_port_t* p = container_of(port, radio_sdio_port_t, port);
    (void)timeout;
    if (data == NULL) {
        return ESP_LOADER_ERROR_INVALID_PARAM;
    }
    return map_err(sdmmc_io_read_bytes(&p->card, function, addr, data, size));
}

static esp_loader_error_t port_sdio_card_init(esp_loader_port_t* port) {
    radio_sdio_port_t* p = container_of(port, radio_sdio_port_t, port);
    free(p->card.host.dma_aligned_buffer);  // sdmmc_card_init() allocates a new one on every call
    memset(&p->card, 0, sizeof(p->card));
    return map_err(sdmmc_card_init(&p->host, &p->card));
}

static const esp_loader_port_ops_t radio_sdio_port_ops = {
    .init             = port_init,
    .deinit           = port_deinit,
    .enter_bootloader = port_enter_bootloader,
    .reset_target     = port_reset_target,
    .start_timer      = port_start_timer,
    .remaining_time   = port_remaining_time,
    .delay_ms         = port_delay_ms,
    .log              = port_log,
    .sdio_write       = port_sdio_write,
    .sdio_read        = port_sdio_read,
    .sdio_card_init   = port_sdio_card_init,
};

void radio_sdio_port_setup(radio_sdio_port_t* port, uint32_t max_freq_khz) {
    memset(port, 0, sizeof(*port));
    port->port.ops     = &radio_sdio_port_ops;
    port->max_freq_khz = max_freq_khz;
}

#endif
