// SPDX-License-Identifier: MIT
// FreeRTOS queues, semaphores and tasks on the host.
//
// The launcher runs on one thread. A receive from an empty queue cannot be satisfied by another task, so:
//  - on the BSP input queue it hands control to the front end (script or SDL window) until input arrives;
//  - on any other queue it lets the timeout pass on the virtual clock and fails.
// Tasks are real threads, for code that needs them.

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host.h"

struct QueueDefinition {
    pthread_mutex_t mutex;
    pthread_cond_t  cond;
    size_t          length;
    size_t          item_size;
    size_t          head;
    size_t          count;
    uint8_t*        storage;
    bool            is_mutex;
    pthread_t       owner;
};

static QueueHandle_t input_queue = NULL;

void host_sched_set_input_queue(QueueHandle_t queue) {
    input_queue = queue;
}

QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t item_size) {
    QueueHandle_t queue = calloc(1, sizeof(struct QueueDefinition));
    if (queue == NULL) {
        return NULL;
    }
    pthread_mutex_init(&queue->mutex, NULL);
    pthread_cond_init(&queue->cond, NULL);
    queue->length    = length;
    queue->item_size = item_size;
    queue->storage   = calloc(length ? length : 1, item_size ? item_size : 1);
    return queue;
}

void vQueueDelete(QueueHandle_t queue) {
    if (queue == NULL) {
        return;
    }
    pthread_mutex_destroy(&queue->mutex);
    pthread_cond_destroy(&queue->cond);
    free(queue->storage);
    free(queue);
}

BaseType_t xQueueSend(QueueHandle_t queue, const void* item, TickType_t ticks_to_wait) {
    (void)ticks_to_wait;
    pthread_mutex_lock(&queue->mutex);
    if (queue->count >= queue->length) {
        pthread_mutex_unlock(&queue->mutex);
        return pdFALSE;
    }
    size_t tail = (queue->head + queue->count) % queue->length;
    if (queue->item_size > 0) {
        memcpy(queue->storage + tail * queue->item_size, item, queue->item_size);
    }
    queue->count++;
    pthread_cond_broadcast(&queue->cond);
    pthread_mutex_unlock(&queue->mutex);
    return pdTRUE;
}

static bool queue_try_receive(QueueHandle_t queue, void* buffer) {
    pthread_mutex_lock(&queue->mutex);
    bool ok = queue->count > 0;
    if (ok) {
        if (queue->item_size > 0 && buffer != NULL) {
            memcpy(buffer, queue->storage + queue->head * queue->item_size, queue->item_size);
        }
        queue->head = (queue->head + 1) % queue->length;
        queue->count--;
    }
    pthread_mutex_unlock(&queue->mutex);
    return ok;
}

static uint64_t ticks_to_us(TickType_t ticks) {
    return ticks == portMAX_DELAY ? UINT64_MAX : (uint64_t)ticks * (1000000ULL / configTICK_RATE_HZ);
}

BaseType_t xQueueReceive(QueueHandle_t queue, void* buffer, TickType_t ticks_to_wait) {
    if (queue_try_receive(queue, buffer)) {
        return pdTRUE;
    }
    if (ticks_to_wait == 0) {
        return pdFALSE;
    }

    uint64_t timeout_us = ticks_to_us(ticks_to_wait);
    if (queue == input_queue) {
        uint64_t start = host_time_us();
        for (;;) {
            uint64_t elapsed = host_time_us() - start;
            if (timeout_us != UINT64_MAX && elapsed >= timeout_us) {
                return pdFALSE;
            }
            host_frontend_wait_input(timeout_us == UINT64_MAX ? UINT64_MAX : timeout_us - elapsed);
            if (queue_try_receive(queue, buffer)) {
                return pdTRUE;
            }
        }
    }

    if (timeout_us == UINT64_MAX) {
        fprintf(stderr, "host: xQueueReceive would block forever on a queue nothing writes to\n");
        abort();
    }
    host_time_advance_us(timeout_us);
    return queue_try_receive(queue, buffer) ? pdTRUE : pdFALSE;
}

BaseType_t xQueueReset(QueueHandle_t queue) {
    pthread_mutex_lock(&queue->mutex);
    queue->head  = 0;
    queue->count = 0;
    pthread_mutex_unlock(&queue->mutex);
    return pdPASS;
}

UBaseType_t uxQueueMessagesWaiting(QueueHandle_t queue) {
    pthread_mutex_lock(&queue->mutex);
    UBaseType_t count = queue->count;
    pthread_mutex_unlock(&queue->mutex);
    return count;
}

// Semaphores: a queue of zero-sized items, as in FreeRTOS.

SemaphoreHandle_t xSemaphoreCreateBinary(void) {
    return xQueueCreate(1, 0);
}

SemaphoreHandle_t xSemaphoreCreateMutex(void) {
    SemaphoreHandle_t semaphore = xQueueCreate(1, 0);
    if (semaphore != NULL) {
        semaphore->is_mutex = true;
        xQueueSend(semaphore, NULL, 0);
    }
    return semaphore;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks_to_wait) {
    pthread_mutex_lock(&semaphore->mutex);
    while (semaphore->count == 0) {
        if (ticks_to_wait == 0) {
            pthread_mutex_unlock(&semaphore->mutex);
            return pdFALSE;
        }
        if (semaphore->is_mutex && pthread_equal(semaphore->owner, pthread_self())) {
            // A task taking a mutex it already holds would deadlock: report it like a timeout.
            pthread_mutex_unlock(&semaphore->mutex);
            host_time_advance_us(ticks_to_us(ticks_to_wait) == UINT64_MAX ? 0 : ticks_to_us(ticks_to_wait));
            return pdFALSE;
        }
        pthread_cond_wait(&semaphore->cond, &semaphore->mutex);
    }
    semaphore->count--;
    semaphore->owner = pthread_self();
    pthread_mutex_unlock(&semaphore->mutex);
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore) {
    return xQueueSend(semaphore, NULL, 0);
}

void vSemaphoreDelete(SemaphoreHandle_t semaphore) {
    vQueueDelete(semaphore);
}

// Tasks

typedef struct {
    TaskFunction_t fn;
    void*          arg;
} task_start_t;

static void* task_entry(void* arg) {
    task_start_t start = *(task_start_t*)arg;
    free(arg);
    start.fn(start.arg);
    return NULL;
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char* name, uint32_t stack_depth, void* arg, UBaseType_t priority,
                       TaskHandle_t* out_handle) {
    (void)name;
    (void)stack_depth;
    (void)priority;
    task_start_t* start = malloc(sizeof(task_start_t));
    if (start == NULL) {
        return pdFAIL;
    }
    start->fn  = fn;
    start->arg = arg;
    pthread_t thread;
    if (pthread_create(&thread, NULL, task_entry, start) != 0) {
        free(start);
        return pdFAIL;
    }
    pthread_detach(thread);
    if (out_handle != NULL) {
        *out_handle = (TaskHandle_t)(uintptr_t)thread;
    }
    return pdPASS;
}

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char* name, uint32_t stack_depth, void* arg,
                                   UBaseType_t priority, TaskHandle_t* out_handle, BaseType_t core) {
    (void)core;
    return xTaskCreate(fn, name, stack_depth, arg, priority, out_handle);
}

TaskHandle_t xTaskGetCurrentTaskHandle(void) {
    // Same representation as the handles returned by xTaskCreate()
    return (TaskHandle_t)(uintptr_t)pthread_self();
}

void vTaskDelete(TaskHandle_t task) {
    if (task == NULL) {
        pthread_exit(NULL);
    }
}
