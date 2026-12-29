#include "words.h"

#include <string.h>

#include "gfx/assets.h"
#include "gfx/text.h"
#include "text.h"

_Static_assert(TEXT_WORDS_HOUR_12 - TEXT_WORDS_HOUR_1 == 11, "the hours follow each other");
_Static_assert(TEXT_WORDS_HOUR_OF_12 - TEXT_WORDS_HOUR_OF_1 == 11, "the hours follow each other");

typedef char *pattern_t(const char *language, char *out, size_t size, const char *hour);

/* Which name each pattern takes, as the English text has it: the hour, the hour in its second
 * form, or the next hour. Every translation has the same, the text tool checks that. */
enum { HOUR, HOUR_OF, NEXT };

static const struct {
    pattern_t *text;
    unsigned char name;
} patterns[12] = {
    {text_words_0, HOUR},     {text_words_5, HOUR_OF},  {text_words_10, HOUR_OF},
    {text_words_15, HOUR_OF}, {text_words_20, HOUR_OF}, {text_words_25, HOUR_OF},
    {text_words_30, HOUR},    {text_words_35, NEXT},    {text_words_40, NEXT},
    {text_words_45, NEXT},    {text_words_50, NEXT},    {text_words_55, NEXT},
};

static int width(const char *text, size_t len)
{
    return gfx_text_width(&gfx_font_words_29, text, len, 0);
}

int words(const char *language, int hour, int minute, char lines[WORDS_LINES][WORDS_LINE])
{
    int five = (minute + 2) / 5, h = (hour + five / 12) % 12, name = patterns[five % 12].name;
    /* German half hours refer to the coming hour, even five minutes before. */
    bool german = !strcmp(language, "de");
    if (german && five >= 5 && five < 12)
        name = NEXT;
    int index = name == NEXT ? h : (h + 11) % 12; /* From one o'clock. */
    /* Only the full hour takes "ein" instead of "eins". */
    bool inflected = name == HOUR_OF || (name == NEXT && german);
    text_t id = (text_t)((inflected ? TEXT_WORDS_HOUR_OF_1 : TEXT_WORDS_HOUR_1) + index);
    char all[WORDS_LINES * WORDS_LINE];
    const char *p = patterns[five % 12].text(language, all, sizeof all, text_in(language, id));
    int n = 0;
    while (*p == ' ')
        p++;
    while (*p && n < WORDS_LINES) {
        size_t len = strcspn(p, " ");
        for (;;) {
            size_t more = len + strspn(p + len, " ");
            size_t word = more + strcspn(p + more, " ");
            if (word == more || width(p, word) > WORDS_WIDTH || word >= WORDS_LINE)
                break;
            len = word;
        }
        if (len >= WORDS_LINE)
            len = WORDS_LINE - 1;
        memcpy(lines[n], p, len);
        lines[n++][len] = 0;
        p += len;
        while (*p == ' ')
            p++;
    }
    return n;
}
