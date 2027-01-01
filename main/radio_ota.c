#include "radio_ota.h"
#include <stdio.h>
#include <string.h>
#include "appfs.h"
#include "bsp/device.h"
#include "bsp/power.h"
#include "cJSON.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "filesystem_utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_download.h"
#include "icons.h"
#include "menu/message_dialog.h"
#include "wifi_connection.h"

#ifdef CONFIG_BSP_TARGET_TANMATSU

#define BASE_URL "https://ota.tanmatsu.cloud/radio-v3.6.0"

#include <inttypes.h>
#include <stdlib.h>
#include "esp_loader.h"
#include "esp_rom_md5.h"
#include "esp_timer.h"
#include "esptoolsquared.h"
#include "miniz.h"
#include "radio_sdio_port.h"
#include "wifi_remote.h"

static const char* TAG = "Radio OTA";

// The radio is flashed through its ROM bootloader over SDIO (esp-serial-flasher with the esp-flasher-stub).
// 20 MHz is as fast as 40 MHz here: the flasher stub, not the bus clock, limits throughput.
// Keep write blocks at 1 KB: 16 KB blocks never fit in the stub's SDIO receive buffer and the first write hangs.
#define RADIO_OTA_SDIO_FREQ_KHZ SDMMC_FREQ_DEFAULT
#define RADIO_OTA_BLOCK_SIZE    1024  // Compressed bytes per write command
#define RADIO_OTA_ATTEMPTS      3     // The image stays in RAM, so a failed install can simply be retried

// Fallback when SDIO fails RADIO_OTA_ATTEMPTS times: the ROM bootloader over UART (esptoolsquared), as before
#define BSP_UART_TX_C6            53    // UART TX going to ESP32-C6
#define BSP_UART_RX_C6            54    // UART RX coming from ESP32-C6
#define RADIO_OTA_UART_BLOCK_SIZE 4096  // Compressed bytes per write command
#define RADIO_OTA_UART_CMD_TRIES  20    // Tries per command before starting the install over
#define RADIO_OTA_UART_ATTEMPTS   3     // Full UART installs (bootloader, erase, write) before giving up

extern bool wifi_stack_get_initialized(void);

typedef struct {
    uint8_t* compressed_data;
    size_t   compressed_size;
    size_t   uncompressed_size;
    uint32_t offset;
    char     md5[ESP_ROM_MD5_DIGEST_LEN * 2 + 1];  // MD5 of the uncompressed data, as lowercase hex
} ota_step_t;

#define RADIO_OTA_MAX_STEPS 16

static void download_callback(size_t download_position, size_t file_size, const char* status_text) {
    if (file_size == 0) {
        ESP_LOGD(TAG, "Download callback called with file_size == 0");
        return;
    }
    uint8_t        percentage      = 100 * download_position / file_size;
    static uint8_t last_percentage = 0;
    if (percentage == last_percentage) {
        return;  // No change, no need to update
    }
    last_percentage = percentage;
    char text[64];
    snprintf(text, sizeof(text), "%s", status_text ? status_text : "Downloading");
    progress_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", text, percentage, true);
};

// Inflate a downloaded part on the host: checks the zlib stream (including its adler32) and the uncompressed size,
// and computes the MD5 the radio's flash is verified against after writing. Nothing is sent to the radio yet.
static bool radio_ota_inspect_step(ota_step_t* step) {
    tinfl_decompressor* decompressor = malloc(sizeof(tinfl_decompressor));
    uint8_t*            dictionary   = malloc(TINFL_LZ_DICT_SIZE);
    if (decompressor == NULL || dictionary == NULL) {
        ESP_LOGE(TAG, "Failed to allocate memory to inspect firmware part");
        free(decompressor);
        free(dictionary);
        return false;
    }

    tinfl_init(decompressor);
    md5_context_t md5_context;
    esp_rom_md5_init(&md5_context);

    size_t       in_position   = 0;
    size_t       dict_position = 0;
    size_t       total_out     = 0;
    tinfl_status status;
    do {
        size_t in_bytes   = step->compressed_size - in_position;
        size_t out_bytes  = TINFL_LZ_DICT_SIZE - dict_position;
        status            = tinfl_decompress(decompressor, &step->compressed_data[in_position], &in_bytes, dictionary,
                                             &dictionary[dict_position], &out_bytes, TINFL_FLAG_PARSE_ZLIB_HEADER);
        in_position      += in_bytes;
        esp_rom_md5_update(&md5_context, &dictionary[dict_position], out_bytes);
        total_out     += out_bytes;
        dict_position  = (dict_position + out_bytes) & (TINFL_LZ_DICT_SIZE - 1);
    } while (status == TINFL_STATUS_HAS_MORE_OUTPUT);

    uint8_t digest[ESP_ROM_MD5_DIGEST_LEN];
    esp_rom_md5_final(digest, &md5_context);
    for (size_t i = 0; i < sizeof(digest); i++) {
        sprintf(&step->md5[i * 2], "%02x", digest[i]);
    }

    free(decompressor);
    free(dictionary);

    if (status != TINFL_STATUS_DONE) {
        ESP_LOGE(TAG, "Firmware part is not a valid zlib stream (status %d)", (int)status);
        return false;
    }
    if (total_out != step->uncompressed_size) {
        ESP_LOGE(TAG, "Firmware part inflates to %zu bytes, expected %zu", total_out, step->uncompressed_size);
        return false;
    }
    ESP_LOGI(TAG, "Firmware part for 0x%08" PRIx32 ": %zu -> %zu bytes, MD5 %s", step->offset, step->compressed_size,
             total_out, step->md5);
    return true;
}

