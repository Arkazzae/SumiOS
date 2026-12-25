/* A clock with four screens: the time in other cities, a timer, a stopwatch and Pomodoro, blocks of
 * work with breaks between them. Tab goes from one to the next, and so do Left and Right. Only
 * before a Pomodoro starts they set the length of its blocks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sumios.h"
#include "text.h"

enum { WORLD, TIMER, STOPWATCH, POMODORO, SCREENS };
enum { SET, RUNNING, PAUSED, DONE };

enum {
    VERSION = 1,
    CITIES_MAX = 12,
    NAME_MAX = 31,  /* Bytes of the name of a timer. */
    DIGITS_MAX = 6, /* Of a timer: hours, minutes and seconds. */
    SEARCH_MAX = 31,
    RELATIVE = 48, /* Bytes of "5 h 45 min ahead". */
    BAND = 45,
    STEPS = 16 * 240, /* Of the border of a running timer. */
    NAME_WIDTH = 130, /* Of a city, left of its time. */
    LEFT = 12,
    RIGHT = 228,
    BLOCKS = 8, /* Of a Pomodoro: work, break, work and so on. The last is the long break. */
    PLAN_TOP = 121, /* The strip with all of them. */
};

/* Colours, as 0xRRGGBB. */
enum {
    ORANGE = 0xFF6A1A,
    EMBER = 0x1A1210,
    SOFT = 0xFF8A4A, /* Small text on the dark side of the timer. */
    RED = 0xFF5A43, /* Work, */
    MAROON = 0x240A06,
    GREEN = 0x86DB6A, /* and breaks. */
    FOREST = 0x0C2408,
    BLUE = 0x4C82FF,
    NAVY = 0x0A1640,
};

#define SECOND  1000000LL
#define MINUTE  (60 * SECOND)
#define RINGING (60 * SECOND)
#define TONES   (2 * SECOND)   /* Three tones start this often, */
#define TONE    (250 * 1000LL) /* this far apart. */

typedef struct {
    uint8_t version;
    uint8_t screen;
    uint8_t visited; /* One bit for each screen somebody has seen. Until then a hint leads there. */
    uint8_t count;
    uint8_t cities[CITIES_MAX]; /* The first is where you are. */
    uint8_t timer;              /* SET, RUNNING or PAUSED. */
    char name[NAME_MAX + 1];
    int32_t total;    /* Seconds the timer was set to, also when it is set again. */
    int64_t end;      /* When it rings, as `now`. */
    int64_t left;     /* While it is paused. */
    uint8_t running;  /* The stopwatch. */
    int64_t start;    /* When the running stopwatch was at zero. */
    int64_t elapsed;  /* What the stopped one shows. */
    int64_t lap;      /* What it showed at the last lap, */
    int64_t lap_time; /* and how long that lap took. */
    uint16_t laps;
    int64_t closed; /* `now` when the app closed, */
    int64_t wall;   /* and the seconds since 1970 then, 0 if not known. */
} saved_t;

/* Saved on its own, so that the rest stays as it was before there was a Pomodoro. */
typedef struct {
    uint8_t version;
    uint8_t work;  /* Minutes of a block of work. */
    uint8_t step;  /* Of BLOCKS. */
    uint8_t state; /* SET, RUNNING or PAUSED. One that waits for its start is PAUSED and whole. */
    char name[NAME_MAX + 1];
    int64_t end;  /* When the block ends, as `now`. */
    int64_t left; /* Of the block while it is paused. */
    int64_t over; /* When the plan that runs is over, in seconds since 1970, 0 if not known. */
} pomodoro_t;

typedef struct {
    saved_t s;
    pomodoro_t p;
    char typed[DIGITS_MAX + NAME_MAX + 1]; /* For a new timer, digits and letters as they came. */
    int64_t rang, tone;                    /* When the timer ended, and the next tone. */
    int64_t chime; /* The next tone after a block, */
    int chimes;    /* and how many are left. */
    bool spent;    /* The key that is down has done its work. Repeats do nothing. */
    int selected;                          /* The band Enter changes, -1 for none. */
    int top;                               /* The first band on the screen. */
    bool editing;
    bool asking, yes; /* The question before the selected city goes, and Remove chosen in it. */
    char search[SEARCH_MAX + 1];
    /* What is on the screen. */
    bool full;
    int border, size;
    char big[16], small[8], ends[24];
    int big_x0, big_x1;
    int32_t minute;
} state_t;

static int min(int a, int b)
{
    return a < b ? a : b;
}

static int max(int a, int b)
{
    return a > b ? a : b;
}

static uint16_t rgb(uint32_t hex)
{
    return gfx_rgb(hex >> 16 & 255, hex >> 8 & 255, hex & 255);
}

/* --- Time --- */

static int64_t ceil_div(int64_t a, int64_t b)
{
    return (a + b - 1) / b;
}

/* 75 is 1:15, 3600 is 1:00:00. */
static void duration(char out[16], int64_t seconds)
{
    int h = (int)(seconds / 3600), m = (int)(seconds / 60 % 60), s = (int)(seconds % 60);
    if (h)
        snprintf(out, 16, "%d:%02d:%02d", h % 1000, m, s);
    else
        snprintf(out, 16, "%d:%02d", m, s);
}

/* Days since 1970 of a date, the month from 1. Counted from 1 March, so that the leap day comes
 * last. */
static int32_t days(int year, int month, int day)
{
    int y = year - (month <= 2), era = y / 400, of_era = y - era * 400;
    int of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    return era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year - 719468;
}

static int ahead(int city, int32_t utc)
{
    return os_city_offset(city, (int64_t)utc * 60);
}

/* Minutes since 1970 in UTC, and the time zone of the device. */
static bool utc_now(int32_t *utc, int *zone, int *second)
{
    os_time_t t;
    if (!os_time(&t))
        return false;
    *utc = days(t.year, t.month, t.day) * 1440 + t.hour * 60 + t.minute - t.zone;
    *zone = t.zone;
    *second = t.second;
    return true;
}

static int64_t wall_seconds(void)
{
    int32_t utc;
    int zone, second;
    return utc_now(&utc, &zone, &second) ? (int64_t)utc * 60 + second : 0;
}

/* --- Timer --- */

static int64_t remaining(const state_t *c, int64_t now)
{
    switch (c->s.timer) {
    case RUNNING:
        return c->s.end > now ? c->s.end - now : 0;
    case PAUSED:
        return c->s.left;
    case DONE:
        return 0;
    default:
        return c->s.total * SECOND;
    }
}

/* The digits typed for a new timer, and the seconds they mean: 130 is 1:30. */
static int typed_seconds(const state_t *c, char digits[DIGITS_MAX + 1])
{
    int n = 0;
    for (const char *t = c->typed; *t; t++) {
        if (*t >= '0' && *t <= '9')
            digits[n++] = *t;
    }
    digits[n] = 0;
    long v = strtol(digits, NULL, 10);
    return (int)(v / 10000 * 3600 + v / 100 % 100 * 60 + v % 100);
}

