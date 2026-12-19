// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF spi_flash_mmap.h (types only, used by appfs.h).
#pragma once

#include <stdint.h>
#include "sdkconfig.h"

#define SPI_FLASH_MMU_PAGE_SIZE CONFIG_MMU_PAGE_SIZE

typedef uint32_t spi_flash_mmap_handle_t;

typedef enum {
    SPI_FLASH_MMAP_DATA,
    SPI_FLASH_MMAP_INST,
} spi_flash_mmap_memory_t;