// Stop ESP-Hosted: the radio's SDIO bus (SDMMC slot 1) is used to talk to its ROM bootloader instead
static void radio_ota_stop_hosted(void) {
    busy_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Stopping WiFi...", false);
    esp_wifi_stop();
    if (wifi_remote_get_initialized()) {
        wifi_remote_deinitialize();  // esp_hosted_deinit()
    }
}

static esp_loader_error_t radio_ota_write_step(esp_loader_t* loader, const ota_step_t* step, int index, int count) {
    esp_loader_flash_deflate_cfg_t cfg = {
        .offset          = step->offset,
        .image_size      = step->uncompressed_size,
        .compressed_size = step->compressed_size,
        .block_size      = RADIO_OTA_BLOCK_SIZE,
    };

    char text[128];
    snprintf(text, sizeof(text), "Part %d of %d:\nPreparing...", index + 1, count);
    progress_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", text, 0, false);

    esp_loader_error_t res = esp_loader_flash_deflate_start(loader, &cfg);
    if (res != ESP_LOADER_SUCCESS) {
        ESP_LOGE(TAG, "Failed to start writing part %d: %d", index + 1, res);
        return res;
    }

    size_t  position        = 0;
    uint8_t last_percentage = 0xFF;
    while (position < step->compressed_size) {
        size_t block_length = step->compressed_size - position;
        if (block_length > RADIO_OTA_BLOCK_SIZE) {
            block_length = RADIO_OTA_BLOCK_SIZE;
        }

        uint8_t percentage = (uint8_t)((position * 100) / step->compressed_size);
        if (percentage != last_percentage) {
            last_percentage = percentage;
            snprintf(text, sizeof(text), "Part %d of %d:\nWriting to radio...", index + 1, count);
            progress_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", text, percentage, false);
        }

        res = esp_loader_flash_deflate_write(loader, &cfg, &step->compressed_data[position], block_length);
        if (res != ESP_LOADER_SUCCESS) {
            ESP_LOGE(TAG, "Failed to write part %d at %zu: %d", index + 1, position, res);
            return res;
        }
        position += block_length;
    }

    res = esp_loader_flash_deflate_finish(loader, &cfg);
    if (res != ESP_LOADER_SUCCESS) {
        ESP_LOGE(TAG, "Failed to finish writing part %d: %d", index + 1, res);
        return res;
    }

    snprintf(text, sizeof(text), "Part %d of %d:\nVerifying...", index + 1, count);
    progress_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", text, 100, false);
    res = esp_loader_flash_verify_known_md5(loader, step->offset, step->uncompressed_size, (const uint8_t*)step->md5);
    if (res != ESP_LOADER_SUCCESS) {
        ESP_LOGE(TAG, "Verification of part %d failed: %d", index + 1, res);
    }
    return res;
}