static void typed_name(const state_t *c, char name[NAME_MAX + 1])
{
    int n = 0;
    for (const char *t = c->typed; *t; t++) {
        if (*t < '0' || *t > '9')
            name[n++] = *t;
    }
    while (n && name[n - 1] == ' ')
        n--;
    name[n] = 0;
}

static void pause_timer(state_t *c, int64_t now)
{
    c->s.left = remaining(c, now);
    c->s.timer = PAUSED;
}

static void start_timer(state_t *c, int64_t now)
{
    char digits[DIGITS_MAX + 1];
    int seconds = typed_seconds(c, digits);
    if (!digits[0])
        seconds = c->s.total;
    if (!seconds)
        return;
    if (c->typed[0])
        typed_name(c, c->s.name);
    c->s.total = seconds;
    c->typed[0] = 0;
    c->s.end = now + c->s.total * SECOND;
    c->s.timer = RUNNING;
}

static void type_timer(state_t *c, const os_key_t *key)
{
    char text[3], digits[DIGITS_MAX + 1], name[NAME_MAX + 1];
    size_t n = os_key_text(key, text), length = strlen(c->typed);
    typed_seconds(c, digits);
    typed_name(c, name);
    if (*text >= '0' && *text <= '9') {
        if (strlen(digits) < DIGITS_MAX && (digits[0] || *text != '0'))
            c->typed[length++] = *text;
    } else if (strlen(name) + n <= NAME_MAX && (*text != ' ' || length > strlen(digits))) {
        memcpy(c->typed + length, text, n);
        length += n;
    }
    c->typed[length] = 0;
}

static void erase_last(char *text)
{
    size_t n = strlen(text);
    while (n && (text[n - 1] & 0xC0) == 0x80)
        n--;
    text[n ? n - 1 : 0] = 0;
}

static bool timer_key(state_t *c, const os_key_t *key, int64_t now)
{
    switch (c->s.timer) {
    case RUNNING:
        if (key->code != OS_KEY_ENTER)
            return false;
        pause_timer(c, now);
        return true;
    case PAUSED:
        if (key->code == OS_KEY_ENTER) {
            c->s.end = now + c->s.left;
            c->s.timer = RUNNING;
        } else if (key->code == OS_KEY_BACKSPACE) {
            c->s.timer = SET;
        }
        return key->code == OS_KEY_ENTER || key->code == OS_KEY_BACKSPACE;
    }
    switch (key->code) {
    case OS_KEY_ENTER:
        start_timer(c, now);
        return true;
    case OS_KEY_BACKSPACE:
        erase_last(c->typed);
        return true;
    case OS_KEY_ESC:
        if (!c->typed[0])
            return false;
        c->typed[0] = 0;
        return true;
    default: {
        char text[3];
        if (!os_key_text(key, text))
            return false;
        type_timer(c, key);
        return true;
    }
    }
}

/* --- Pomodoro --- */

/* Four times work and a break of a fifth of it, but the last break is three times as long. */
static int minutes(const pomodoro_t *p, int step)
{
    return !(step % 2) ? p->work : step == BLOCKS - 1 ? p->work * 3 / 5 : p->work / 5;
}

static int64_t block(const pomodoro_t *p)
{
    return minutes(p, p->step) * MINUTE;
}

static int64_t block_left(const pomodoro_t *p, int64_t now)
{
    if (p->state == RUNNING)
        return p->end > now ? p->end - now : 0;
    return p->state == PAUSED ? p->left : block(p);
}

static bool waiting(const pomodoro_t *p)
{
    return p->state == PAUSED && p->left == block(p);
}

/* To the next block, which runs from `from` or waits for Enter. After the last one the plan is
 * where it was before the first. */
static void next_block(pomodoro_t *p, int64_t from, bool run)
{
    if (++p->step == BLOCKS) {
        p->step = 0;
        p->state = SET;
        return;
    }
    p->left = block(p);
    p->end = from + p->left;
    p->state = run ? RUNNING : PAUSED;
}

/* When the whole plan would be over if it went on now. */
static int64_t plan_over(const pomodoro_t *p, int64_t now)
{
    int64_t left = block_left(p, now), wall = wall_seconds();
    for (int i = p->step + 1; i < BLOCKS; i++)
        left += minutes(p, i) * MINUTE;
    return wall ? wall + left / SECOND : 0;
}

static void pause_pomodoro(pomodoro_t *p, int64_t now)
{
    p->left = block_left(p, now);
    p->state = PAUSED;
}

static const char *block_name(const pomodoro_t *p)
{
    if (!(p->step % 2))
        return p->name[0] ? p->name : text_in(os_language(), TEXT_FOCUS);
    return text_in(os_language(), p->step == BLOCKS - 1 ? TEXT_LONG_BREAK : TEXT_BREAK);
}

/* Which of the four blocks of work, or how long the break is. */
static const char *block_line(const pomodoro_t *p, char out[24])
{
    char length[16];
    if (!(p->step % 2))
        return text_block(os_language(), out, 24, p->step / 2 + 1, BLOCKS / 2);
    duration(length, minutes(p, p->step) * 60);
    return text_total(os_language(), out, 24, length);
}

static void name_pomodoro(pomodoro_t *p, const os_key_t *key)
{
    char text[3];
    size_t n = os_key_text(key, text), length = strlen(p->name);
    if (length + n > NAME_MAX || (*text == ' ' && !length))
        return;
    memcpy(p->name + length, text, n);
    p->name[length + n] = 0;
}

static bool pomodoro_key(state_t *c, const os_key_t *key, int64_t now)
{
    pomodoro_t *p = &c->p;
    if (key->kind == OS_PRESS)
        c->spent = false;
    if (c->spent)
        return true;
    switch (key->code) {
    case OS_KEY_LEFT:
    case OS_KEY_RIGHT:
        p->work = (uint8_t)(key->code == OS_KEY_LEFT ? max(p->work - 5, 15) : min(p->work + 5, 50));
        return true;
    case OS_KEY_ENTER:
        if (p->state == RUNNING) {
            pause_pomodoro(p, now);
        } else {
            p->end = now + block_left(p, now);
            p->state = RUNNING;
        }
        c->spent = true;
        return true;
    case OS_KEY_BACKSPACE:
        if (p->state == SET) {
            erase_last(p->name);
        } else if (p->state == PAUSED) {
            p->state = SET;
            p->step = 0;
            c->spent = true;
        }
        return p->state != RUNNING;
    case ' ':
        if (p->state == SET)
            break;
        next_block(p, now, p->state == RUNNING);
        c->spent = true;
        return true;
    }
    char text[3];
    if (p->state != SET || !os_key_text(key, text))
        return false;
    name_pomodoro(p, key);
    return true;
}

