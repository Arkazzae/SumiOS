/* Whether the texts of an app have room where it draws them, in every language it speaks. This
 * brings the text.h of the app along. */
#pragma once

#include <stdio.h>
#include <string.h>

#include "gfx/text.h"
#include "stage/stage.h"
#include "test.h"
#include "text.h"

/* The languages with pictures of their own, besides English and Polish. */
enum { LANGUAGES = 3 };
static const char *const languages[LANGUAGES] = {"es", "fr", "ru"};

/* The screen looks exactly like <name>-<language>.png. */
static inline bool pictured(const char *name, const char *language)
{
    char picture[64];
    snprintf(picture, sizeof picture, "%s-%s", name, language);
    return stage_picture(picture);
}

typedef struct {
    int text;
    os_font_t font;
    int room, rows; /* Rows is 0 for a text that never wraps, or the most it may take. */
} text_place_t;

static inline int text_wide(const char *t, os_font_t font)
{
    return gfx_text_width(os_font(font), t, strlen(t), 0);
}

/* Breaks lines like line_bytes in common/ui.h. */
static inline int text_rows(const char *t, os_font_t font, int room)
{
    for (int rows = 1;; rows++) {
        size_t all = strlen(t), n = gfx_text_fit(os_font(font), t, all, 0, room);
        if (n == all || !n)
            return n ? rows : 99;
        size_t at = n;
        while (at && t[at] != ' ')
            at--;
        if (!at)
            return 99; /* A word that is too long would be cut. */
        t += at + 1;
    }
}

static inline bool fits(const char *language, const char *t, os_font_t font, int room, int rows)
{
    int wide = text_wide(t, font);
    if (rows ? text_rows(t, font, room) <= rows : wide <= room)
        return true;
    printf("%s: \"%s\" takes %d px, there is room for %d", language, t, wide, room);
    printf(rows ? " in %d rows\n" : "\n", rows);
    return false;
}

/* `but` leaves out a language, NULL for none. */
static inline void words_fit(const text_place_t *places, size_t count, const char *but)
{
    for (int l = 0; l < TEXT_LANGUAGES; l++)
        for (size_t i = 0; i < count && (!but || strcmp(text_codes[l], but)); i++)
            CHECK(fits(text_codes[l], text_in(text_codes[l], (text_t)places[i].text),
                       places[i].font, places[i].room, places[i].rows));
}
#define WORDS_FIT(places) words_fit(places, sizeof places / sizeof *places, NULL)
/* For a place where the text of one language is known to be cut until it gets a shorter one. */
#define WORDS_FIT_BUT(language, places) words_fit(places, sizeof places / sizeof *places, language)

/* Two texts on one line of `room` px, from its left and its right edge, stay 8 px apart. `but`
 * leaves out a language, NULL for none. */
static inline void both_fit_but(const char *but, int left, os_font_t left_font, int right,
                                os_font_t right_font, int room)
{
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        const char *a = text_in(text_codes[l], (text_t)left);
        const char *b = text_in(text_codes[l], (text_t)right);
        int wide = text_wide(a, left_font) + 8 + text_wide(b, right_font);
        if (but && !strcmp(text_codes[l], but))
            continue;
        if (wide > room)
            printf("%s: \"%s\" and \"%s\" take %d px of %d\n", text_codes[l], a, b, wide, room);
        CHECK(wide <= room);
    }
}
static inline void both_fit(int left, os_font_t left_font, int right, os_font_t right_font,
                            int room)
{
    both_fit_but(NULL, left, left_font, right, right_font, room);
}
