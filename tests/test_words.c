#include "../components/shell/src/words.h"

#include <string.h>

#include "gfx/assets.h"
#include "gfx/text.h"
#include "test.h"

static void says(const char *language, int hour, int minute, const char *a, const char *b,
                 const char *c)
{
    char lines[WORDS_LINES][WORDS_LINE];
    const char *want[3] = {a, b, c};
    int n = words(language, hour, minute, lines);
    CHECK_EQ(n, !!a + !!b + !!c);
    for (int i = 0; i < n && i < 3; i++) {
        if (!want[i] || strcmp(lines[i], want[i])) {
            printf("%s %d:%02d line %d is \"%s\", want \"%s\"\n", language, hour, minute, i,
                   lines[i], want[i] ? want[i] : "nothing");
            test_failures++;
        }
    }
}

/* Every five minutes of the day, in every language: one to three lines that fit. */
static void every_moment_fits(void)
{
    static const char *const languages[] = {"en", "de", "es", "fr", "pl", "ru"};
    for (size_t l = 0; l < sizeof languages / sizeof *languages; l++) {
        for (int m = 0; m < 24 * 60; m += 5) {
            char lines[WORDS_LINES][WORDS_LINE];
            int n = words(languages[l], m / 60, m % 60, lines);
            CHECK(n >= 1 && n <= WORDS_LINES);
            for (int i = 0; i < n; i++) {
                size_t len = strlen(lines[i]);
                CHECK(len > 0 && lines[i][0] != ' ' && lines[i][len - 1] != ' ');
                CHECK(gfx_text_width(&gfx_font_words_29, lines[i], len, 0) <= WORDS_WIDTH);
            }
        }
    }
}

int main(void)
{
    every_moment_fits();
    says("pl", 14, 5, "pięć po drugiej", NULL, NULL);
    says("pl", 7, 35, "za dwadzieścia", "pięć ósma", NULL);
    says("pl", 0, 0, "dwunasta", NULL, NULL);
    says("pl", 12, 2, "dwunasta", NULL, NULL);
    says("pl", 23, 58, "dwunasta", NULL, NULL);
    says("pl", 9, 13, "kwadrans po", "dziewiątej", NULL);
    says("pl", 10, 25, "dwadzieścia", "pięć po", "dziesiątej");
    says("pl", 1, 30, "pierwsza", "trzydzieści", NULL);
    says("pl", 11, 47, "za kwadrans", "dwunasta", NULL);
    says("pl", 13, 53, "za pięć druga", NULL, NULL);
    says("ru", 15, 0, "ровно три", NULL, NULL);
    says("ru", 13, 0, "ровно час", NULL, NULL);
    says("ru", 15, 5, "пять минут", "четвёртого", NULL);
    says("ru", 15, 15, "четверть", "четвёртого", NULL);
    says("ru", 12, 10, "десять минут", "первого", NULL);
    says("ru", 23, 25, "двадцать пять", "минут", "двенадцатого");
    says("ru", 0, 30, "двенадцать", "тридцать", NULL);
    says("ru", 1, 30, "час тридцать", NULL, NULL);
    says("ru", 15, 45, "без четверти", "четыре", NULL);
    says("ru", 12, 55, "без пяти час", NULL, NULL);
    says("en", 14, 5, "five past two", NULL, NULL);
    says("en", 7, 35, "twenty-five to", "eight", NULL);
    says("en", 0, 0, "twelve o'clock", NULL, NULL);
    says("en", 18, 30, "half past six", NULL, NULL);
    says("en", 11, 45, "quarter to", "twelve", NULL);
    says("en", 16, 20, "twenty past four", NULL, NULL);
    says("de", 1, 0, "ein uhr", NULL, NULL);
    says("de", 1, 5, "fünf nach eins", NULL, NULL);
    says("de", 0, 25, "fünf vor halb", "eins", NULL);
    says("de", 12, 30, "halb eins", NULL, NULL);
    says("de", 13, 35, "fünf nach halb", "zwei", NULL);
    says("de", 1, 58, "zwei uhr", NULL, NULL);
    /* No language falls back to English. */
    says("xx", 14, 5, "five past two", NULL, NULL);
    TEST_END();
}
