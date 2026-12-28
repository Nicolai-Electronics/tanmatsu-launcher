// SPDX-License-Identifier: MIT
// Virtual clock: esp_timer, FreeRTOS ticks, time(), gettimeofday() and settimeofday() all use it.

#include <errno.h>
#include <stdatomic.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host.h"

static bool             real_time       = false;
static _Atomic uint64_t virtual_us      = 0;
static struct timespec  real_start      = {0};
static _Atomic int64_t  epoch_offset_us = 0;  // Wall clock time at virtual time 0

static uint64_t real_elapsed_us(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)(now.tv_sec - real_start.tv_sec) * 1000000ULL + (now.tv_nsec - real_start.tv_nsec) / 1000;
}

void host_time_init(bool use_real_time, int64_t epoch_seconds) {
    real_time = use_real_time;
    clock_gettime(CLOCK_MONOTONIC, &real_start);
    virtual_us      = 0;
    epoch_offset_us = epoch_seconds * 1000000LL;
}

bool host_time_is_real_time(void) {
    return real_time;
}

uint64_t host_time_us(void) {
    return real_time ? real_elapsed_us() : virtual_us;
}

void host_time_advance_us(uint64_t us) {
    if (real_time) {
        usleep(us);
    } else {
        virtual_us += us;
    }
}

int64_t esp_timer_get_time(void) {
    return (int64_t)host_time_us();
}

TickType_t xTaskGetTickCount(void) {
    return (TickType_t)(host_time_us() / (1000000ULL / configTICK_RATE_HZ));
}

void vTaskDelay(TickType_t ticks) {
    host_time_advance_us((uint64_t)ticks * (1000000ULL / configTICK_RATE_HZ));
}

// Wall clock (linked with --wrap=time, --wrap=gettimeofday and --wrap=settimeofday)

int __wrap_gettimeofday(struct timeval* tv, void* tz) {
    (void)tz;
    if (tv != NULL) {
        int64_t now = epoch_offset_us + (int64_t)host_time_us();
        tv->tv_sec  = now / 1000000LL;
        tv->tv_usec = now % 1000000LL;
    }
    return 0;
}

int __wrap_settimeofday(const struct timeval* tv, const void* tz) {
    (void)tz;
    if (tv == NULL) {
        errno = EINVAL;
        return -1;
    }
    epoch_offset_us = (int64_t)tv->tv_sec * 1000000LL + tv->tv_usec - (int64_t)host_time_us();
    return 0;
}

time_t __wrap_time(time_t* out) {
    time_t now = (time_t)((epoch_offset_us + (int64_t)host_time_us()) / 1000000LL);
    if (out != NULL) {
        *out = now;
    }
    return now;
}