/* An app has one card, and the system can ring only for that one while the clock is closed. So
 * either the timer runs or the Pomodoro, never both. */
static void post_card(const state_t *c)
{
    char total[16], line[24];
    const pomodoro_t *p = &c->p;
    if (p->state == RUNNING) {
        text_t next = p->step == BLOCKS - 1 ? TEXT_PLAN_DONE
                      : p->step % 2         ? TEXT_BACK_TO_WORK
                                            : TEXT_BREAK_TIME;
        os_card(&(os_card_t){block_name(p), block_line(p, line), NULL,
                             rgb(p->step % 2 ? GREEN : RED), p->end - block(p), p->end,
                             text_in(os_language(), next)});
        return;
    }
    if (c->s.timer != RUNNING) {
        os_card(NULL);
        return;
    }
    duration(total, c->s.total);
    text_total(os_language(), line, sizeof line, total);
    os_card(&(os_card_t){c->s.name[0] ? c->s.name : text_in(os_language(), TEXT_TIMER), line, NULL,
                         rgb(ORANGE), c->s.end - c->s.total * SECOND, c->s.end,
                         text_in(os_language(), TEXT_TIME_UP)});
}

/* --- Stopwatch --- */

static int64_t elapsed(const state_t *c, int64_t now)
{
    return c->s.running ? now - c->s.start : c->s.elapsed;
}

static bool stopwatch_key(state_t *c, const os_key_t *key, int64_t now)
{
    saved_t *s = &c->s;
    int64_t e = elapsed(c, now);
    if (key->code == OS_KEY_ENTER) {
        s->running = !s->running;
        s->start = now - e;
        s->elapsed = e;
    } else if (key->code == ' ' && s->running) {
        s->lap_time = e - s->lap;
        s->lap = e;
        s->laps++;
    } else if (key->code == OS_KEY_BACKSPACE && !s->running) {
        s->elapsed = s->lap = s->lap_time = 0;
        s->laps = 0;
    } else {
        return false;
    }
    return true;
}

/* --- World --- */

static int bands(const state_t *c)
{
    return c->s.count + (c->editing && c->selected == c->s.count);
}

/* Scrolls so that the selected band is on the screen and the screen is full where it can be. */
static void show_selected(state_t *c)
{
    if (c->selected >= 0 && c->selected < c->top)
        c->top = c->selected;
    if (c->selected > c->top + 2)
        c->top = c->selected - 2;
    c->top = min(c->top, max(bands(c) - 3, 0));
}

/* The city the search finds. Where you are can only be a city with the time of the device. */
static int found(const state_t *c, int32_t utc, int zone)
{
    if (!c->search[0])
        return -1;
    int city = os_city_find(c->search, 0);
    while (c->selected == 0 && city >= 0 && ahead(city, utc) != zone)
        city = os_city_find(c->search, city + 1);
    return city;
}

static bool world_key(state_t *c, const os_key_t *key)
{
    if (c->asking) {
        if (key->code == OS_KEY_LEFT || key->code == OS_KEY_RIGHT) {
            c->yes = key->code == OS_KEY_RIGHT;
            return true;
        }
        if (key->code == OS_KEY_ENTER && c->yes) {
            c->s.count--;
            memmove(c->s.cities + c->selected, c->s.cities + c->selected + 1,
                    (size_t)(c->s.count - c->selected));
            c->selected--;
            show_selected(c);
        }
        c->asking = false;
        return true;
    }
    int32_t utc;
    int zone, second;
    if (!utc_now(&utc, &zone, &second))
        return false;
    if (c->editing) {
        char text[3];
        size_t n = os_key_text(key, text), length = strlen(c->search);
        int city = found(c, utc, zone);
        if (key->code == OS_KEY_ENTER && city >= 0) {
            c->s.count += c->selected == c->s.count;
            c->s.cities[c->selected] = (uint8_t)city;
            c->editing = false;
        } else if (key->code == OS_KEY_ESC) {
            c->editing = false;
            c->selected = c->selected < c->s.count ? c->selected : -1;
            show_selected(c);
        } else if (key->code == OS_KEY_BACKSPACE) {
            erase_last(c->search);
        } else if (n && length + n <= SEARCH_MAX && key->code != OS_KEY_ENTER) {
            memcpy(c->search + length, text, n);
            c->search[length + n] = 0;
        }
        return true;
    }
    switch (key->code) {
    case OS_KEY_UP:
    case OS_KEY_DOWN:
        if (c->selected < 0)
            c->selected = key->code == OS_KEY_UP ? c->top + 2 : c->top;
        else
            c->selected += key->code == OS_KEY_UP ? -1 : 1;
        c->selected = c->selected < 0             ? 0
                      : c->selected >= c->s.count ? c->s.count - 1
                                                  : c->selected;
        show_selected(c);
        return true;
    case OS_KEY_ENTER:
        if (c->selected < 0 && c->s.count == CITIES_MAX)
            return true;
        c->selected = c->selected < 0 ? c->s.count : c->selected;
        c->editing = true;
        c->search[0] = 0;
        show_selected(c);
        return true;
    case OS_KEY_BACKSPACE:
        c->asking = c->selected > 0;
        c->yes = false;
        return true;
    case OS_KEY_ESC:
        if (c->selected < 0)
            return false;
        c->selected = -1;
        return true;
    default:
        return false;
    }
}

/* --- Opening and closing --- */

static bool valid(const saved_t *s, size_t size)
{
    if (size != sizeof *s || s->version != VERSION || s->screen >= SCREENS ||
        s->visited >= 1 << SCREENS ||
        !s->count || s->count > CITIES_MAX || s->timer > PAUSED || s->running > 1 ||
        !memchr(s->name, 0, sizeof s->name) || s->total < 0 ||
        s->total > 99 * 3600 + 99 * 60 + 99 || s->left < 0 || s->left > s->total * SECOND ||
        s->elapsed < 0 || s->lap < 0 || s->lap_time < 0)
        return false;
    for (int i = 0; i < s->count; i++) {
        if (!os_city_name(s->cities[i]))
            return false;
    }
    return true;
}

static bool valid_pomodoro(const pomodoro_t *p, size_t size)
{
    return size == sizeof *p && p->version == VERSION && p->work >= 15 && p->work <= 50 &&
           p->work % 5 == 0 && p->step < BLOCKS && p->state <= PAUSED &&
           (p->state != SET || !p->step) && memchr(p->name, 0, sizeof p->name) &&
           (p->state != PAUSED || (p->left >= 0 && p->left <= block(p)));
}

