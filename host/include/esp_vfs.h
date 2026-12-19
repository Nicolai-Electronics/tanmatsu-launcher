// SPDX-License-Identifier: MIT
// Host shim for ESP-IDF esp_vfs.h. The launcher's absolute paths (/int, /sd) are redirected by compat/host_vfs.c.
#pragma once

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_err.h"
