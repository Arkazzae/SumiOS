/* The looks of quiet home: the clock when nothing is running.
 *
 * Every look shows the notice of ui_home_t without covering anything: Classic and Words under the
 * clock, Big above the name of the day, Day in place of the hours under the bars, Hands under
 * the date, Week and Cities in place of the date in the status bar. Words with three lines puts
 * it in place of the time. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum { UI_CLASSIC, UI_BIG, UI_DAY, UI_WEEK, UI_CITIES, UI_HANDS, UI_WORDS } ui_look_t;

typedef struct {
    const char *name;
    uint8_t hour, minute; /* 0 to 23. */
} ui_city_t;

/* Texts come in the language of the device. Fields a look does not use may stay empty. */
typedef struct {
    ui_look_t look;
    uint8_t hour, minute;  /* 0 to 23 always. Big, Day, Cities and Hands. */
    bool twelve;           /* Hours from 1 to 12. */
    const char *day;       /* Big and Hands: Thursday. */
    const char *day_month; /* Big, Week and Hands: 17 December. */

    /* Week: the days from the first of the week. `rest` has bit i set for a grey day. */
    const char *letters[7];
    uint8_t dates[7];
    uint8_t today, rest;

    const char *here;        /* Cities: the name of this place. */
    const ui_city_t *cities; /* Cities: three, from left to right. */

    const char *words[3]; /* Words: up to three lines, NULL after the last. */
} ui_face_t;
