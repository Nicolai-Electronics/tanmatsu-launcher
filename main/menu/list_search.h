#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp/input.h"
#include "gui_style.h"
#include "pax_gfx.h"

// Searching a list by typing (Apps, Repository): matching names and texts, taking typed keys and drawing the search bar

#define LIST_SEARCH_SIZE 32  // What can be typed, with its terminator

// How well a name matches what was typed, ignoring case, spaces and punctuation: 0 the name begins with it, 1 a word in
// the name begins with it, 2 the name contains it, 3 the name has its letters in that order, -1 no match. marks gets the
// bytes of the name that matched (bit n: byte n). Show tier LIST_SEARCH_LOOSE matches only when nothing else matches:
// with many names, letters in order match too much ("keen": "QuaKE III arENa").
int list_search_match(char const* name, char const* query, uint64_t* marks);

#define LIST_SEARCH_LOOSE 3

// Whether a longer text (a description) contains what was typed, ignoring case, spaces and punctuation
bool list_search_in_text(char const* text, char const* query);

// Adds a typed character to the query. Returns true if the key was the search's (also when the query is full).
bool list_search_type(char* query, size_t size, bsp_input_event_t const* event);

// The search bar, one list row high: a chip (e.g. a category; NULL: none), "Search: " with the query and a cursor, and
// "shown of total" at the right
void list_search_draw_bar(pax_buf_t* buffer, gui_theme_t* theme, float x, float y, float width, char const* chip,
                          char const* query, size_t shown, size_t total);
