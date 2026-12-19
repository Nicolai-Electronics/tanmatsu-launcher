// SPDX-License-Identifier: MIT
// Host shim for FreeRTOS queues (compat/host_sched.c).
#pragma once

#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

struct QueueDefinition;
typedef struct QueueDefinition* QueueHandle_t;

QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t item_size);
void          vQueueDelete(QueueHandle_t queue);
BaseType_t    xQueueSend(QueueHandle_t queue, const void* item, TickType_t ticks_to_wait);
BaseType_t    xQueueReceive(QueueHandle_t queue, void* buffer, TickType_t ticks_to_wait);
BaseType_t    xQueueReset(QueueHandle_t queue);
UBaseType_t   uxQueueMessagesWaiting(QueueHandle_t queue);

#define xQueueSendToBack(q, i, t) xQueueSend(q, i, t)

#ifdef __cplusplus
}
#endif