static void start_fresh(state_t *c)
{
    int32_t utc;
    int zone, second, home = 0;
    if (utc_now(&utc, &zone, &second)) {
        while (os_city_name(home) && ahead(home, utc) != zone)
            home++;
    }
    c->s = (saved_t){.count = 3};
    c->s.cities[0] = (uint8_t)(os_city_name(home) ? home : 0);
    /* Lookup also accepts English names. The system supplies localized display names. */
    c->s.cities[1] = (uint8_t)os_city_find("Tokyo", 0);
    c->s.cities[2] = (uint8_t)os_city_find("Chicago", 0);
}

/* Moments are saved as `now`, which starts again from zero when the device restarts. The clock of
 * the device says how much time really passed, when it knows. */
static void restarted(state_t *c, int64_t now)
{
    saved_t *s = &c->s;
    int64_t wall = wall_seconds(), passed = now - s->closed, shift = 0;
    bool lost = now < s->closed;
    if (wall && s->wall && s->closed) {
        int64_t real = (wall - s->wall) * SECOND;
        shift = llabs(real - passed) > 5 * SECOND ? passed - real : 0;
        lost = false;
    }
    if (s->timer == RUNNING) {
        s->end += shift;
        if (lost || s->end - now > s->total * SECOND || s->end <= now)
            s->timer = SET;
    }
    if (s->running) {
        s->start += shift;
        if (lost || s->start > now) {
            s->running = false;
            s->elapsed = s->closed > s->start ? s->closed - s->start : 0;
        }
    }
    pomodoro_t *p = &c->p;
    if (p->state == RUNNING && lost) {
        pause_pomodoro(p, s->closed);
        p->left = p->left < block(p) ? p->left : block(p);
    } else if (p->state == RUNNING) {
        p->end += shift;
        if (p->end - now > block(p))
            pause_pomodoro(p, p->end - block(p));
        else if (p->end <= now)
            next_block(p, now, false); /* The system has rung. This one waits. */
    }
}

static void set_typing(const state_t *c)
{
    os_typing(c->s.screen == TIMER || c->editing);
}

static void open(void *app, int64_t now)
{
    state_t *c = app;
    bool known = valid(&c->s, os_load("clock", &c->s, sizeof c->s));
    if (!known)
        start_fresh(c);
    if (!known || !valid_pomodoro(&c->p, os_load("pomodoro", &c->p, sizeof c->p)))
        c->p = (pomodoro_t){.work = 25};
    if (known)
        restarted(c, now);
    c->selected = -1;
    c->full = true;
    post_card(c);
    set_typing(c);
}

static void close(void *app)
{
    state_t *c = app;
    c->s.version = VERSION;
    c->s.timer = c->s.timer == DONE ? SET : c->s.timer;
    os_save("clock", &c->s, sizeof c->s);
    c->p.version = VERSION;
    os_save("pomodoro", &c->p, sizeof c->p);
}

/* close() has no `now`, so key() and draw() keep it. */
static void remember(state_t *c, int64_t now)
{
    c->s.closed = now;
    c->s.wall = wall_seconds();
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    state_t *c = app;
    remember(c, now);
    if (key->kind == OS_RELEASE || (c->asking && key->kind == OS_REPEAT))
        return true;
    if (c->s.timer == DONE) {
        c->s.timer = SET;
        c->full = true;
        return true;
    }
    int step = key->code == OS_KEY_TAB || key->code == OS_KEY_RIGHT ? 1
               : key->code == OS_KEY_LEFT                           ? SCREENS - 1
                                                                    : 0;
    if (c->s.screen == POMODORO && c->p.state == SET && key->code != OS_KEY_TAB)
        step = 0; /* Left and Right set the length of the blocks. */
    bool used;
    if (step && !c->editing && !c->asking) {
        c->s.screen = (uint8_t)((c->s.screen + step) % SCREENS);
        c->s.visited |= (uint8_t)(1 << c->s.screen);
        c->selected = -1;
        used = true;
    } else if (c->s.screen == WORLD) {
        used = world_key(c, key);
    } else if (c->s.screen == TIMER) {
        uint8_t was = c->s.timer;
        used = timer_key(c, key, now);
        if (c->s.timer == RUNNING && c->p.state == RUNNING)
            pause_pomodoro(&c->p, now);
        if (c->s.timer != was)
            post_card(c);
    } else if (c->s.screen == STOPWATCH) {
        used = stopwatch_key(c, key, now);
    } else {
        uint8_t was = c->p.state, step_was = c->p.step;
        used = pomodoro_key(c, key, now);
        if (c->p.state == RUNNING && c->s.timer == RUNNING)
            pause_timer(c, now);
        if (c->p.state != was || c->p.step != step_was) {
            c->p.over = plan_over(&c->p, now);
            post_card(c);
        }
    }
    c->full = true;
    set_typing(c);
    return used;
}

/* --- Drawing --- */

typedef struct {
    uint8_t top[3], middle[3], bottom[3];
    uint16_t split; /* Where the middle colour is, in 1/1800 of the band. 0 for two colours. */
    uint32_t ink, dim;
} sky_t;

enum { NIGHT, DAWN, DAY, DUSK };

static const sky_t SKIES[] = {
    [NIGHT] = {{0x05, 0x0A, 0x1C}, {0x05, 0x0A, 0x1C}, {0x10, 0x1A, 0x38}, 0, 0xFFFFFF, 0xAEB8D6},
    [DAWN] = {{0x1C, 0x25, 0x50}, {0x4A, 0x3C, 0x6E}, {0xB0, 0x62, 0x6A}, 990, 0xFFFFFF, 0xE4D4E8},
    [DAY] = {{0x9C, 0xC3, 0xE6}, {0x9C, 0xC3, 0xE6}, {0xC6, 0xDC, 0xEF}, 0, 0x0E2238, 0x2C4762},
    [DUSK] = {{0x2B, 0x2D, 0x63}, {0x8E, 0x4F, 0x72}, {0xE7, 0x90, 0x5F}, 990, 0xFFFFFF, 0xF6DDD2},
};

/* Which sky, by the minute of the day. Between two of them the colours mix. */
static const struct {
    int16_t minute;
    uint8_t sky;
} DAYLIGHT[] = {{0, NIGHT}, {300, NIGHT}, {390, DAWN},  {450, DAWN},   {540, DAY},
                {960, DAY}, {1050, DUSK}, {1110, DUSK}, {1200, NIGHT}, {1440, NIGHT}};

/* Stars in a band at night. Every other band has them the other way round. */
static const uint8_t STARS[][2] = {{98, 9}, {126, 16}, {112, 33}, {140, 36}, {84, 36}};

/* The steps of red, green and blue in RGB565. */
static const int LEVELS[3] = {31, 63, 31};

/* The 4 x 4 pattern that hides the steps of RGB565, in 1/16. */
static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

