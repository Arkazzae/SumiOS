/* The time in words for the Words look of home, from the patterns in text/: one for every five
 * minutes and the names of the hours in the forms a language needs. */
#pragma once

enum { WORDS_LINES = 3, WORDS_LINE = 64, WORDS_WIDTH = 220 };

/* The time to the nearest five minutes, broken between words into lines that each fit
 * WORDS_WIDTH px of gfx_font_words_29. Returns how many lines, at most WORDS_LINES; a word wider
 * than a line has one of its own. `hour` is 0 to 23. */
int words(const char *language, int hour, int minute, char lines[WORDS_LINES][WORDS_LINE]);
