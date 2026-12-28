// SPDX-License-Identifier: MIT
// Fakes for the radios, the coprocessor and other add-on hardware.

#include <string.h>
#include "addon.h"
#include "coprocessor_management.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lora.h"
#include "lora_settings_handler.h"
#include "icons.h"
#include "menu/menu_radio_apps.h"
#include "menu/message_dialog.h"
#include "radio_ota.h"
#include "radio_system_protocol_client.h"
#include "scd4x.h"
#include "sdkconfig.h"
#if defined(CONFIG_IDF_TARGET_ESP32P4)  // These components are only downloaded for ESP32-P4 devices
#include "bsp/tanmatsu.h"
#include "dsi_panel_nicolaielectronics_st7701.h"
#include "esptoolsquared.h"
#include "tanmatsu_coprocessor.h"
#endif

// ---- LoRa: a radio that answers but never receives anything --------------------------------------------------------

lora_handle_t lora_handle = {0};

static lora_protocol_mode_t          lora_mode   = LORA_PROTOCOL_MODE_STANDBY_RC;
static lora_protocol_config_params_t lora_config = {
    .frequency        = 869525000,
    .spreading_factor = 9,
    .bandwidth        = 125,
    .coding_rate      = 5,
    .sync_word        = 0x12,
    .preamble_length  = 16,
    .power            = 22,
    .crc_enabled      = true,
};

lora_handle_t* lora_get_handle(void) {
    return &lora_handle;
}

esp_err_t lora_apply_settings(void) {
    return ESP_OK;
}

esp_err_t lora_get_mode(lora_handle_t* handle, lora_protocol_mode_t* out_mode) {
    (void)handle;
    *out_mode = lora_mode;
    return ESP_OK;
}

esp_err_t lora_set_mode(lora_handle_t* handle, const lora_protocol_mode_t mode) {
    (void)handle;
    lora_mode = mode;
    return ESP_OK;
}

esp_err_t lora_get_config(lora_handle_t* handle, lora_protocol_config_params_t* out_config) {
    (void)handle;
    *out_config = lora_config;
    return ESP_OK;
}

esp_err_t lora_set_config(lora_handle_t* handle, const lora_protocol_config_params_t* config) {
    (void)handle;
    lora_config = *config;
    return ESP_OK;
}

esp_err_t lora_get_status(lora_handle_t* handle, lora_protocol_status_params_t* out_status) {
    (void)handle;
    memset(out_status, 0, sizeof(*out_status));
    strlcpy(out_status->version_string, "host", sizeof(out_status->version_string));
    return ESP_OK;
}

esp_err_t lora_send_packet(lora_handle_t* handle, const lora_protocol_lora_packet_t* packet) {
    (void)handle;
    (void)packet;
    return ESP_OK;
}

esp_err_t lora_receive_packet(lora_handle_t* handle, lora_protocol_lora_packet_t* out_packet, TickType_t timeout) {
    (void)handle;
    (void)out_packet;
    vTaskDelay(timeout);
    return ESP_ERR_TIMEOUT;
}

esp_err_t lora_get_frequency_offset(lora_handle_t* handle, float* out_frequency_error,
                                    float* out_local_oscillator_offset, float* out_applied_offset) {
    (void)handle;
    if (out_frequency_error) *out_frequency_error = 0;
    if (out_local_oscillator_offset) *out_local_oscillator_offset = 0;
    if (out_applied_offset) *out_applied_offset = 0;
    return ESP_OK;
}

// ---- Radio module (ESP32-C6) ---------------------------------------------------------------------------------------

esp_err_t radio_system_protocol_get_information(radio_system_protocol_information_t* out_information) {
    memset(out_information, 0, sizeof(*out_information));
    strlcpy(out_information->firmware_name, "tanmatsu-radio", sizeof(out_information->firmware_name));
    strlcpy(out_information->firmware_version, "host", sizeof(out_information->firmware_version));
    memcpy(out_information->country_code, "EU", 2);
    return ESP_OK;
}

