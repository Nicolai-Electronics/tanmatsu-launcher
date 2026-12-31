#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Cache of the app repository's metadata and icons on the SD card, in /sd/repository. Apps themselves are never cached.
// Without a mounted SD card every lookup misses and every store does nothing, so callers fall back to the server.
//
// - Metadata (JSON responses such as the category and project lists) is stored per request URL and per repository
//   version, the "version" that /information reports: a new version makes every cached response miss.
// - Icons are stored per project slug with a key chosen by the caller (the project's version and icon file name): an
//   icon is only downloaded again when its key changes.

// Opens the cache for the repository at source (server URL followed by the base URI), reading its index from the SD
// card. A cache made for another repository is removed. Returns false if there is no SD card.
bool repository_cache_begin(const char* source);

// A cached response to url at the given repository version. out_data is null terminated; free it.
bool repository_cache_load_json(int64_t version, const char* url, char** out_data, size_t* out_size);
void repository_cache_store_json(int64_t version, const char* url, const char* data, size_t size);

// The cached icon of slug, if it was stored with the same key. Free out_data.
bool repository_cache_load_icon(const char* slug, const char* key, uint8_t** out_data, size_t* out_size);
// Stores an icon; the index is written by repository_cache_commit().
void repository_cache_store_icon(const char* slug, const char* key, const uint8_t* data, size_t size);

// Writes the index to the SD card if it changed.
void repository_cache_commit(void);
