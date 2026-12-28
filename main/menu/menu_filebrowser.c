#include "menu_filebrowser.h"
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "common/theme.h"
#include "gui_menu.h"
#include "icons.h"
#include "menu/menu_helpers.h"
#include "menu/message_dialog.h"

// Item argument: the item's index in the menu, shifted left by one, with the lowest bit set for directories
#define ITEM_ARG(index, is_dir) ((void*)(((uintptr_t)(index) << 1) | ((is_dir) ? 1 : 0)))
#define ITEM_INDEX(arg)         ((size_t)((uintptr_t)(arg) >> 1))
#define ITEM_IS_DIR(arg)        (((uintptr_t)(arg) & 1) != 0)

typedef enum {
    BROWSE_BACK,    // Left the browser
    BROWSE_RELOAD,  // Changed directory: read the new one
    BROWSE_FILE,    // A file was selected
} browse_result_t;

typedef struct {
    menu_t*         menu;
    char*           path;
    size_t          path_size;
    char*           out_filename;
    size_t          filename_size;
    browse_result_t result;
} browse_ctx_t;

static bool matches_filter(const char* name, const char* filter[], size_t filter_length) {
    if (filter_length == 0) {
        return true;
    }
    for (size_t i = 0; i < filter_length; i++) {
        size_t name_length   = strlen(name);
        size_t suffix_length = strlen(filter[i]);
        if (name_length > suffix_length && strcmp(name + name_length - suffix_length, filter[i]) == 0) {
            return true;
        }
    }
    return false;
}

static void insert_item(menu_t* menu, const char* label, bool is_dir) {
    menu_insert_item_icon(menu, label, NULL, ITEM_ARG(menu_get_length(menu), is_dir), -1,
                          get_icon(is_dir ? ICON_SD_CARD : ICON_INFO));
}

static void populate_menu(const char* path, menu_t* menu, const char* filter[], size_t filter_length) {
    DIR* dir = opendir(path);
    if (dir == NULL) {
        return;
    }
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_type == DT_DIR) {
            insert_item(menu, entry->d_name, true);
        } else if (matches_filter(entry->d_name, filter, filter_length)) {
            insert_item(menu, entry->d_name, false);
        }
    }
    closedir(dir);
}

static bool on_select(void* arg, void* user_ctx) {
    browse_ctx_t* ctx   = user_ctx;
    const char*   label = menu_get_label(ctx->menu, ITEM_INDEX(arg));
    if (label == NULL) {
        return false;
    }
    if (strcmp(label, "..") == 0) {
        char* last_slash = strrchr(ctx->path, '/');
        if (last_slash != NULL) {
            *last_slash = '\0';
        }
        ctx->result = BROWSE_RELOAD;
        return true;
    }
    if (ITEM_IS_DIR(arg)) {
        if (strlen(ctx->path) + strlen(label) + 2 > ctx->path_size) {
            message_dialog(get_icon(ICON_ERROR), "Error", "Path too long, can not navigate into directory", "Go back");
            return false;
        }
        strcat(ctx->path, "/");
        strcat(ctx->path, label);
        ctx->result = BROWSE_RELOAD;
        return true;
    }
    snprintf(ctx->out_filename, ctx->filename_size, "%s/%s", ctx->path, label);
    ctx->result = BROWSE_FILE;
    return true;
}

bool menu_filebrowser(const char* in_path, const char* filter[], size_t filter_length, char* out_filename,
                      size_t filename_size, const char* title) {
    char path[260] = {0};
    strncpy(path, in_path, sizeof(path) - 1);

    while (true) {
        menu_t menu = {0};
        menu_initialize(&menu);
        if (strcmp(path, "/sd") != 0 && strcmp(path, "/int") != 0) {
            insert_item(&menu, "..", true);
        }
        populate_menu(path, &menu, filter, filter_length);

        browse_ctx_t ctx = {
            .menu          = &menu,
            .path          = path,
            .path_size     = sizeof(path),
            .out_filename  = out_filename,
            .filename_size = filename_size,
            .result        = BROWSE_BACK,
        };
        // menu_run_list() frees the menu
        menu_run_list(&menu, ((gui_element_icontext_t[]){{get_icon(ICON_SD_CARD), (char*)title}}), 1,
                      MENU_FOOTER_BACK, MENU_FOOTER_NAV_SELECT, on_select, &ctx, false);
        if (ctx.result != BROWSE_RELOAD) {
            return ctx.result == BROWSE_FILE;
        }
    }
}