esp_err_t radio_ota_update(void) {
    return ESP_OK;
}

// The radio apps menu (menu_radio_apps.c talks to the radio over BadgeLink): a radio without apps support
void menu_radio_apps(void) {
    message_dialog(get_icon(ICON_ERROR), "Error", "Failed to connect to radio", "OK");
}

void coprocessor_flash(bool force) {
    (void)force;
}

#if defined(CONFIG_IDF_TARGET_ESP32P4)
// esptool (flashes the radio over UART): no radio to talk to.

esp_err_t et2_setif_uart(uart_port_t uart) {
    (void)uart;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_sync() {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_detect(uint32_t* chip_id) {
    (void)chip_id;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_run_stub() {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_cmd_erase_flash(void) {
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_cmd_flash_begin(uint32_t size, uint32_t offset) {
    (void)size;
    (void)offset;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_cmd_flash_data(const uint8_t* data, uint32_t data_len, uint32_t seq) {
    (void)data;
    (void)data_len;
    (void)seq;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_cmd_flash_finish(bool reboot) {
    (void)reboot;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_cmd_deflate_begin(uint32_t uncompressed_size, uint32_t compressed_size, uint32_t offset) {
    (void)uncompressed_size;
    (void)compressed_size;
    (void)offset;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_cmd_deflate_data(const uint8_t* data, uint32_t data_len, uint32_t seq) {
    (void)data;
    (void)data_len;
    (void)seq;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t et2_cmd_deflate_finish(bool reboot) {
    (void)reboot;
    return ESP_ERR_NOT_SUPPORTED;
}

// ---- Coprocessor ---------------------------------------------------------------------------------------------------

esp_err_t bsp_tanmatsu_coprocessor_get_handle(tanmatsu_coprocessor_handle_t* handle) {
    *handle = NULL;
    return ESP_OK;
}

esp_err_t tanmatsu_coprocessor_get_firmware_version(tanmatsu_coprocessor_handle_t handle,
                                                    uint16_t*                     out_firmware_version) {
    (void)handle;
    *out_firmware_version = 0;
    return ESP_OK;
}

esp_err_t tanmatsu_coprocessor_get_pmic_faults(tanmatsu_coprocessor_handle_t       handle,
                                               tanmatsu_coprocessor_pmic_faults_t* out_faults) {
    (void)handle;
    memset(out_faults, 0, sizeof(*out_faults));
    return ESP_OK;
}

// ---- Display variant, add-on board, sensors ------------------------------------------------------------------------

bool st7701_is_display_variant_2(void) {
    return false;
}
#endif  // CONFIG_IDF_TARGET_ESP32P4

addon_descriptor_t* addon_get_descriptor(addon_location_t location) {
    (void)location;
    return NULL;
}

esp_err_t scd4x_initialize(scd4x_handle_t* handle, i2c_master_bus_handle_t i2c_bus) {
    (void)handle;
    (void)i2c_bus;
    return ESP_ERR_NOT_FOUND;
}

esp_err_t scd4x_start_periodic_measurement(scd4x_handle_t* handle) {
    (void)handle;
    return ESP_ERR_NOT_FOUND;
}

esp_err_t scd4x_stop_periodic_measurement(scd4x_handle_t* handle) {
    (void)handle;
    return ESP_ERR_NOT_FOUND;
}

esp_err_t scd4x_get_data_ready_status(scd4x_handle_t* handle, bool* out_data_ready) {
    (void)handle;
    *out_data_ready = false;
    return ESP_ERR_NOT_FOUND;
}

esp_err_t scd4x_read_measurement(scd4x_handle_t* handle, uint16_t* out_co2, float* out_temperature,
                                 float* out_relative_humidity) {
    (void)handle;
    (void)out_co2;
    (void)out_temperature;
    (void)out_relative_humidity;
    return ESP_ERR_NOT_FOUND;
}
