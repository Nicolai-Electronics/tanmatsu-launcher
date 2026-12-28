// SPDX-License-Identifier: MIT
// eFuse fields of a fixed, fake device identity (read by main/device_information.c).

#include <string.h>
#include "esp_efuse.h"
#include "esp_efuse_custom_table.h"
#include "esp_efuse_table.h"
#include "sdkconfig.h"

#define FIELD(field_name)                                                     \
    static const esp_efuse_desc_t field_name##_DESC = {.name = #field_name}; \
    const esp_efuse_desc_t*       field_name[]      = {&field_name##_DESC, NULL};

FIELD(ESP_EFUSE_USER_DATA_HARDWARE_NAME)
FIELD(ESP_EFUSE_USER_DATA_HARDWARE_VENDOR)
FIELD(ESP_EFUSE_USER_DATA_HARDWARE_RESERVED0)
FIELD(ESP_EFUSE_USER_DATA_HARDWARE_REVISION)
FIELD(ESP_EFUSE_USER_DATA_HARDWARE_VARIANT_RADIO)
FIELD(ESP_EFUSE_USER_DATA_HARDWARE_VARIANT_COLOR)
FIELD(ESP_EFUSE_USER_DATA_HARDWARE_REGION)
FIELD(ESP_EFUSE_MAC)
FIELD(ESP_EFUSE_OPTIONAL_UNIQUE_ID)
FIELD(ESP_EFUSE_WAFER_VERSION_MAJOR)
FIELD(ESP_EFUSE_WAFER_VERSION_MAJOR_LO)
FIELD(ESP_EFUSE_WAFER_VERSION_MAJOR_HI)
FIELD(ESP_EFUSE_WAFER_VERSION_MINOR)

static const struct {
    const esp_efuse_desc_t** field;
    const void*              value;
    size_t                   size;
} values[] = {
    {ESP_EFUSE_USER_DATA_HARDWARE_NAME, "Tanmatsu", 8},
    {ESP_EFUSE_USER_DATA_HARDWARE_VENDOR, "Nicolai", 7},
    {ESP_EFUSE_USER_DATA_HARDWARE_REVISION, "\x03", 1},
    {ESP_EFUSE_USER_DATA_HARDWARE_VARIANT_RADIO, "\x04", 1},  // EBYTE E22-900M-22S
    {ESP_EFUSE_USER_DATA_HARDWARE_VARIANT_COLOR, "\x01", 1},  // Black
    {ESP_EFUSE_USER_DATA_HARDWARE_REGION, "EU", 2},
    {ESP_EFUSE_MAC, "\x02\x00\x00\x00\x00\x01", 6},
    {ESP_EFUSE_OPTIONAL_UNIQUE_ID, "\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f", 16},
    {ESP_EFUSE_WAFER_VERSION_MAJOR, "\x01", 1},
    {ESP_EFUSE_WAFER_VERSION_MAJOR_LO, "\x01", 1},
    {ESP_EFUSE_WAFER_VERSION_MAJOR_HI, "\x00", 1},
    {ESP_EFUSE_WAFER_VERSION_MINOR, "\x00", 1},
};

esp_err_t esp_efuse_read_field_blob(const esp_efuse_desc_t* field[], void* dst, size_t dst_size_bits) {
    size_t dst_size = (dst_size_bits + 7) / 8;
    memset(dst, 0, dst_size);
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        if (values[i].field == field) {
            memcpy(dst, values[i].value, values[i].size < dst_size ? values[i].size : dst_size);
            return ESP_OK;
        }
    }
    return ESP_OK;
}
