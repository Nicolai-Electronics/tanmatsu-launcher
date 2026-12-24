#pragma once
// Shared helpers for the host unit tests (unit_test.c and unit_*.c).
#include <stdio.h>
#include "pax_gfx.h"

extern int unit_failures;

#define CHECK(condition, ...)                                    \
    do {                                                         \
        if (!(condition)) {                                      \
            printf("%s:%d: check failed: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                                 \
            printf("\n");                                        \
            unit_failures++;                                     \
        }                                                        \
    } while (0)

// The UI resolution of the device this build is for
int unit_display_width(void);
int unit_display_height(void);

// Save a buffer as <build dir>/unit-test/<test>-<what>.png, for looking at a failure
void unit_save_png(pax_buf_t* buffer, char const* test, char const* what);

// Tests in other files
void test_gui_elements(void);
