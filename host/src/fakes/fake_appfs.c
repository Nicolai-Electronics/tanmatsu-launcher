// SPDX-License-Identifier: MIT
// AppFS (the app partition) on the host: empty, and nothing can be stored in it.

#include "appfs.h"

#define APPFS_TOTAL_SIZE (8 * 1024 * 1024)

int appfsExists(const char* filename) {
    (void)filename;
    return 0;
}

bool appfsFdValid(int fd) {
    (void)fd;
    return false;
}

appfs_handle_t appfsOpen(const char* filename) {
    (void)filename;
    return APPFS_INVALID_FD;
}

void appfsClose(appfs_handle_t handle) {
    (void)handle;
}

bool appfsBootSelect(appfs_handle_t fd, char const* arg) {
    (void)fd;
    (void)arg;
    return false;
}

esp_err_t appfsDeleteFile(const char* filename) {
    (void)filename;
    return ESP_ERR_NOT_FOUND;
}

esp_err_t appfsCreateFileExt(const char* filename, const char* title, uint16_t version, size_t size,
                             appfs_handle_t* handle) {
    (void)filename;
    (void)title;
    (void)version;
    (void)size;
    (void)handle;
    return ESP_ERR_NO_MEM;
}

esp_err_t appfsErase(appfs_handle_t fd, size_t start, size_t len) {
    (void)fd;
    (void)start;
    (void)len;
    return ESP_ERR_INVALID_ARG;
}

esp_err_t appfsWrite(appfs_handle_t fd, size_t start, uint8_t* buf, size_t len) {
    (void)fd;
    (void)start;
    (void)buf;
    (void)len;
    return ESP_ERR_INVALID_ARG;
}

esp_err_t appfsRead(appfs_handle_t fd, size_t start, void* buf, size_t len) {
    (void)fd;
    (void)start;
    (void)buf;
    (void)len;
    return ESP_ERR_INVALID_ARG;
}

void appfsEntryInfoExt(appfs_handle_t fd, const char** name, const char** title, uint16_t* version, int* size) {
    (void)fd;
    if (name) *name = "";
    if (title) *title = "";
    if (version) *version = 0;
    if (size) *size = 0;
}

appfs_handle_t appfsNextEntry(appfs_handle_t fd) {
    (void)fd;
    return APPFS_INVALID_FD;
}

size_t appfsGetFreeMem() {
    return APPFS_TOTAL_SIZE;
}

size_t appfsGetTotalMem() {
    return APPFS_TOTAL_SIZE;
}
