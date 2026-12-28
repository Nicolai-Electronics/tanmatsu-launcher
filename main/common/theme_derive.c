#include "theme_derive.h"
#include <math.h>
#include <stddef.h>
#include "theme_presets.h"

// ---- Fixed palettes ------------------------------------------------------------------------------------------------
// The presets keep the palettes of the hand-written themes they replace. A base color + mode in this table gets exactly
// this palette (their colors don't all meet the contrast rules below). All other combinations are derived.

#define LIGHT_BACKGROUND 0xFFEEEAEE
#define LIGHT_ACTIVE     0xFFFFFFFF
#define LIGHT_PRIMARY    0xFF01BC99  // Teal: the default accent
#define LIGHT_SECONDARY  0xFFFFCF53
#define LIGHT_TERTIARY   0xFFFF017F

#define DARK_BACKGROUND 0xFF000000
#define DARK_PRIMARY    0xFF71B7B4  // Teal: the default accent
#define DARK_SECONDARY  0xFFCFED58
#define DARK_TERTIARY   0xFFFE6158

// The light themes: the base color on a light grey background
#define LIGHT_FIXED(color) \
    {color, false, {color, LIGHT_BACKGROUND, color, LIGHT_ACTIVE, LIGHT_PRIMARY, LIGHT_SECONDARY, LIGHT_TERTIARY}}

typedef struct {
    pax_col_t     base;
    bool          dark;
    gui_palette_t palette;
} fixed_palette_t;

static fixed_palette_t const fixed_palettes[] = {
    LIGHT_FIXED(THEME_COLOR_BLACK),
    LIGHT_FIXED(THEME_COLOR_RED),
    LIGHT_FIXED(THEME_COLOR_GREEN),
    LIGHT_FIXED(THEME_COLOR_BLUE),
    LIGHT_FIXED(THEME_COLOR_PURPLE),
    LIGHT_FIXED(THEME_COLOR_ORANGE),
    LIGHT_FIXED(THEME_COLOR_COMMODORE_BLUE),
    // Dark: black devices are shown white on black
    {THEME_COLOR_BLACK,
     true,
     {0xFFFFFFFF, DARK_BACKGROUND, 0xFFFFFFFF, DARK_BACKGROUND, DARK_PRIMARY, DARK_SECONDARY, DARK_TERTIARY}},
};

// ---- Color math ----------------------------------------------------------------------------------------------------

static hsl_t to_hsl(pax_col_t color) {
    float r   = ((color >> 16) & 0xFF) / 255.0f;
    float g   = ((color >> 8) & 0xFF) / 255.0f;
    float b   = (color & 0xFF) / 255.0f;
    float max = fmaxf(r, fmaxf(g, b));
    float min = fminf(r, fminf(g, b));
    hsl_t out = {0.0f, 0.0f, (max + min) / 2.0f};
    float d   = max - min;
    if (d > 0.0f) {
        out.s = d / (1.0f - fabsf(2.0f * out.l - 1.0f));
        if (max == r) {
            out.h = 60.0f * fmodf((g - b) / d + 6.0f, 6.0f);
        } else if (max == g) {
            out.h = 60.0f * ((b - r) / d + 2.0f);
        } else {
            out.h = 60.0f * ((r - g) / d + 4.0f);
        }
    }
    return out;
}

static pax_col_t from_hsl(hsl_t in) {
    float c = (1.0f - fabsf(2.0f * in.l - 1.0f)) * in.s;
    float x = c * (1.0f - fabsf(fmodf(in.h / 60.0f, 2.0f) - 1.0f));
    float m = in.l - c / 2.0f;
    float r = 0, g = 0, b = 0;
    if (in.h < 60) {
        r = c, g = x;
    } else if (in.h < 120) {
        r = x, g = c;
    } else if (in.h < 180) {
        g = c, b = x;
    } else if (in.h < 240) {
        g = x, b = c;
    } else if (in.h < 300) {
        r = x, b = c;
    } else {
        r = c, b = x;
    }
    uint32_t ri = (uint32_t)lroundf(fminf(fmaxf(r + m, 0.0f), 1.0f) * 255.0f);
    uint32_t gi = (uint32_t)lroundf(fminf(fmaxf(g + m, 0.0f), 1.0f) * 255.0f);
    uint32_t bi = (uint32_t)lroundf(fminf(fmaxf(b + m, 0.0f), 1.0f) * 255.0f);
    return 0xFF000000 | (ri << 16) | (gi << 8) | bi;
}

hsl_t theme_to_hsl(pax_col_t color) {
    return to_hsl(color);
}

pax_col_t theme_from_hsl(hsl_t hsl) {
    return from_hsl(hsl);
}

