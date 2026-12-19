// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF driver/uart.h: there is no UART on the host, every call fails (fakes/fake_drivers.c).
#pragma once

#include "esp_err.h"
#include "esp_heap_caps.h"

typedef int uart_port_t;

#define UART_NUM_0          0
#define UART_NUM_1          1
#define UART_PIN_NO_CHANGE  (-1)

esp_err_t uart_driver_install(uart_port_t uart_num, int rx_buffer_size, int tx_buffer_size, int queue_size,
                              void* uart_queue, int intr_alloc_flags);
esp_err_t uart_driver_delete(uart_port_t uart_num);
esp_err_t uart_set_pin(uart_port_t uart_num, int tx_io_num, int rx_io_num, int rts_io_num, int cts_io_num);
esp_err_t uart_set_baudrate(uart_port_t uart_num, uint32_t baudrate);
