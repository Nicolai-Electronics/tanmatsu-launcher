// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_heap_caps.h
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "esp_attr.h"

#define MALLOC_CAP_EXEC     (1 << 0)
#define MALLOC_CAP_32BIT    (1 << 1)
#define MALLOC_CAP_8BIT     (1 << 2)
#define MALLOC_CAP_DMA      (1 << 3)
#define MALLOC_CAP_SPIRAM   (1 << 10)
#define MALLOC_CAP_INTERNAL (1 << 11)
#define MALLOC_CAP_DEFAULT  (1 << 12)

#define heap_caps_malloc(size, caps)       malloc(size)
#define heap_caps_calloc(n, size, caps)    calloc(n, size)
#define heap_caps_realloc(ptr, size, caps) realloc(ptr, size)
#define heap_caps_free(ptr)                free(ptr)
#define heap_caps_aligned_alloc(alignment, size, caps) aligned_alloc(alignment, size)

size_t heap_caps_get_free_size(uint32_t caps);
size_t heap_caps_get_total_size(uint32_t caps);