/* Colour of a sky at `t` in 1/1800 of the band, in 1/256 of a level. */
static int sky_at(const sky_t *sky, int t, int channel)
{
    int top = sky->top[channel] << 8, middle = sky->middle[channel] << 8;
    int bottom = sky->bottom[channel] << 8;
    if (t < sky->split)
        return top + (middle - top) * t / sky->split;
    return middle + (bottom - middle) * (t - sky->split) / (1800 - sky->split);
}

/* One band of sky, `mix` of the way from one sky to the next, in 1/256. */
static void sky(gfx_surface_t *s, int y0, const sky_t *from, const sky_t *to, int mix)
{
    for (int y = y0; y < y0 + BAND; y++) {
        int t = (2 * (y - y0) + 1) * 20, pixel[4] = {0, 0, 0, 0};
        for (int channel = 0; channel < 3; channel++) {
            int64_t c =
                (int64_t)sky_at(from, t, channel) * (256 - mix) + sky_at(to, t, channel) * mix;
            for (int x = 0; x < 4; x++) {
                int64_t level =
                    (c * LEVELS[channel] * 32 + (2 * BAYER[y & 3][x] + 1) * 255 * 65536) /
                    (255 * 65536 * 32);
                level = level > LEVELS[channel] ? LEVELS[channel] : level;
                pixel[x] = pixel[x] << (channel == 1 ? 6 : 5) | (int)level;
            }
        }
        uint16_t *row = (uint16_t *)s->pixels + y * GFX_W;
        for (int x = 0; x < GFX_W; x++)
            row[x] = (uint16_t)pixel[x & 3];
    }
}

static void text(gfx_surface_t *s, int x, int y, const char *line, os_font_t font,
                 gfx_align_t align, uint32_t colour)
{
    gfx_style_t style = {os_font(font), align, 0, {rgb(colour), 255}};
    gfx_text(s, x, y, line, strlen(line), &style);
}

static const char *relative(char out[RELATIVE], int difference)
{
    const char *language = os_language();
    int h = abs(difference) / 60, m = abs(difference) % 60;
    if (!difference)
        return text_in(language, TEXT_SAME_TIME);
    if (!m)
        return difference > 0 ? text_hours_ahead(language, out, RELATIVE, h)
                              : text_hours_behind(language, out, RELATIVE, h);
    if (!h)
        return difference > 0 ? text_minutes_ahead(language, out, RELATIVE, m)
                              : text_minutes_behind(language, out, RELATIVE, m);
    return difference > 0 ? text_both_ahead(language, out, RELATIVE, h, m)
                          : text_both_behind(language, out, RELATIVE, h, m);
}

/* The name being typed: what matches so far in full colour, the rest of the city dimmed. */
static void search_line(const state_t *c, gfx_surface_t *s, int y, int city, const sky_t *look)
{
    gfx_style_t style = {os_font(OS_FONT_17_BOLD), GFX_LEFT, 0, {rgb(look->ink), 255}};
    const char *name = city >= 0 ? os_city_name(city) : c->search, *rest = name;
    for (const char *t = c->search; gfx_utf8(&t, t + strlen(t));)
        gfx_utf8(&rest, rest + strlen(rest));
    int x = LEFT + gfx_text(s, LEFT, y + 21, name, (size_t)(rest - name), &style);
    gfx_rect(s, x, y + 8, 2, 17, style.ink);
    style.ink.value = rgb(look->dim);
    gfx_text_ellipsis(s, x + 3, y + 21, rest, strlen(rest), RIGHT - 90 - x, &style);
    if (!c->search[0]) {
        const char *hint = text_in(os_language(), TEXT_TYPE_CITY);
        gfx_text(s, x + 3, y + 21, hint, strlen(hint), &style);
    }
}

/* Keep and Remove under the question, the chosen one on a pill in the colour of the words. Returns
 * where the pills end. */
static int choices(gfx_surface_t *s, int y, bool yes, const sky_t *look)
{
    const char *const two[] = {text_in(os_language(), TEXT_KEEP),
                               text_in(os_language(), TEXT_REMOVE)};
    uint32_t sky = (uint32_t)look->top[0] << 16 | look->top[1] << 8 | look->top[2];
    int x = LEFT;
    for (int i = 0; i < 2; i++) {
        int w = gfx_text_width(os_font(OS_FONT_12_BOLD), two[i], strlen(two[i]), 0);
        if (i == yes)
            gfx_round(
                s, &(gfx_round_t){GFX_FX(x), GFX_FX(y - 11), GFX_FX(w + 12), GFX_FX(14), GFX_FX(5)},
                (gfx_ink_t){rgb(look->ink), 255});
        text(s, x + 6, y, two[i], OS_FONT_12_BOLD, GFX_LEFT, i == yes ? sky : look->dim);
        x += w + 16;
    }
    return x - 4;
}

static void band(const state_t *c, gfx_surface_t *s, int index, int y, int32_t utc, int zone)
{
    bool editing = c->editing && index == c->selected;
    bool asking = c->asking && index == c->selected;
    int city = editing ? found(c, utc, zone) : c->s.cities[index];
    int offset = city >= 0 ? ahead(city, utc) : zone;
    int minute = ((utc + (index ? offset : zone)) % 1440 + 1440) % 1440;
    int k = 1;
    while (DAYLIGHT[k].minute <= minute)
        k++;
    int mix =
        (minute - DAYLIGHT[k - 1].minute) * 256 / (DAYLIGHT[k].minute - DAYLIGHT[k - 1].minute);
    const sky_t *from = &SKIES[DAYLIGHT[k - 1].sky], *to = &SKIES[DAYLIGHT[k].sky];
    const sky_t *look = mix < 128 ? from : to;
    sky(s, y, from, to, mix);

    char line[RELATIVE];
    const char *caption = "";
    if (editing && city < 0 && c->search[0])
        caption = text_in(os_language(),
                          os_city_find(c->search, 0) < 0 ? TEXT_UNKNOWN_CITY : TEXT_WRONG_ZONE);
    else if (!asking && city >= 0)
        caption =
            index == 0 && !editing
                ? text_in(os_language(), c->s.visited & 1 << TIMER ? TEXT_HERE : TEXT_TAB_TIMER)
                : relative(line, offset - zone);
    gfx_style_t style = {os_font(OS_FONT_17_BOLD), GFX_LEFT, 0, {rgb(look->ink), 255}};
    char question[96];
    const char *name = editing ? "" : os_city_name(city);
    if (asking) {
        text_remove_city(os_language(), question, sizeof question, name);
        name = question;
    }
    int room = asking ? RIGHT - LEFT : NAME_WIDTH;
    int words = max(gfx_text_width(style.font, name, strlen(name), 0),
                    gfx_text_width(os_font(OS_FONT_12), caption, strlen(caption), 0));
    words = editing ? RIGHT - 90 : min(words, room);
    if (asking)
        words = max(words, choices(s, y + 36, c->yes, look) - LEFT);

    /* Stars, where they do not touch the words. */
    int night = (from == &SKIES[NIGHT]) * (256 - mix) + (to == &SKIES[NIGHT]) * mix;
    for (int i = 0; night && i < 5; i++) {
        int x = index % 2 ? STARS[i][0] : 224 - STARS[i][0];
        if (x > LEFT + words + 4)
            gfx_circle(s, GFX_FX(x), GFX_FX(y + STARS[i][1]), GFX_FX(1),
                       (gfx_ink_t){gfx_rgb(0xDD, 0xE4, 0xFF), (uint8_t)(night * 230 / 256)});
    }

    if (editing)
        search_line(c, s, y, city, look);
    else
        gfx_text_ellipsis(s, LEFT, y + 21, name, strlen(name), room, &style);
    text(s, LEFT, y + 36, caption, OS_FONT_12, GFX_LEFT, look->dim);
    if (city >= 0 && !asking) {
        snprintf(line, sizeof line, "%02d:%02d", minute / 60, minute % 60);
        gfx_number_style_t big = {GFX_FX(30), GFX_RIGHT, true, style.ink};
        gfx_number(s, GFX_FX(RIGHT), GFX_FX(y + 33), line, &big);
    }
    if (index == c->selected)
        gfx_rect(s, 0, y, 3, BAND, style.ink);
}

