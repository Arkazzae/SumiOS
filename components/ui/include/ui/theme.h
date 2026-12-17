/* The look of the system screens: greys, text by role and the unit of everything that moves. */
#pragma once

#include "gfx/assets.h"

/* Levels of white, 0 to 15, as named in docs/design.md. */
enum {
    UI_BACKGROUND = 0,
    UI_CARD = 2,
    UI_SHEET = 3,
    UI_ON_FOCUS_SECONDARY = 6,
    UI_SECONDARY = 9,
    UI_STATUS = 11,
    UI_FOCUS = 15,
};

/* Levels the design pictures use for one purpose each. */
enum {
    UI_BAR_EMPTY = 4, /* Empty part of a progress bar over a coloured background. */
    UI_BUTTON = 5,    /* An unselected button on a sheet. */
    UI_OUTLINE = 6,   /* The battery and the missing bars of Wi-Fi. */
    UI_HINT = 7,      /* The completion after typed text. */
    UI_ROW_ICON = 12, /* Icons on unselected rows. */
};

/* Only the letters of the word hello in every language, made by tools/font in font_hello.c. */
extern const gfx_font_t gfx_font_hello;

/* Text by role. Tracks are in 1/16 px. */
#define UI_FONT_CLOCK        (&gfx_font_clock_62)
#define UI_FONT_CLOCK_LIVE   (&gfx_font_clock_44)
#define UI_FONT_TITLE        (&gfx_font_inter_19_700)
#define UI_FONT_APP          (&gfx_font_inter_17_600) /* Also dialog titles and typed text. */
#define UI_FONT_ROW          (&gfx_font_inter_15_500)
#define UI_FONT_ROW_FOCUS    (&gfx_font_inter_15_600) /* Also the title of a live card. */
#define UI_FONT_VALUE        (&gfx_font_inter_14_500)
#define UI_FONT_VALUE_STRONG (&gfx_font_inter_14_600) /* Also the date, notices and buttons. */
#define UI_FONT_STATUS       (&gfx_font_inter_12_600)
#define UI_FONT_HELLO        (&gfx_font_hello) /* 52 px, 600. */
enum { UI_TRACK_CLOCK = -32, UI_TRACK_CLOCK_LIVE = -23 };

static inline gfx_style_t ui_style(const gfx_font_t *font, unsigned level, gfx_align_t align)
{
    return (gfx_style_t){font, align, 0, {(uint16_t)level, 255}};
}

/* Positions and amounts that move, with 16 fractional bits: UI_ONE is one app, one row or all of
 * a change. Screens are drawn from whole numbers only, so a picture is the same on every
 * computer. */
typedef int32_t ui_frac_t;
#define UI_ONE     65536
#define UI_FRAC(v) ((ui_frac_t)((v) * UI_ONE))