// Connect to the radio's ROM bootloader over SDIO, erase its flash and write all parts
static bool radio_ota_install(const ota_step_t* steps, int step_count) {
    for (int attempt = 1; attempt <= RADIO_OTA_ATTEMPTS; attempt++) {
        if (attempt > 1) {
            ESP_LOGW(TAG, "Retrying radio installation (attempt %d of %d)", attempt, RADIO_OTA_ATTEMPTS);
        }

        busy_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Connecting to radio...", false);
        radio_sdio_port_t port;
        radio_sdio_port_setup(&port, RADIO_OTA_SDIO_FREQ_KHZ);
        esp_loader_t       loader = {0};
        esp_loader_error_t res    = esp_loader_init_sdio(&loader, &port.port);
        if (res == ESP_LOADER_SUCCESS) {
            esp_loader_connect_args_t connect_args = ESP_LOADER_CONNECT_DEFAULT();
            connect_args.trials                    = 5;
            res                                    = esp_loader_connect(&loader, &connect_args);
        }
        if (res != ESP_LOADER_SUCCESS) {
            ESP_LOGE(TAG, "Failed to connect to the radio bootloader over SDIO: %d", res);
            esp_loader_deinit(&loader);
            continue;
        }

        busy_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Erasing...", false);
        int64_t start = esp_timer_get_time();
        res           = esp_loader_flash_erase(&loader);
        if (res != ESP_LOADER_SUCCESS) {
            ESP_LOGE(TAG, "Failed to erase radio flash: %d", res);
            esp_loader_deinit(&loader);
            continue;
        }
        ESP_LOGI(TAG, "Radio flash erased in %lld ms", (esp_timer_get_time() - start) / 1000);

        for (int i = 0; i < step_count && res == ESP_LOADER_SUCCESS; i++) {
            start = esp_timer_get_time();
            res   = radio_ota_write_step(&loader, &steps[i], i, step_count);
            if (res == ESP_LOADER_SUCCESS) {
                ESP_LOGI(TAG, "Part %d of %d written and verified in %lld ms", i + 1, step_count,
                         (esp_timer_get_time() - start) / 1000);
            }
        }

        esp_loader_deinit(&loader);
        if (res == ESP_LOADER_SUCCESS) {
            ESP_LOGI(TAG, "Radio firmware installed");
            return true;
        }
    }
    return false;
}

// et2 commands fail now and then, and the full-chip erase can outlast its command so the radio may not answer the
// first write commands: retry every command. A failing command can take up to ~2 s (et2's reply timeout), so
// RADIO_OTA_UART_CMD_TRIES tries also cover the erase. If a command keeps failing, the install starts over.
static bool uart_retry(const char*       what, esp_err_t (*attempt)(const ota_step_t*, size_t, uint32_t),
                       const ota_step_t* step, size_t position, uint32_t seq) {
    esp_err_t res = ESP_FAIL;
    for (int try = 1; try <= RADIO_OTA_UART_CMD_TRIES; try++) {
        res = attempt(step, position, seq);
        if (res == ESP_OK) {
            return true;
        }
        ESP_LOGW(TAG, "%s over UART failed (%s), try %d of %d", what, esp_err_to_name(res), try,
                 RADIO_OTA_UART_CMD_TRIES);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    ESP_LOGE(TAG, "%s over UART failed %d times", what, RADIO_OTA_UART_CMD_TRIES);
    return false;
}

static esp_err_t uart_deflate_begin(const ota_step_t* step, size_t position, uint32_t seq) {
    (void)position;
    (void)seq;
    return et2_cmd_deflate_begin(step->uncompressed_size, step->compressed_size, step->offset);
}

static esp_err_t uart_deflate_data(const ota_step_t* step, size_t position, uint32_t seq) {
    size_t block_length = step->compressed_size - position;
    if (block_length > RADIO_OTA_UART_BLOCK_SIZE) {
        block_length = RADIO_OTA_UART_BLOCK_SIZE;
    }
    return et2_cmd_deflate_data(step->compressed_data + position, block_length, seq);
}

static esp_err_t uart_deflate_finish(const ota_step_t* step, size_t position, uint32_t seq) {
    (void)step;
    (void)position;
    (void)seq;
    return et2_cmd_deflate_finish(false);
}

// One UART install: put the radio in bootloader mode, start the flasher stub, erase the flash and write all parts
static bool radio_ota_install_uart_once(const ota_step_t* steps, int step_count) {
    busy_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Connecting to radio over UART...", false);

    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);
    vTaskDelay(pdMS_TO_TICKS(50));
    uart_flush_input(UART_NUM_0);  // Drop anything left over from an earlier attempt
    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_BOOTLOADER);
    vTaskDelay(pdMS_TO_TICKS(1000));

    esp_err_t res = et2_sync();
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to sync with radio over UART: %s", esp_err_to_name(res));
        return false;
    }
    uint32_t chip_id = 0;
    res              = et2_detect(&chip_id);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to detect radio chip over UART: %s", esp_err_to_name(res));
        return false;
    }
    ESP_LOGI(TAG, "Radio chip id over UART: 0x%08" PRIx32, chip_id);
    res = et2_run_stub();
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to run flashing stub over UART: %s", esp_err_to_name(res));
        return false;
    }

    busy_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Erasing...", false);
    res = et2_cmd_erase_flash();
    if (res != ESP_OK) {
        // The erase can outlast the command timeout; the first write command is retried until the radio responds
        ESP_LOGW(TAG, "Erase command over UART returned %s, continuing", esp_err_to_name(res));
    }

    char text[128];
    for (int i = 0; i < step_count; i++) {
        snprintf(text, sizeof(text), "Part %d of %d:\nPreparing...", i + 1, step_count);
        progress_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", text, 0, false);
        if (!uart_retry("Starting to write", uart_deflate_begin, &steps[i], 0, 0)) {
            return false;
        }

        size_t   position     = 0;
        uint32_t seq          = 0;
        uint32_t total_blocks = (steps[i].compressed_size + RADIO_OTA_UART_BLOCK_SIZE - 1) / RADIO_OTA_UART_BLOCK_SIZE;
        while (position < steps[i].compressed_size) {
            snprintf(text, sizeof(text), "Part %d of %d:\nWriting to radio over UART...", i + 1, step_count);
            progress_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", text, (seq * 100) / total_blocks, false);
            if (!uart_retry("Writing", uart_deflate_data, &steps[i], position, seq)) {
                return false;
            }
            seq++;
            position += RADIO_OTA_UART_BLOCK_SIZE;
        }

        if (!uart_retry("Finishing", uart_deflate_finish, &steps[i], 0, 0)) {
            return false;
        }
    }
    return true;
}

