#include <stdbool.h>
#include <sys/stat.h>
#include <sys/unistd.h>
#include "esp_err.h"

bool      fs_utils_exists(const char* path);
bool      fs_utils_is_directory(const char* path);
bool      fs_utils_is_file(const char* path);
esp_err_t fs_utils_remove(const char* path);
esp_err_t fs_utils_copy_recursive(const char* src, const char* dst);
esp_err_t fs_utils_mkdir_recursive(const char* path, bool force_remove_filename);
uint64_t  fs_utils_get_directory_size(const char* path);
size_t    fs_utils_get_file_size(FILE* fd);
// Reads a whole file into a new buffer (free it). null_terminate: add a null byte after the data, for files read as
// a string (e.g. JSON).
uint8_t*  fs_utils_load_file_to_ram(FILE* fd, bool null_terminate);
