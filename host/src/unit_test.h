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

void test_repository_cache(void);  // unit_repository_cache.c