// Fallback: install over UART, starting over from the bootloader up to RADIO_OTA_UART_ATTEMPTS times. There is no
// read-back verification here: at 115200 baud reading back the image would take minutes.
static bool radio_ota_install_uart(const ota_step_t* steps, int step_count) {
    if (!uart_is_driver_installed(UART_NUM_0)) {
        esp_err_t res = uart_driver_install(UART_NUM_0, 256, 256, 0, NULL, 0);
        if (res != ESP_OK) {
            ESP_LOGE(TAG, "Failed to install UART driver: %s", esp_err_to_name(res));
            return false;
        }
    }
    if (uart_set_pin(UART_NUM_0, BSP_UART_TX_C6, BSP_UART_RX_C6, -1, -1) != ESP_OK ||
        uart_set_baudrate(UART_NUM_0, 115200) != ESP_OK || et2_setif_uart(UART_NUM_0) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure UART to the radio");
        return false;
    }

    for (int attempt = 1; attempt <= RADIO_OTA_UART_ATTEMPTS; attempt++) {
        if (attempt > 1) {
            ESP_LOGW(TAG, "Retrying radio installation over UART (attempt %d of %d)", attempt, RADIO_OTA_UART_ATTEMPTS);
        }
        if (radio_ota_install_uart_once(steps, step_count)) {
            ESP_LOGI(TAG, "Radio firmware installed over UART");
            return true;
        }
    }
    return false;
}

static void radio_ota_free_steps(ota_step_t* steps, int count) {
    for (int j = 0; j < count; j++) {
        free(steps[j].compressed_data);
        steps[j].compressed_data = NULL;
    }
}

