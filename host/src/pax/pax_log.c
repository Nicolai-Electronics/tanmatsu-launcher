// SPDX-License-Identifier: MIT
// pax-codecs built standalone logs through pax_internal.h, which expects these two (pax-gfx's host build does not
// define them).

#include <pthread.h>
#include <stdbool.h>

pthread_mutex_t pax_log_mutex     = PTHREAD_MUTEX_INITIALIZER;
bool            pax_log_use_mutex = true;
