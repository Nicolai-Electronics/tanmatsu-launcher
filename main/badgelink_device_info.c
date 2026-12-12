#include "badgelink_device_info.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "bsp/device.h"
#include "device_information.h"
#include "esp_app_desc.h"
#include "esp_err.h"
#include "lora.h"
#include "radio_system_protocol_client.h"

extern bool           wifi_stack_get_initialized(void);
extern lora_handle_t* lora_get_handle(void);

#if defined(CONFIG_BSP_TARGET_TANMATSU)
#include "bsp/tanmatsu.h"
#include "dsi_panel_nicolaielectronics_st7701.h"
#include "tanmatsu_coprocessor.h"
#endif

// Mirrors menu/menu_device_information.c's render() field-by-field, but
// gathering values into badgelink_device_info_t instead of drawing them.
bool badgelink_gather_device_info(badgelink_device_info_t* out) {
    memset(out, 0, sizeof(*out));

    const esp_app_desc_t* app_description = esp_app_get_description();
    strlcpy(out->launcher_version, app_description->version, sizeof(out->launcher_version));

    if (bsp_device_get_name(out->board_name, sizeof(out->board_name)) != ESP_OK) {
        strlcpy(out->board_name, "Unknown", sizeof(out->board_name));
    }

    radio_system_protocol_information_t radio_information = {0};
    if (radio_system_protocol_get_information(&radio_information) == ESP_OK) {
        strlcpy(out->radio_firmware_version, radio_information.firmware_version,
                sizeof(out->radio_firmware_version));
    } else {
        strlcpy(out->radio_firmware_version, "Unknown", sizeof(out->radio_firmware_version));
    }

    strlcpy(out->coprocessor_firmware_version, "Unknown", sizeof(out->coprocessor_firmware_version));
#if defined(CONFIG_BSP_TARGET_TANMATSU)
    tanmatsu_coprocessor_handle_t coprocessor_handle = NULL;
    if (bsp_tanmatsu_coprocessor_get_handle(&coprocessor_handle) == ESP_OK) {
        uint16_t coprocessor_firmware_version;
        if (tanmatsu_coprocessor_get_firmware_version(coprocessor_handle, &coprocessor_firmware_version) == ESP_OK) {
            snprintf(out->coprocessor_firmware_version, sizeof(out->coprocessor_firmware_version), "r%" PRIu16,
                     coprocessor_firmware_version);
        }
    }
#endif

#ifdef CONFIG_IDF_TARGET_ESP32P4
    device_identity_t identity = {0};
    if (read_device_identity(&identity) == ESP_OK) {
        out->has_identity = true;

        strlcpy(out->name, identity.name[0] ? identity.name : "Unknown", sizeof(out->name));
        char const* vendor = identity.vendor[0] ? identity.vendor : "Unknown";
        strlcpy(out->vendor, strcmp(vendor, "Nicolai") == 0 ? "Nicolai Electronics" : vendor, sizeof(out->vendor));
        out->revision = identity.revision;
        strlcpy(out->color, get_color_name(identity.color), sizeof(out->color));
        strlcpy(out->region, identity.region[0] ? identity.region : "Unknown", sizeof(out->region));

        if (!wifi_stack_get_initialized()) {
            strlcpy(out->lora_module, "Unavailable", sizeof(out->lora_module));
        } else {
            lora_protocol_status_params_t lora_status = {0};
            if (lora_get_status(lora_get_handle(), &lora_status) == ESP_OK) {
                strlcpy(out->lora_module,
                        lora_status.chip_type == LORA_PROTOCOL_CHIP_SX1268 ? "E22-400M22S (SX1268)"
                                                                            : "E22-900M22S (SX1262)",
                        sizeof(out->lora_module));
            } else {
                strlcpy(out->lora_module, "Unavailable", sizeof(out->lora_module));
            }
        }

#if defined(CONFIG_BSP_TARGET_TANMATSU)
        strlcpy(out->lcd_type, st7701_is_display_variant_2() ? "SW39480800PN03-01-1" : "LH397K-IC01",
                sizeof(out->lcd_type));
#endif

        memcpy(out->uid, identity.uid, sizeof(out->uid));
        memcpy(out->mac, identity.mac, sizeof(out->mac));
        out->waver_rev_major = identity.waver_rev_major;
        out->waver_rev_minor = identity.waver_rev_minor;
    }
#endif

    return true;
}
