#include "list_search.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "gui_background.h"

static bool is_name_char(unsigned char c) {
    return isalnum(c) || c >= 0x80;  // Letters and digits count, spaces and punctuation don't
}

// The query's letters and digits in lower case; returns their number
static size_t normalize_query(char const* query, char* out) {
    size_t length = 0;
    for (char const* c = query; *c != '\0' && length < LIST_SEARCH_SIZE - 1; c++) {
        if (is_name_char((unsigned char)*c)) {
            out[length++] = (char)tolower((unsigned char)*c);
        }
    }
    return length;
}

int list_search_match(char const* name, char const* query, uint64_t* marks) {
    char   wanted[LIST_SEARCH_SIZE];
    size_t wanted_length = normalize_query(query, wanted);
    *marks               = 0;
    if (wanted_length == 0) {
        return 0;
    }

    size_t position[128];  // Where each letter of the name is in the name
    char   letters[128];   // The name's letters and digits, in lower case
    size_t count = 0;
    for (size_t i = 0; name[i] != '\0' && count < sizeof(letters); i++) {
        unsigned char c = (unsigned char)name[i];
        if (is_name_char(c)) {
            position[count] = i;
            letters[count]  = (char)tolower(c);
            count++;
        }
    }

    int    best    = -1;
    size_t best_at = 0;
    for (size_t at = 0; at + wanted_length <= count && best != 0; at++) {
        if (memcmp(letters + at, wanted, wanted_length) != 0) {
            continue;
        }
        size_t i          = position[at];
        bool   word_start = i == 0 || !is_name_char((unsigned char)name[i - 1]) ||
                          (isupper((unsigned char)name[i]) && islower((unsigned char)name[i - 1]));
        int tier = at == 0 ? 0 : word_start ? 1 : 2;
        if (best < 0 || tier < best) {
            best    = tier;
            best_at = at;
        }
    }
    if (best >= 0) {
        for (size_t k = 0; k < wanted_length; k++) {
            if (position[best_at + k] < 64) {
                *marks |= 1ULL << position[best_at + k];
            }
        }
        return best;
    }

    size_t found = 0;
    for (size_t at = 0; at < count && found < wanted_length; at++) {
        if (letters[at] == wanted[found]) {
            if (position[at] < 64) {
                *marks |= 1ULL << position[at];
            }
            found++;
        }
    }
    if (found == wanted_length) {
        return 3;
    }
    *marks = 0;
    return -1;
}

bool list_search_in_text(char const* text, char const* query) {
    char   wanted[LIST_SEARCH_SIZE];
    size_t wanted_length = normalize_query(query, wanted);
    if (wanted_length == 0 || text == NULL) {
        return wanted_length == 0;
    }
    for (char const* start = text; *start != '\0'; start++) {
        if (!is_name_char((unsigned char)*start) || tolower((unsigned char)*start) != wanted[0]) {
            continue;
        }
        size_t      found = 0;
        char const* c     = start;
        while (*c != '\0' && found < wanted_length) {
            if (is_name_char((unsigned char)*c)) {
                if (tolower((unsigned char)*c) != wanted[found]) {
                    break;
                }
                found++;
            }
            c++;
        }
        if (found == wanted_length) {
            return true;
        }
    }
    return false;
}

bool list_search_type(char* query, size_t size, bsp_input_event_t const* event) {
    if (event->type != INPUT_EVENT_TYPE_KEYBOARD) {
        return false;
    }
    char c = event->args_keyboard.ascii;
    if (c <= 0x20 && query[0] == '\0') {
        return false;  // No search begins with a space
    }
    if (c < 0x20 || c > 0x7E ||
        (event->args_keyboard.modifiers &
         (BSP_INPUT_MODIFIER_CTRL | BSP_INPUT_MODIFIER_ALT | BSP_INPUT_MODIFIER_FUNCTION))) {
        return false;
    }
    size_t length = strlen(query);
    if (length + 1 >= size) {
        return true;  // Full: the key is still the search's
    }
    query[length]     = c;
    query[length + 1] = '\0';
    return true;
}

void list_search_draw_bar(pax_buf_t* buffer, gui_theme_t* theme, float x, float y, float width, char const* chip,
                          char const* query, size_t shown, size_t total) {
    float height = theme->menu.list_entry_height;
    float text_y = y + ((height - theme->menu.text_height) / 2) + 1;
    gui_background_fill(buffer, theme, x, y, width, height);
    if (chip != NULL && chip[0] != '\0') {
        float chip_width = pax_text_size(theme->menu.text_font, theme->menu.text_height, chip).x + 20;
        pax_simple_rect(buffer, theme->palette.color_highlight_primary, x, y, chip_width, height);
        pax_draw_text(buffer, theme->palette.color_background, theme->menu.text_font, theme->menu.text_height, x + 10,
                      text_y, chip);
        x     += chip_width + 8;
        width -= chip_width + 8;
    }
    pax_outline_rect(buffer, theme->palette.color_highlight_primary, x, y, width, height - 1);
    float       tx     = x + 8;
    char const* prompt = "Search: ";
    pax_draw_text(buffer, theme->palette.color_foreground, theme->menu.text_font, theme->menu.text_height, tx, text_y,
                  prompt);
    tx += pax_text_size(theme->menu.text_font, theme->menu.text_height, prompt).x;
    pax_draw_text(buffer, theme->palette.color_foreground, theme->menu.text_font, theme->menu.text_height, tx, text_y,
                  query);
    tx += pax_text_size(theme->menu.text_font, theme->menu.text_height, query).x;
    pax_simple_rect(buffer, theme->palette.color_foreground, tx + 1, text_y, 2, theme->menu.text_height);
    char count[32];
    snprintf(count, sizeof(count), "%u of %u", (unsigned)shown, (unsigned)total);
    pax_right_text(buffer, theme->palette.color_foreground, theme->menu.text_font, theme->menu.text_height,
                   x + width - 8, text_y, count);
}
