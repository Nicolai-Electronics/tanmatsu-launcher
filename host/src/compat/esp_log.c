// SPDX-License-Identifier: MIT
// ESP-IDF logging and error names on the host.

#include "esp_log.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_err.h"
#include "nvs.h"

static esp_log_level_t default_level = ESP_LOG_WARN;

void host_log_set_default_level(esp_log_level_t level) {
    default_level = level;
}

void esp_log_level_set(const char* tag, esp_log_level_t level) {
    // Per-tag levels are not needed on the host; "*" changes the default.
    if (tag != NULL && strcmp(tag, "*") == 0) {
        default_level = level;
    }
}

void host_log_write(esp_log_level_t level, const char* tag, const char* format, ...) {
    if (level > default_level) {
        return;
    }
    static const char letters[] = {'N', 'E', 'W', 'I', 'D', 'V'};
    fprintf(stderr, "%c (%s) ", letters[level], tag);
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
}

const char* esp_err_to_name(esp_err_t code) {
    switch (code) {
        case ESP_OK:
            return "ESP_OK";
        case ESP_FAIL:
            return "ESP_FAIL";
        case ESP_ERR_NO_MEM:
            return "ESP_ERR_NO_MEM";
        case ESP_ERR_INVALID_ARG:
            return "ESP_ERR_INVALID_ARG";
        case ESP_ERR_INVALID_STATE:
            return "ESP_ERR_INVALID_STATE";
        case ESP_ERR_INVALID_SIZE:
            return "ESP_ERR_INVALID_SIZE";
        case ESP_ERR_NOT_FOUND:
            return "ESP_ERR_NOT_FOUND";
        case ESP_ERR_NOT_SUPPORTED:
            return "ESP_ERR_NOT_SUPPORTED";
        case ESP_ERR_TIMEOUT:
            return "ESP_ERR_TIMEOUT";
        case ESP_ERR_INVALID_RESPONSE:
            return "ESP_ERR_INVALID_RESPONSE";
        case ESP_ERR_INVALID_CRC:
            return "ESP_ERR_INVALID_CRC";
        case ESP_ERR_INVALID_VERSION:
            return "ESP_ERR_INVALID_VERSION";
        case ESP_ERR_NOT_FINISHED:
            return "ESP_ERR_NOT_FINISHED";
        case ESP_ERR_NOT_ALLOWED:
            return "ESP_ERR_NOT_ALLOWED";
        case ESP_ERR_NVS_NOT_FOUND:
            return "ESP_ERR_NVS_NOT_FOUND";
        case ESP_ERR_NVS_INVALID_LENGTH:
            return "ESP_ERR_NVS_INVALID_LENGTH";
        default:
            return "UNKNOWN ERROR";
    }
}