esp_err_t radio_ota_update(void) {
    busy_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Connecting to WiFi...", true);

    if (!wifi_stack_get_initialized()) {
        ESP_LOGE(TAG, "WiFi stack not initialized");
        message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "WiFi stack not initialized", "Quit");
        return ESP_FAIL;
    }

    if (!wifi_connection_is_connected()) {
        if (wifi_connect_try_all() != ESP_OK) {
            ESP_LOGE(TAG, "Not connected to WiFi");
            message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Failed to connect to WiFi network", "Quit");
            return ESP_FAIL;
        }
    }

    busy_dialog(get_icon(ICON_STOREFRONT), "Radio update", "Starting download...", true);

    http_session_t session = http_session_begin(BASE_URL "/");
    if (session == NULL) {
        message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Failed to create HTTP session", "Quit");
        return ESP_FAIL;
    }

    uint8_t* instructions_data = NULL;
    size_t   instructions_size = 0;
    http_session_set_callback(session, download_callback, "Downloading instructions...");
    bool dl_res =
        http_session_download_ram(session, BASE_URL "/instructions.json", &instructions_data, &instructions_size);
    if (!dl_res) {
        http_session_end(session);
        message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Failed to download instructions", "Quit");
        return ESP_FAIL;
    }

    cJSON* instructions_json = cJSON_ParseWithLength((const char*)instructions_data, instructions_size);

    ota_step_t steps[RADIO_OTA_MAX_STEPS] = {0};
    int        step_count                 = cJSON_GetArraySize(instructions_json);

    if (step_count < 1) {
        http_session_end(session);
        cJSON_Delete(instructions_json);
        free(instructions_data);
        message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Downloaded instructions were empty", "Quit");
        return ESP_FAIL;
    }

    if (step_count > RADIO_OTA_MAX_STEPS) {
        ESP_LOGE(TAG, "Instructions contain %d steps, maximum supported is %d", step_count, RADIO_OTA_MAX_STEPS);
        http_session_end(session);
        cJSON_Delete(instructions_json);
        free(instructions_data);
        message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update",
                       "Downloaded instructions were invalid (too many steps)", "Quit");
        return ESP_FAIL;
    }

    for (int i = 0; i < step_count; i++) {
        cJSON* step_json  = cJSON_GetArrayItem(instructions_json, i);
        cJSON* offset_obj = cJSON_GetObjectItem(step_json, "offset");
        cJSON* size_obj   = cJSON_GetObjectItem(step_json, "size");
        cJSON* file_obj   = cJSON_GetObjectItem(step_json, "file");
        if (!cJSON_IsNumber(offset_obj) || !cJSON_IsNumber(size_obj) || !cJSON_IsString(file_obj)) {
            radio_ota_free_steps(steps, i);
            http_session_end(session);
            cJSON_Delete(instructions_json);
            free(instructions_data);
            message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Downloaded instructions were invalid",
                           "Quit");
            return ESP_FAIL;
        }
        steps[i].offset            = (uint32_t)offset_obj->valueint;
        steps[i].uncompressed_size = (size_t)size_obj->valueint;
        const char* filename       = file_obj->valuestring;

        char url[256] = {0};
        snprintf(url, sizeof(url), BASE_URL "/%s", filename);
        char message[256] = {0};
        snprintf(message, sizeof(message), "Downloading firmware part %d of %d...", i + 1, step_count);

        http_session_set_callback(session, download_callback, message);
        dl_res = http_session_download_ram(session, url, &steps[i].compressed_data, &steps[i].compressed_size);
        if (!dl_res) {
            radio_ota_free_steps(steps, i);
            http_session_end(session);
            cJSON_Delete(instructions_json);
            free(instructions_data);
            message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Failed to download radio data", "Quit");
            return ESP_FAIL;
        }
    }

    http_session_end(session);
    cJSON_Delete(instructions_json);
    free(instructions_data);

    // Check every part before touching the radio
    busy_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Checking firmware...", false);
    for (int i = 0; i < step_count; i++) {
        if (!radio_ota_inspect_step(&steps[i])) {
            radio_ota_free_steps(steps, step_count);
            message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Downloaded radio firmware is corrupt",
                           "Quit");
            return ESP_FAIL;
        }
    }

    radio_ota_stop_hosted();

    bool success = radio_ota_install(steps, step_count);
    if (!success) {
        ESP_LOGW(TAG, "Installing over SDIO failed %d times, falling back to UART", RADIO_OTA_ATTEMPTS);
        success = radio_ota_install_uart(steps, step_count);
    }

    radio_ota_free_steps(steps, step_count);
    bsp_power_set_radio_state(BSP_POWER_RADIO_STATE_OFF);

    if (!success) {
        message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Failed to install radio firmware", "Quit");
        esp_restart();
        return ESP_FAIL;
    }

    message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Radio update completed successfully!", "Quit");

    esp_restart();
    return ESP_OK;
}

#else

esp_err_t radio_ota_update(void) {
    message_dialog(get_icon(ICON_SYSTEM_UPDATE), "Radio update", "Radio update not supported on this platform", "Quit");
    return ESP_FAIL;
}

#endif
