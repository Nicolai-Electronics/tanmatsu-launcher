#pragma once

#include <stdbool.h>
#include "app_metadata_parser.h"
#include "gui_style.h"
#include "pax_types.h"

void execute_app(pax_buf_t* buffer, gui_theme_t* theme, pax_vec2_t position, app_t* app);

void menu_apps(bool favorites_only);

// The favorite apps, sorted by name. Free them with free_list_of_apps().
size_t menu_apps_get_favorites(app_t** out_list, size_t list_size);

// Start an app the way the Apps menu does (copying it into AppFS first if needed).
void menu_apps_start(app_t* app);

// Put the device into a known state before handing control to an app:
// switch USB to flash/monitor (debug) mode and power the radio off.
void prepare_device_for_app_launch(void);
