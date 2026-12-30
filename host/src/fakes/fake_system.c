// SPDX-License-Identifier: MIT
// Fakes for ESP-IDF system functions and peripheral drivers the host does not have.

#include <stdlib.h>
#include <string.h>
#include "driver/temperature_sensor.h"
#include "driver/uart.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"

void esp_restart(void) {
    // The simulated device "restarts" by quitting.
    exit(0);
}

uint32_t esp_get_free_heap_size(void) {
    return 4 * 1024 * 1024;
}

uint32_t esp_get_minimum_free_heap_size(void) {
    return 4 * 1024 * 1024;
}

uint32_t esp_random(void) {
    static uint32_t state  = 0x12345678u;
    state                 ^= state << 13;
    state                 ^= state >> 17;
    state                 ^= state << 5;
    return state;
}

size_t heap_caps_get_free_size(uint32_t caps) {
    (void)caps;
    return 4 * 1024 * 1024;
}

size_t heap_caps_get_total_size(uint32_t caps) {
    (void)caps;
    return 8 * 1024 * 1024;
}

// A fixed description: reference images must not change with every commit.
static const esp_app_desc_t app_description = {
    .version      = "host",
    .project_name = "tanmatsu-launcher",
    .time         = "00:00:00",
    .date         = "Jan  1 2026",
    .idf_ver      = "v6.0.2",
};

const esp_app_desc_t* esp_app_get_description(void) {
    return &app_description;
}

esp_err_t esp_read_mac(uint8_t* mac, esp_mac_type_t type) {
    static const uint8_t fake_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};  // Locally administered
    memcpy(mac, fake_mac, sizeof(fake_mac));
    mac[5] += (uint8_t)type;
    return ESP_OK;
}

esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id, esp_event_handler_t handler, void* arg) {
    (void)base;
    (void)id;
    (void)handler;
    (void)arg;
    return ESP_OK;
}

esp_err_t esp_event_handler_unregister(esp_event_base_t base, int32_t id, esp_event_handler_t handler) {
    (void)base;
    (void)id;
    (void)handler;
    return ESP_OK;
}

esp_err_t esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int lcd_cmd, const void* param, size_t param_size) {
    (void)io;
    (void)lcd_cmd;
    (void)param;
    (void)param_size;
    return ESP_ERR_NOT_SUPPORTED;
}

// Temperature sensor: a constant reading.

esp_err_t temperature_sensor_install(const temperature_sensor_config_t* config, temperature_sensor_handle_t* out) {
    (void)config;
    *out = (temperature_sensor_handle_t)1;
    return ESP_OK;
}

esp_err_t temperature_sensor_uninstall(temperature_sensor_handle_t handle) {
    (void)handle;
    return ESP_OK;
}

esp_err_t temperature_sensor_enable(temperature_sensor_handle_t handle) {
    (void)handle;
    return ESP_OK;
}

esp_err_t temperature_sensor_disable(temperature_sensor_handle_t handle) {
    (void)handle;
    return ESP_OK;
}

esp_err_t temperature_sensor_get_celsius(temperature_sensor_handle_t handle, float* out_celsius) {
    (void)handle;
    *out_celsius = 40.0f;
    return ESP_OK;
}

// UART: not available.

esp_err_t uart_driver_install(uart_port_t uart_num, int rx_buffer_size, int tx_buffer_size, int queue_size,
                              void* uart_queue, int intr_alloc_flags) {
    (void)uart_num;
    (void)rx_buffer_size;
    (void)tx_buffer_size;
    (void)queue_size;
    (void)uart_queue;
    (void)intr_alloc_flags;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t uart_driver_delete(uart_port_t uart_num) {
    (void)uart_num;
    return ESP_OK;
}

esp_err_t uart_set_pin(uart_port_t uart_num, int tx_io_num, int rx_io_num, int rts_io_num, int cts_io_num) {
    (void)uart_num;
    (void)tx_io_num;
    (void)rx_io_num;
    (void)rts_io_num;
    (void)cts_io_num;
    return ESP_OK;
}

esp_err_t uart_set_baudrate(uart_port_t uart_num, uint32_t baudrate) {
    (void)uart_num;
    (void)baudrate;
    return ESP_OK;
}