static int64_t draw_world(state_t *c, gfx_surface_t *s, int64_t now)
{
    int32_t utc;
    int zone, second;
    if (!utc_now(&utc, &zone, &second)) {
        if (c->full || c->minute != -1) {
            gfx_clear(s, rgb(0x101A38));
            text(s, GFX_W / 2, 72, text_in(os_language(), TEXT_SET_TIME), OS_FONT_15_BOLD,
                 GFX_CENTER, 0xFFFFFF);
        }
        c->minute = -1;
        return now + SECOND;
    }
    if (c->full || utc != c->minute) {
        int shown = bands(c) - c->top < 3 ? bands(c) - c->top : 3;
        for (int i = 0; i < shown; i++)
            band(c, s, c->top + i, i * BAND, utc, zone);
        if (shown < 3) {
            gfx_rect(s, 0, shown * BAND, GFX_W, GFX_ROWS, (gfx_ink_t){0, 255});
            if (c->selected < 0)
                text(s, LEFT, shown * BAND + 26, text_in(os_language(), TEXT_ADD_CITY), OS_FONT_12,
                     GFX_LEFT, 0x999999);
        }
        uint16_t *pixels = s->pixels;
        memcpy(pixels + GFX_H * GFX_W, pixels + (GFX_H - 1) * GFX_W, GFX_W * sizeof *pixels);
        s->dirty_x0 = 0;
        s->dirty_x1 = GFX_W;
        c->minute = utc;
    }
    return now + (60 - second) * SECOND;
}

/* --- Drawing the timer --- */

/* The timer or a block of a Pomodoro. The lit part of the screen is the time that is left. */
typedef struct {
    char typed[NAME_MAX + 1], total[24], big[16], ends[24];
    os_font_t right_font, hint_font;
    const char *name, *right, *hint;
    uint16_t lit, dark, soft; /* `soft` is for small text on the dark part. */
    int border;               /* Where the lit part ends, in 1/16 px. */
    int size, line;           /* Of the number, and its baseline, */
    int hint_line, bottom;    /* that of the hint, and the row below the two parts. */
    const pomodoro_t *plan;   /* Drawn from there on, or NULL. */
} timer_view_t;

/* As on a microwave oven: 5 is 0:05, 1000 is 10:00. */
static void microwave(char out[16], const char *digits)
{
    char all[DIGITS_MAX + 1] = "000";
    size_t n = strlen(digits), k = 0;
    strcpy(all + (n < 3 ? 3 - n : 0), digits);
    n = strlen(all);
    for (size_t i = 0; i < n; i++) {
        if (i && (n - i == 2 || n - i == 4))
            out[k++] = ':';
        out[k++] = all[i];
    }
    out[k] = 0;
}

static const text_t HINTS[] = {
    [SET] = TEXT_START,
    [RUNNING] = TEXT_PAUSE,
    [PAUSED] = TEXT_RESUME,
    [DONE] = TEXT_SILENCE,
};

static int border_at(int64_t left, int64_t length)
{
    return length ? (int)ceil_div(STEPS * left, length) : 0;
}

static void timer_view(const state_t *c, int64_t now, timer_view_t *v)
{
    *v = (timer_view_t){.lit = rgb(ORANGE), .dark = rgb(EMBER), .soft = rgb(SOFT), .line = 97,
                        .hint_line = 125, .bottom = GFX_ROWS, .hint_font = OS_FONT_12_BOLD};
    char digits[DIGITS_MAX + 1], total[16];
    int64_t left = remaining(c, now), length = c->s.total * SECOND;
    typed_seconds(c, digits);
    v->name = c->s.name;
    if (c->s.timer == SET && c->typed[0]) {
        typed_name(c, v->typed);
        v->name = v->typed;
    }
    if (!v->name[0])
        v->name = text_in(os_language(), TEXT_TIMER);
    if (c->s.timer == SET && digits[0])
        microwave(v->big, digits);
    else
        duration(v->big, ceil_div(left, SECOND));
    v->border = c->s.timer == SET ? STEPS : border_at(left, length);
    duration(total, c->s.total);
    v->right = text_total(os_language(), v->total, sizeof v->total, total);
    v->right_font = c->s.timer == SET ? OS_FONT_12_BOLD : OS_FONT_15_BOLD;
    if (c->s.timer == SET)
        v->right = c->s.visited & 1 << STOPWATCH ? "" : text_in(os_language(), TEXT_TAB_STOPWATCH);
    if (c->s.timer == DONE)
        v->right = text_in(os_language(), TEXT_TIME_UP);
    v->hint = text_in(os_language(), HINTS[c->s.timer]);
    if (c->s.timer == SET && !c->s.total && !digits[0])
        v->hint = text_in(os_language(), TEXT_TYPE_TIMER);
    if (c->s.timer == DONE && !c->tone)
        v->hint = "";
    v->size = 80;
    while (v->size > 48 && gfx_number_width(v->big, GFX_FX(v->size), true) > GFX_FX(RIGHT - LEFT))
        v->size -= 16;
}

static int text_width(os_font_t font, const char *line)
{
    return gfx_text_width(os_font(font), line, strlen(line), 0);
}

