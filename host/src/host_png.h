// SPDX-License-Identifier: MIT
// Read and write 24-bit RGB PNG files (libspng from pax-codecs).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool host_png_write(const char* path, const uint8_t* rgb, size_t width, size_t height);

// Returns a malloc'ed RGB buffer, or NULL if the file cannot be read.
uint8_t* host_png_read(const char* path, size_t* out_width, size_t* out_height);
