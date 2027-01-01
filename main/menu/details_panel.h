#pragma once

#include "menu/screen_run.h"
#include "pax_gfx.h"

// The details of the selected entry of a list (Apps, Repository): its icon, name, version, author, category, status
// and description, right of the list on wide displays and below it on tall ones; small displays have none

typedef struct {
    pax_buf_t*  icon;
    char const* name;
    char const* version;
    char const* author;
    char const* category;  // As the repository names it ("event_related")
    char const* status;    // In the highlight color, e.g. "Installed (SD card)"; NULL: none
    char const* description;
    char const* license;
    char const* url;
} details_panel_t;

// Sets the screen's reserve_right or reserve_bottom for the panel (leaves both if the display has no room)
void details_panel_reserve(gui_screen_t* screen, pax_buf_t* buffer);

// Draws the panel in the space reserve_right or reserve_bottom keeps free (details NULL: an empty area)
void details_panel_draw(gui_screen_t* screen, pax_buf_t* buffer, details_panel_t const* details);