static void pomodoro_view(const state_t *c, int64_t now, timer_view_t *v)
{
    const pomodoro_t *p = &c->p;
    const char *language = os_language();
    bool work = !(p->step % 2);
    *v = (timer_view_t){.lit = rgb(work ? RED : GREEN), .dark = rgb(work ? MAROON : FOREST),
                        .size = 84, .line = 91, .hint_line = 113, .bottom = PLAN_TOP, .plan = p,
                        .right_font = OS_FONT_14_BOLD, .hint_font = OS_FONT_14_BOLD};
    if (p->state == PAUSED && !waiting(p))
        v->lit = gfx_mix565(v->dark, v->lit, 189);
    v->soft = v->lit;
    v->name = block_name(p);
    v->right = block_line(p, v->total);
    if (p->state == SET)
        v->right = text_blocks(language, v->total, sizeof v->total, p->work, p->work / 5);
    int64_t left = block_left(p, now);
    duration(v->big, ceil_div(left, SECOND));
    v->border = border_at(left, block(p));
    v->hint = text_in(language, waiting(p) ? TEXT_START_OR_SKIP : HINTS[p->state]);
    if (text_width(v->hint_font, v->hint) > RIGHT - LEFT)
        v->hint_font = OS_FONT_12_BOLD;
    int64_t over = p->state == RUNNING ? p->over : plan_over(p, now);
    if (over) {
        int minute = (int)((over / 60 + os_zone_offset(over)) % 1440);
        char time[8];
        snprintf(time, sizeof time, "%02d:%02d", minute / 60 % 24, minute % 60);
        text_ends(language, v->ends, sizeof v->ends, time);
    }
    if (text_width(v->hint_font, v->hint) + 12 + text_width(OS_FONT_14, v->ends) > RIGHT - LEFT)
        v->ends[0] = 0;
}

/* Where a block starts in the strip and how wide it is, true to scale. */
static int plan_block(const pomodoro_t *p, int step, int *width)
{
    const int room = GFX_W - LEFT - 2 * (BLOCKS - 1);
    int sum = 0, before = 0;
    for (int i = 0; i < BLOCKS; i++) {
        before += i < step ? minutes(p, i) : 0;
        sum += minutes(p, i);
    }
    int x = before * room / sum;
    *width = (before + minutes(p, step)) * room / sum - x;
    return LEFT / 2 + 2 * step + x;
}

/* What is over is dim, and the block that runs empties from the left. */
static void plan(gfx_surface_t *s, const timer_view_t *v)
{
    gfx_rect(s, 0, PLAN_TOP, GFX_W, GFX_ROWS - PLAN_TOP, (gfx_ink_t){rgb(MAROON), 255});
    for (int i = 0; i < BLOCKS; i++) {
        int width, x = plan_block(v->plan, i, &width), step = v->plan->step;
        int left = i < step ? 0 : i > step ? width : width * v->border / STEPS;
        gfx_ink_t ink = {rgb(i % 2 ? GREEN : RED), 77};
        gfx_rect(s, x, PLAN_TOP + 4, width - left, 6, ink);
        ink.alpha = 255;
        gfx_rect(s, x + width - left, PLAN_TOP + 4, left, 6, ink);
    }
}

/* The part of the screen from x0 to x1, on the lit side or on the dark one. */
static void timer_side(gfx_surface_t *s, const timer_view_t *v, int x0, int x1, bool lit)
{
    if (x0 >= x1)
        return;
    gfx_surface_clip(s, &(gfx_rect_t){(int16_t)x0, 0, (int16_t)(x1 - x0), GFX_ROWS});
    gfx_clear(s, lit ? v->lit : v->dark);
    uint16_t ink = lit ? v->dark : v->lit, quiet = lit ? v->dark : v->soft;
    gfx_style_t style = {os_font(v->right_font), GFX_RIGHT, 0, {quiet, 255}};
    int right = gfx_text(s, RIGHT, 22, v->right, strlen(v->right), &style);
    style = (gfx_style_t){os_font(OS_FONT_17_BOLD), GFX_LEFT, 0, {ink, 255}};
    gfx_text_ellipsis(s, LEFT, 22, v->name, strlen(v->name),
                      RIGHT - LEFT - (right ? right + 12 : 0), &style);
    gfx_number_style_t big = {GFX_FX(v->size), GFX_CENTER, true, {ink, 255}};
    gfx_number(s, GFX_FX(GFX_W / 2), GFX_FX(v->line), v->big, &big);
    style = (gfx_style_t){os_font(v->hint_font), GFX_LEFT, 0, {quiet, 255}};
    gfx_text(s, LEFT, v->hint_line, v->hint, strlen(v->hint), &style);
    style = (gfx_style_t){os_font(OS_FONT_14), GFX_RIGHT, 0, {quiet, 255}};
    gfx_text(s, RIGHT, v->hint_line, v->ends, strlen(v->ends), &style);
    if (v->plan)
        plan(s, v);
}

/* The column the border runs through: the dark side mixed with what it would be on the lit side,
 * where the two colours are the other way round. */
static void border_column(gfx_surface_t *s, const timer_view_t *v, int x, int part)
{
    for (int y = 0; y < v->bottom; y++) {
        uint16_t *p = (uint16_t *)s->pixels + y * GFX_W + x, other = 0;
        for (int shift = 0; shift < 16; shift += shift ? 6 : 5) {
            int mask = shift == 5 ? 63 : 31;
            int c = (v->lit >> shift & mask) + (v->dark >> shift & mask) - (*p >> shift & mask);
            other |= (uint16_t)((c < 0 ? 0 : c > mask ? mask : c) << shift);
        }
        *p = gfx_mix565(*p, other, (uint8_t)(part * 255 / 16));
    }
}

/* Draws what has changed since the last picture. */
static void draw_view(state_t *c, gfx_surface_t *s, const timer_view_t *v)
{
    int half = (int)(gfx_number_width(v->big, GFX_FX(v->size), true) >> 9) + 3;
    int edge = v->border / 16, part = v->border % 16, x0 = 0, x1 = GFX_W;
    if (!c->full && v->size == c->size) {
        x0 = v->border < c->border ? edge : GFX_W;
        x1 = v->border < c->border ? c->border / 16 + 1 : 0;
        if (strcmp(v->big, c->big)) {
            x0 = min(x0, min(GFX_W / 2 - half, c->big_x0));
            x1 = max(x1, max(GFX_W / 2 + half, c->big_x1));
        }
    }
    x1 = min(x1, GFX_W);
    timer_side(s, v, x0, min(x1, edge), true);
    timer_side(s, v, max(x0, edge), x1, false);
    gfx_surface_clip(s, NULL);
    if (part && edge >= x0 && edge < x1)
        border_column(s, v, edge, part);
    c->border = v->border;
    c->size = v->size;
    strcpy(c->big, v->big);
    c->big_x0 = GFX_W / 2 - half;
    c->big_x1 = GFX_W / 2 + half;
}