static float channel_luminance(uint32_t value) {
    float c = value / 255.0f;
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static float luminance(pax_col_t color) {
    return 0.2126f * channel_luminance((color >> 16) & 0xFF) + 0.7152f * channel_luminance((color >> 8) & 0xFF) +
           0.0722f * channel_luminance(color & 0xFF);
}

float theme_contrast(pax_col_t a, pax_col_t b) {
    float la = luminance(a);
    float lb = luminance(b);
    return la > lb ? (la + 0.05f) / (lb + 0.05f) : (lb + 0.05f) / (la + 0.05f);
}

// The lowest contrast of the color against each of the others
static float min_contrast(pax_col_t color, pax_col_t const* against, size_t count) {
    float result = 21.0f;
    for (size_t i = 0; i < count; i++) {
        result = fminf(result, theme_contrast(color, against[i]));
    }
    return result;
}

// Keeps hue and saturation and makes the color darker (or lighter) until its contrast against each of the given colors
// is at least min_ratio. Stops at black (or white).
static pax_col_t with_contrast(pax_col_t color, pax_col_t const* against, size_t count, float min_ratio, bool darker) {
    hsl_t     hsl    = to_hsl(color);
    pax_col_t result = color | 0xFF000000;
    while (min_contrast(result, against, count) < min_ratio) {
        if (darker ? hsl.l <= 0.0f : hsl.l >= 1.0f) {
            break;
        }
        hsl.l  = darker ? fmaxf(hsl.l - 0.01f, 0.0f) : fminf(hsl.l + 0.01f, 1.0f);
        result = from_hsl(hsl);
    }
    return result;
}

// A neutral color tinted with the base color's hue
static pax_col_t tinted(hsl_t base, float max_saturation, float lightness) {
    return from_hsl((hsl_t){base.h, fminf(base.s, max_saturation), lightness});
}

// ---- Derivation ----------------------------------------------------------------------------------------------------

#define TEXT_CONTRAST      7.0f  // Text against its background (WCAG AAA)
#define HIGHLIGHT_CONTRAST 3.0f  // Selection and focus marks against the active background (WCAG non-text)
#define ACCENT_SEPARATION  1.5f  // The accent against the text color, so a selection mark doesn't look like text

// The accent as the primary highlight: visible on the active background and different from the text color
static pax_col_t accent_color(pax_col_t accent, gui_palette_t const* palette, bool dark) {
    pax_col_t background = palette->color_active_background;
    pax_col_t result     = with_contrast(accent, &background, 1, HIGHLIGHT_CONTRAST, !dark);
    if (theme_contrast(result, palette->color_foreground) < ACCENT_SEPARATION) {
        // Too close to the text color: move it towards the background, as long as it stays visible
        hsl_t hsl = to_hsl(result);
        while (theme_contrast(result, palette->color_foreground) < ACCENT_SEPARATION) {
            hsl.l                = dark ? hsl.l - 0.01f : hsl.l + 0.01f;
            pax_col_t candidate  = from_hsl(hsl);
            bool      out_range  = hsl.l <= 0.0f || hsl.l >= 1.0f;
            if (out_range || theme_contrast(candidate, background) < HIGHLIGHT_CONTRAST) {
                break;
            }
            result = candidate;
        }
    }
    return result;
}

void theme_derive(theme_input_t const* in, gui_palette_t* out) {
    pax_col_t base = in->base | 0xFF000000;

    bool fixed = false;
    for (size_t i = 0; i < sizeof(fixed_palettes) / sizeof(fixed_palettes[0]); i++) {
        if (fixed_palettes[i].base == base && fixed_palettes[i].dark == in->dark) {
            *out  = fixed_palettes[i].palette;
            fixed = true;
            break;
        }
    }

    if (!fixed) {
        hsl_t hsl = to_hsl(base);
        if (in->dark) {
            out->color_background        = tinted(hsl, 0.15f, 0.06f);
            out->color_active_background = tinted(hsl, 0.15f, 0.14f);
            out->color_highlight_secondary = DARK_SECONDARY;
            out->color_highlight_tertiary  = DARK_TERTIARY;
        } else {
            out->color_background          = tinted(hsl, 0.10f, 0.925f);
            out->color_active_background   = LIGHT_ACTIVE;
            out->color_highlight_secondary = LIGHT_SECONDARY;
            out->color_highlight_tertiary  = LIGHT_TERTIARY;
        }
        pax_col_t backgrounds[]      = {out->color_background, out->color_active_background};
        out->color_foreground        = with_contrast(base, backgrounds, 2, TEXT_CONTRAST, !in->dark);
        out->color_active_foreground = out->color_foreground;
        out->color_highlight_primary = accent_color(in->dark ? DARK_PRIMARY : LIGHT_PRIMARY, out, in->dark);
    }

    if (in->accent != THEME_COLOR_NONE) {
        out->color_highlight_primary = accent_color(in->accent, out, in->dark);
    }
}
