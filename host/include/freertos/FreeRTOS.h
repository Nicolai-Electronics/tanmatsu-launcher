// SPDX-License-Identifier: MIT
// Host shim for FreeRTOS: only what the launcher uses, implemented on the host scheduler (compat/host_sched.c).
#pragma once

#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_attr.h"
#include "esp_system.h"
#include "sdkconfig.h"

typedef int32_t  BaseType_t;
typedef uint32_t UBaseType_t;
typedef uint32_t TickType_t;

#define pdFALSE ((BaseType_t)0)
#define pdTRUE  ((BaseType_t)1)
#define pdFAIL  pdFALSE
#define pdPASS  pdTRUE

#define configTICK_RATE_HZ CONFIG_FREERTOS_HZ
#define portMAX_DELAY      ((TickType_t)0xffffffffUL)
#define portTICK_PERIOD_MS ((TickType_t)1000 / configTICK_RATE_HZ)
#define pdMS_TO_TICKS(ms)  ((TickType_t)(((uint64_t)(ms) * (TickType_t)configTICK_RATE_HZ) / (TickType_t)1000U))
#define pdTICKS_TO_MS(t)   ((TickType_t)(((uint64_t)(t) * (TickType_t)1000U) / (TickType_t)configTICK_RATE_HZ))

// As in ESP-IDF, FreeRTOS.h also provides the task, queue and semaphore API: the BSP and LoRa headers rely on it.
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