/* The next moment at which the number or the border changes. */
static int64_t next_change(int64_t end, int64_t length, int border, int64_t now)
{
    int64_t second = end - (ceil_div(end - now, SECOND) - 1) * SECOND;
    int64_t step = end - (border - 1) * length / STEPS;
    return second < step ? second : step;
}

static int64_t draw_timer(state_t *c, gfx_surface_t *s, int64_t now)
{
    timer_view_t v;
    timer_view(c, now, &v);
    draw_view(c, s, &v);
    return c->s.timer == RUNNING ? next_change(c->s.end, c->s.total * SECOND, v.border, now)
                                 : OS_NEVER;
}

static int64_t draw_pomodoro(state_t *c, gfx_surface_t *s, int64_t now)
{
    timer_view_t v;
    pomodoro_view(c, now, &v);
    /* A block of the strip loses a pixel only about twice a minute, so then all is drawn again. */
    int width;
    plan_block(&c->p, c->p.step, &width);
    if (strcmp(v.ends, c->ends) || width * v.border / STEPS != width * c->border / STEPS)
        c->full = true;
    draw_view(c, s, &v);
    strcpy(c->ends, v.ends);
    if (c->p.state == RUNNING)
        return next_change(c->p.end, block(&c->p), v.border, now);
    os_time_t t;
    return v.ends[0] && os_time(&t) ? now + (60 - t.second) * SECOND : OS_NEVER;
}

/* --- Drawing the stopwatch --- */

static void lap_text(char out[24], int64_t time)
{
    char whole[16];
    duration(whole, time / SECOND);
    snprintf(out, 24, "%s.%02d", whole, (int)(time / 10000 % 100));
}

static int64_t draw_stopwatch(state_t *c, gfx_surface_t *s, int64_t now)
{
    const uint16_t blue = rgb(BLUE), ink = rgb(NAVY);
    int64_t e = elapsed(c, now);
    char big[16], small[8];
    duration(big, e / SECOND);
    snprintf(small, sizeof small, ".%02d", (int)(e / 10000 % 100));
    int size = 72, w, rest;
    for (;; size -= 16) {
        w = (int)(gfx_number_width(big, GFX_FX(size), true) >> 8);
        rest = (int)(gfx_number_width(small, GFX_FX(size / 2), true) >> 8);
        if (w + rest <= RIGHT - LEFT || size == 40)
            break;
    }
    int x = (GFX_W - w - rest) / 2, top = 97 - size * 3 / 4 - 2;
    gfx_number_style_t style = {GFX_FX(size), GFX_LEFT, true, {ink, 255}};
    if (c->full || size != c->size || x != c->big_x0) {
        gfx_clear(s, blue);
        char line[40], lap[24];
        text(s, LEFT, 22, text_in(os_language(), TEXT_STOPWATCH), OS_FONT_17_BOLD, GFX_LEFT, NAVY);
        lap_text(lap, c->s.lap_time);
        text_lap(os_language(), line, sizeof line, c->s.laps, lap);
        if (c->s.laps)
            text(s, RIGHT, 22, line, OS_FONT_15_BOLD, GFX_RIGHT, NAVY);
        else if (!e && !(c->s.visited & 1 << POMODORO))
            text(s, RIGHT, 22, text_in(os_language(), TEXT_TAB_POMODORO), OS_FONT_12_BOLD,
                 GFX_RIGHT, NAVY);
        const char *hint = c->s.running ? text_in(os_language(), TEXT_TAKE_LAP)
                           : e          ? text_in(os_language(), TEXT_RESET)
                                        : text_in(os_language(), TEXT_START);
        text(s, LEFT, 125, hint, OS_FONT_12_BOLD, GFX_LEFT, NAVY);
        c->big[0] = c->small[0] = 0;
    }
    if (strcmp(big, c->big)) {
        gfx_rect(s, x - 2, top, w + 4, 101 - top, (gfx_ink_t){blue, 255});
        gfx_number(s, GFX_FX(x), GFX_FX(97), big, &style);
    }
    if (strcmp(small, c->small)) {
        gfx_rect(s, x + w - 1, top, rest + 3, 101 - top, (gfx_ink_t){blue, 255});
        style.size = GFX_FX(size / 2);
        gfx_number(s, GFX_FX(x + w), GFX_FX(97), small, &style);
    }
    strcpy(c->big, big);
    strcpy(c->small, small);
    c->size = size;
    c->big_x0 = x;
    return c->s.running ? now + 10000 - e % 10000 : OS_NEVER;
}

/* What has just ended comes to the front, whatever was going on. */
static void bring(state_t *c, int screen)
{
    c->s.screen = (uint8_t)screen;
    c->asking = c->editing = false;
    c->selected = -1;
    c->full = true;
    set_typing(c);
    post_card(c);
}

/* Three tones when a block ends, higher for work than for a break, and the next one runs. */
static void ring_block(state_t *c, int64_t now)
{
    pomodoro_t *p = &c->p;
    if (p->state == RUNNING && now >= p->end) {
        bool late = now - p->end >= SECOND;
        next_block(p, late ? now : p->end, true);
        if (late)
            p->over = plan_over(p, now);
        c->chimes = 3;
        c->chime = now;
        bring(c, POMODORO);
    }
    if (!c->chimes || now < c->chime)
        return;
    os_tone(p->step % 2 ? 1320 : 1760, 120);
    c->chime = now + TONE;
    c->chimes--;
}

/* Three short tones every two seconds, for a minute. */
static void ring(state_t *c, int64_t now)
{
    if (c->s.timer == RUNNING && now >= c->s.end) {
        c->s.timer = DONE;
        c->rang = c->tone = c->s.end;
        bring(c, TIMER);
    }
    if (c->s.timer != DONE || !c->tone || now < c->tone)
        return;
    if (now >= c->rang + RINGING) {
        c->tone = 0;
        c->full = true;
        return;
    }
    os_tone(1760, 120);
    while (c->tone <= now) {
        int64_t in = (c->tone - c->rang) % TONES;
        c->tone += in < 2 * TONE ? TONE : TONES - in;
    }
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    state_t *c = app;
    remember(c, now);
    ring(c, now);
    ring_block(c, now);
    int64_t next = c->s.screen == WORLD       ? draw_world(c, s, now)
                   : c->s.screen == TIMER     ? draw_timer(c, s, now)
                   : c->s.screen == STOPWATCH ? draw_stopwatch(c, s, now)
                                              : draw_pomodoro(c, s, now);
    c->full = false;
    if (c->s.timer == RUNNING && c->s.end < next)
        next = c->s.end;
    if (c->s.timer == DONE && c->tone && c->tone < next)
        next = c->tone;
    if (c->p.state == RUNNING && c->p.end < next)
        next = c->p.end;
    if (c->chimes && c->chime < next)
        next = c->chime;
    return next;
}

const os_app_t app_clock = {SUMIOS_API, sizeof(state_t), open, close, key, draw};
