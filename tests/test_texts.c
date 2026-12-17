/* The texts of the shell in every language there is: each fits where it is shown. */
#include <limits.h>
#include <string.h>

#include "gfx/assets.h"
#include "test.h"
#include "text.h"
#include "ui/theme.h"

/* Where a text is shown, with the room in pixels from components/ui/src. */
typedef enum {
    TITLE,  /* list.c, the title of the list. */
    ROW,    /* list.c, a row with its value at the right. */
    FOUND,  /* A row that is also a result in search.c. */
    VALUE,  /* list.c, the value of a row. */
    KIND,   /* search.c, what a result is. */
    LINE,   /* search.c, the line above the results. */
    NOTICE, /* home.c, the line below the clock. */
} place_t;

static const struct {
    text_t id;
    place_t place;
    const char
        *value; /* The widest value next to a row. NULL: the time or the text TEXT_NOT_SET. */
} places[] = {
    {TEXT_LANGUAGE, ROW, ""}, /* The list of languages. */
    {TEXT_SETTINGS, TITLE, NULL},      {TEXT_BRIGHTNESS, FOUND, "100%"},
    {TEXT_TIME, FOUND, NULL},          {TEXT_BATTERY, FOUND, "100%"},
    {TEXT_VERSION, FOUND, "10.10.10"}, {TEXT_SET_HOURS, ROW, "23:59"},
    {TEXT_SET_MINUTES, ROW, "23:59"},  {TEXT_NOT_SET, VALUE, NULL},
    {TEXT_SET_THE_TIME, NOTICE, NULL}, {TEXT_APP, KIND, NULL},
    {TEXT_SETTING, KIND, NULL},        {TEXT_NO_RESULTS, LINE, NULL},
    {TEXT_DID_YOU_MEAN, LINE, NULL},
};

static int width(const gfx_font_t *font, const char *s)
{
    return gfx_text_width(font, s, strlen(s), 0);
}

static int max(int a, int b)
{
    return a > b ? a : b;
}

static void fits(const char *language, const char *s, const gfx_font_t *font, int room)
{
    int w = width(font, s);
    if (w > room) {
        printf("%s: \"%s\" is %d px wide, the room is %d px\n", language, s, w, room);
        test_failures++;
    }
}

static void fit(const char *language, int i)
{
    const char *s = text_in(language, places[i].id);
    const char *value = places[i].value;
    int used = value ? width(UI_FONT_VALUE, value)
                     : max(width(UI_FONT_VALUE, "23:59"),
                           width(UI_FONT_VALUE, text_in(language, TEXT_NOT_SET)));
    switch (places[i].place) {
    case TITLE:
        fits(language, s, UI_FONT_TITLE, 180);
        break;
    case FOUND:
        fits(language, s, UI_FONT_ROW_FOCUS,
             173 - width(UI_FONT_VALUE, text_in(language, TEXT_SETTING)));
        /* fall through */
    case ROW:
        fits(language, s, UI_FONT_ROW, 175 - used);
        fits(language, s, UI_FONT_ROW_FOCUS, 179 - used);
        break;
    case VALUE:
    case KIND:
        fits(language, s, UI_FONT_VALUE, 96);
        break;
    case LINE:
        fits(language, s, UI_FONT_VALUE, 216);
        break;
    case NOTICE:
        fits(language, s, UI_FONT_VALUE_STRONG, 216);
        break;
    }
}

static void test_fit(void)
{
    bool placed[TEXT_COUNT] = {0};
    for (size_t i = 0; i < sizeof places / sizeof *places; i++)
        placed[places[i].id] = true;
    for (int id = 0; id < TEXT_COUNT; id++)
        CHECK(placed[id]);

    CHECK(!strcmp(text_codes[0], "en"));
    for (int k = 0; k < TEXT_LANGUAGES; k++) {
        const char *language = text_codes[k];
        CHECK(k < 2 || strcmp(text_codes[k - 1], language) < 0);
        for (size_t i = 0; i < sizeof places / sizeof *places; i++)
            fit(language, (int)i);
        char line[64];
        fits(language, text_battery_low(language, line, sizeof line, 100), UI_FONT_VALUE_STRONG,
             216);
    }
}

static void test_languages(void)
{
    CHECK(!strcmp(text_in(NULL, TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("en", TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("pl", TEXT_BATTERY), "Bateria"));
    CHECK(!strcmp(text_in("p", TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("", TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("pl_PL", TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("xx", TEXT_BATTERY), "Battery"));
}

static void test_fill(void)
{
    char out[40];
    memset(out, 'x', sizeof out);
    CHECK(text_battery_low("en", out, sizeof out, 9) == out);
    CHECK(!strcmp(out, "Battery low, 9%"));
    CHECK(!strcmp(text_battery_low("pl", out, sizeof out, 0), "Bateria słaba, 0%"));
    CHECK(!strcmp(text_battery_low(NULL, out, sizeof out, INT_MIN), "Battery low, -2147483648%"));
    CHECK(!strcmp(text_battery_low(NULL, out, sizeof out, INT_MAX), "Battery low, 2147483647%"));

    /* Cut inside the number, then right after it. */
    CHECK(!strcmp(text_battery_low("en", out, 15, 10), "Battery low, 1"));
    CHECK(!strcmp(text_battery_low("en", out, 16, 10), "Battery low, 10"));

    /* "ł" has two bytes: room for one of them leaves it out. */
    CHECK(!strcmp(text_battery_low("pl", out, 11, 5), "Bateria s"));
    CHECK(!strcmp(text_battery_low("pl", out, 12, 5), "Bateria sł"));
    CHECK(!strcmp(text_battery_low("pl", out, 13, 5), "Bateria sła"));

    memset(out, 'x', sizeof out);
    CHECK(!strcmp(text_battery_low("pl", out, 1, 5), ""));
    CHECK_EQ(out[1], 'x');
    CHECK(!strcmp(text_battery_low("pl", out, 2, 5), "B"));
    CHECK_EQ(out[2], 'x');
}

int main(void)
{
    test_fit();
    test_languages();
    test_fill();
    TEST_END();
}
