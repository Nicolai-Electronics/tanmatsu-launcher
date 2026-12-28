// SPDX-License-Identifier: MIT
// File system on the host. The launcher uses absolute paths on its mount points (/int: internal FAT partition,
// /sd: SD card). The file functions it calls are linked with --wrap=<function> and land here, where those paths are
// redirected to folders on the host. Other paths are passed through unchanged.

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_vfs_fat.h"
#include "host.h"

static char int_dir[PATH_MAX] = "";
static char sd_dir[PATH_MAX]  = "";

FILE* __real_fopen(const char* path, const char* mode);
DIR*  __real_opendir(const char* path);
int   __real_stat(const char* path, struct stat* st);
int   __real_access(const char* path, int mode);
int   __real_mkdir(const char* path, mode_t mode);
int   __real_rmdir(const char* path);
int   __real_unlink(const char* path);
int   __real_remove(const char* path);
int   __real_rename(const char* from, const char* to);

static int run(const char* command) {
    int res = system(command);
    if (res != 0) {
        fprintf(stderr, "host: command failed (%d): %s\n", res, command);
    }
    return res;
}

void host_vfs_init(const char* root_dir, bool fresh) {
    snprintf(int_dir, sizeof(int_dir), "%s/int", root_dir);
    snprintf(sd_dir, sizeof(sd_dir), "%s/sd", root_dir);
    char command[3 * PATH_MAX + 64];
    if (fresh) {
        snprintf(command, sizeof(command), "rm -rf '%s' '%s'", int_dir, sd_dir);
        run(command);
    }
    struct stat st;
    if (__real_stat(int_dir, &st) != 0) {
        // The internal partition starts with the same files the firmware's FAT image has.
        snprintf(command, sizeof(command), "mkdir -p '%s' && cp -r '%s'/. '%s'/", int_dir, HOST_FAT_DIR, int_dir);
        run(command);
    }
    snprintf(command, sizeof(command), "mkdir -p '%s'", sd_dir);
    run(command);
}

void host_vfs_set_test_apps(bool installed) {
    char command[3 * PATH_MAX + 128];
    if (installed) {
        snprintf(command, sizeof(command),
                 "mkdir -p '%s/apps' && find '%s' -mindepth 1 -maxdepth 1 -type d -exec cp -r {} '%s/apps/' ';'",
                 int_dir, HOST_APPS_DIR, int_dir);
    } else {
        snprintf(command, sizeof(command), "rm -rf '%s/apps'", int_dir);
    }
    run(command);
}

// Returns the host path for a launcher path, using buffer when it has to be rewritten.
static const char* map(const char* path, char* buffer, size_t size) {
    if (path == NULL || int_dir[0] == '\0') {
        return path;
    }
    static const struct {
        const char* prefix;
        const char* dir;
    } mounts[] = {{"/int", int_dir}, {"/sd", sd_dir}};
    for (size_t i = 0; i < sizeof(mounts) / sizeof(mounts[0]); i++) {
        size_t len = strlen(mounts[i].prefix);
        if (strncmp(path, mounts[i].prefix, len) == 0 && (path[len] == '\0' || path[len] == '/')) {
            snprintf(buffer, size, "%s%s", mounts[i].dir, path + len);
            return buffer;
        }
    }
    return path;
}

#define MAPPED(path) map(path, mapped_##path, sizeof(mapped_##path))

FILE* __wrap_fopen(const char* path, const char* mode) {
    char mapped_path[PATH_MAX];
    return __real_fopen(MAPPED(path), mode);
}

DIR* __wrap_opendir(const char* path) {
    char mapped_path[PATH_MAX];
    return __real_opendir(MAPPED(path));
}

int __wrap_stat(const char* path, struct stat* st) {
    char mapped_path[PATH_MAX];
    return __real_stat(MAPPED(path), st);
}

int __wrap_access(const char* path, int mode) {
    char mapped_path[PATH_MAX];
    return __real_access(MAPPED(path), mode);
}

int __wrap_mkdir(const char* path, mode_t mode) {
    char mapped_path[PATH_MAX];
    return __real_mkdir(MAPPED(path), mode);
}

int __wrap_rmdir(const char* path) {
    char mapped_path[PATH_MAX];
    return __real_rmdir(MAPPED(path));
}

int __wrap_unlink(const char* path) {
    char mapped_path[PATH_MAX];
    return __real_unlink(MAPPED(path));
}

int __wrap_remove(const char* path) {
    char mapped_path[PATH_MAX];
    return __real_remove(MAPPED(path));
}

int __wrap_rename(const char* from, const char* to) {
    char mapped_from[PATH_MAX];
    char mapped_to[PATH_MAX];
    return __real_rename(MAPPED(from), MAPPED(to));
}

// Fixed sizes, so screens that show them render the same on every machine.
esp_err_t esp_vfs_fat_info(const char* base_path, uint64_t* out_total_bytes, uint64_t* out_free_bytes) {
    if (base_path != NULL && strcmp(base_path, "/sd") == 0) {
        *out_total_bytes = 32ULL * 1024 * 1024 * 1024;
        *out_free_bytes  = 30ULL * 1024 * 1024 * 1024;
    } else {
        *out_total_bytes = 16ULL * 1024 * 1024;
        *out_free_bytes  = 12ULL * 1024 * 1024;
    }
    return ESP_OK;
}
