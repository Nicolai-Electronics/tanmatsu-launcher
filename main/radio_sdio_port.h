#pragma once

// esp-serial-flasher port for the Tanmatsu radio (ESP32-C6) over SDIO.
//
// The C6 ROM bootloader accepts SDIO in its download mode; esp-serial-flasher loads its flasher stub
// over that link. The radio's reset and boot strapping are controlled through the coprocessor.
// The SDIO bus is SDMMC slot 1, the same slot ESP-Hosted uses: stop ESP-Hosted before use.

#include "sdkconfig.h"

#if defined(CONFIG_BSP_TARGET_TANMATSU)

#include <stdbool.h>
#include <stdint.h>
#include "driver/sdmmc_host.h"
#include "esp_loader_io.h"
#include "sdmmc_cmd.h"

typedef struct {
    esp_loader_port_t port;
    uint32_t          max_freq_khz;

    // Private
    sdmmc_card_t card;
    sdmmc_host_t host;
    int64_t      time_end;
    bool         slot_initialized;
} radio_sdio_port_t;

// Prepare a port; pass &port->port to esp_loader_init_sdio()
void radio_sdio_port_setup(radio_sdio_port_t* port, uint32_t max_freq_khz);

#endif
