// Unit tests of the repository's SD card cache (main/repository_cache.c), on the host's /sd folder.
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "bsp/storage.h"
#include "host.h"
#include "repository_cache.h"
#include "unit_test.h"

#define SOURCE "https://repository.example/v1"
#define URL    "https://repository.example/v1/projects?device=host"

static bool exists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static long file_size(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

static bool json_is(int64_t version, const char* url, const char* expected) {
    char*  data = NULL;
    size_t size = 0;
    if (!repository_cache_load_json(version, url, &data, &size)) return false;
    bool equal = size == strlen(expected) && strcmp(data, expected) == 0;
    free(data);
    return equal;
}

static bool icon_is(const char* slug, const char* key, const uint8_t* expected, size_t expected_size) {
    uint8_t* data = NULL;
    size_t   size = 0;
    if (!repository_cache_load_icon(slug, key, &data, &size)) return false;
    bool equal = size == expected_size && memcmp(data, expected, size) == 0;
    free(data);
    return equal;
}

void test_repository_cache(void) {
    host_vfs_init("unit-fs", true);

    host_bsp_set_sd_card_present(false);
    CHECK(!repository_cache_begin(SOURCE), "no cache without an SD card");
    repository_cache_store_json(1, URL, "[]", 2);
    repository_cache_store_icon("app", "1.0/icon32.png", (const uint8_t*)"png", 3);
    repository_cache_commit();
    CHECK(!json_is(1, URL, "[]") && !exists("/sd/repository"), "nothing is stored without an SD card");

    if (!bsp_storage_get_supported(BSP_STORAGE_TYPE_SDCARD)) return;
    host_bsp_set_sd_card_present(true);

    // Metadata: per URL and per repository version
    CHECK(repository_cache_begin(SOURCE), "cache with an SD card");
    CHECK(!json_is(1, URL, "[1]"), "empty cache misses");
    repository_cache_store_json(1, URL, "[1]", 3);
    CHECK(json_is(1, URL, "[1]"), "stored response is loaded");
    CHECK(!json_is(2, URL, "[1]"), "response of another version misses");
    CHECK(!json_is(1, URL "&category=games", "[1]"), "response of another URL misses");
    repository_cache_store_json(2, URL, "[2]", 3);
    CHECK(json_is(2, URL, "[2]") && !json_is(1, URL, "[1]"), "a new version replaces the old responses");

    // Icons: per slug and key, kept in the index across sessions
    uint8_t icon_a[300], icon_b[200];
    for (size_t i = 0; i < sizeof(icon_a); i++) icon_a[i] = (uint8_t)i;
    for (size_t i = 0; i < sizeof(icon_b); i++) icon_b[i] = (uint8_t)(255 - i);
    repository_cache_store_icon("app.a", "1.0/icon32.png", icon_a, sizeof(icon_a));
    repository_cache_store_icon("app.b", "2.0/icon32.png", icon_b, sizeof(icon_b));
    repository_cache_commit();
    CHECK(repository_cache_begin(SOURCE), "cache opens again");
    CHECK(icon_is("app.a", "1.0/icon32.png", icon_a, sizeof(icon_a)), "icon a is loaded");
    CHECK(icon_is("app.b", "2.0/icon32.png", icon_b, sizeof(icon_b)), "icon b is loaded");
    CHECK(!icon_is("app.a", "1.1/icon32.png", icon_a, sizeof(icon_a)), "icon with another key misses");
    CHECK(!icon_is("App.a", "1.0/icon32.png", icon_a, sizeof(icon_a)), "slugs are case sensitive");
    CHECK(json_is(2, URL, "[2]"), "responses are kept across sessions");
    repository_cache_store_icon("app.a", "1.1/icon32.png", icon_b, sizeof(icon_b));
    CHECK(icon_is("app.a", "1.1/icon32.png", icon_b, sizeof(icon_b)) &&
              !icon_is("app.a", "1.0/icon32.png", icon_a, sizeof(icon_a)),
          "a stored icon replaces the one with the old key");
    repository_cache_commit();

    // A damaged icon misses instead of returning other data (icon b is stored after the first icon a)
    FILE* fd = fopen("/sd/repository/icons.bin", "r+b");
    CHECK(fd != NULL, "icons.bin exists");
    if (fd != NULL) {
        fseek(fd, sizeof(icon_a) + 10, SEEK_SET);
        fputc(icon_b[10] ^ 0xFF, fd);
        fclose(fd);
    }
    uint8_t* damaged      = NULL;
    size_t   damaged_size = 0;
    CHECK(repository_cache_begin(SOURCE) &&
              !repository_cache_load_icon("app.b", "2.0/icon32.png", &damaged, &damaged_size),
          "damaged icon misses");
    free(damaged);

    // Replaced icons are removed from icons.bin once they take up more than half of it
    static uint8_t large[8192];
    for (size_t i = 0; i < sizeof(large); i++) large[i] = (uint8_t)(i * 7);
    char key[32];
    for (int i = 0; i < 20; i++) {
        snprintf(key, sizeof(key), "%d/icon32.png", i);
        large[0] = (uint8_t)i;
        repository_cache_store_icon("app.c", key, large, sizeof(large));
    }
    repository_cache_commit();
    CHECK(repository_cache_begin(SOURCE), "cache opens after compaction");
    CHECK(icon_is("app.c", "19/icon32.png", large, sizeof(large)), "last icon is loaded after compaction");
    CHECK(icon_is("app.a", "1.1/icon32.png", icon_b, sizeof(icon_b)), "other icons are kept by compaction");
    long size = file_size("/sd/repository/icons.bin");
    CHECK(size >= 0 && size < 3 * (long)sizeof(large), "icons.bin was compacted (%ld bytes)", size);

    // The cache of another repository is removed
    CHECK(repository_cache_begin("https://other.example/v1"), "cache of another repository opens");
    CHECK(!icon_is("app.a", "1.1/icon32.png", icon_b, sizeof(icon_b)) && !json_is(2, URL, "[2]") &&
              !exists("/sd/repository/icons.bin"),
          "cache of another repository is cleared");
    repository_cache_commit();

    host_bsp_set_sd_card_present(false);
}
