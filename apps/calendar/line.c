/* The line a new event is typed in, such as "wt 18:30 basen" or "Dec 22 6pm dinner". Words come
 * from one table in Polish, English and Russian, whatever the language of the device, and the
 * patterns they form from a second one. What no pattern takes is the title. Each part of an event
 * is taken from its first mention only, so "Basen 18" on a line that already has a time keeps the
 * 18.
 *
 * A number alone, as in "kupić 2 bilety", is an hour only where people write one: at the start or
 * the end of the line, next to a day, a date, a length or a repeat, or after "o", "at", "od" or
 * "from". Anywhere else it stays in the title. The Russian "в", "с" and "к" stand before more than
 * hours, as in "в 5 кабинете", so after them the word behind the number decides. */
#include <string.h>

#include "calendar.h"
#include "gfx/text.h"

enum { TOKENS_MAX = 64, FOLD = 14, WAITING_MAX = 8 };
enum { NUMBER, WORD, MARK };
enum {
    WEEKDAY = 1,
    OFFSET,
    MONTH,
    MONTH_FIRST,
    UNIT,
    EVERY,
    IN,
    FILLER,
    TO,
    AMPM,
    REPEAT,
    /* Only in Russian. */
    WEEKDAY_SHORT, /* "вт", also after "по". */
    WEEKDAYS,      /* "вторникам" */
    ON_EACH,       /* "по" */
    HOUR,          /* A unit, and in "в 3 часа" a part of the time. */
    DAYTIME,       /* A unit, and in "в 2 дня" the afternoon. */
    YEAR,          /* A unit, and the end of "5 мая 2027 года". */
    HALF_HOUR,
    PART_OF_DAY,
    ONCE_IN,     /* "раз", as in "раз в неделю". */
    ENDING,      /* "го", as in "5-го мая". */
    COUNTED,     /* The number before it is no hour: "в 5 кабинете", "с 3 друзьями". */
    PREPOSITION, /* May follow an hour. */
};
enum { MINUTES = 1, HOURS, DAYS, WEEKS, MONTHS, YEARS };
/* What a FILLER says about a number after it: nothing, that it is an hour, that it may be one, or
 * that it may be a length. */
enum { ANY, AN_HOUR, CLOCK, LASTING };
enum { MORNING, EVENING, NIGHT };

typedef struct {
    const char *word;
    uint8_t kind;
    uint8_t value;
} word_t;

/* Written without Polish marks, with е for ё, and in lower case, as typed words are compared. */
static const word_t words[] = {
    {"pn", WEEKDAY, 0},
    {"pon", WEEKDAY, 0},
    {"poniedzialek", WEEKDAY, 0},
    {"mon", WEEKDAY, 0},
    {"monday", WEEKDAY, 0},
    {"wt", WEEKDAY, 1},
    {"wtorek", WEEKDAY, 1},
    {"tue", WEEKDAY, 1},
    {"tues", WEEKDAY, 1},
    {"tuesday", WEEKDAY, 1},
    {"sr", WEEKDAY, 2},
    {"sroda", WEEKDAY, 2},
    {"srode", WEEKDAY, 2},
    {"wed", WEEKDAY, 2},
    {"wednesday", WEEKDAY, 2},
    {"cz", WEEKDAY, 3},
    {"czw", WEEKDAY, 3},
    {"czwartek", WEEKDAY, 3},
    {"thu", WEEKDAY, 3},
    {"thur", WEEKDAY, 3},
    {"thurs", WEEKDAY, 3},
    {"thursday", WEEKDAY, 3},
    {"pt", WEEKDAY, 4},
    {"piatek", WEEKDAY, 4},
    {"fri", WEEKDAY, 4},
    {"friday", WEEKDAY, 4},
    {"so", WEEKDAY, 5},
    {"sb", WEEKDAY, 5},
    {"sob", WEEKDAY, 5},
    {"sobota", WEEKDAY, 5},
    {"sobote", WEEKDAY, 5},
    {"sat", WEEKDAY, 5},
    {"saturday", WEEKDAY, 5},
    {"nd", WEEKDAY, 6},
    {"ndz", WEEKDAY, 6},
    {"niedz", WEEKDAY, 6},
    {"niedziela", WEEKDAY, 6},
    {"niedziele", WEEKDAY, 6},
    {"sun", WEEKDAY, 6},
    {"sunday", WEEKDAY, 6},
    {"dzis", OFFSET, 0},
    {"dzisiaj", OFFSET, 0},
    {"today", OFFSET, 0},
    {"tonight", OFFSET, 0},
    {"jutro", OFFSET, 1},
    {"tomorrow", OFFSET, 1},
    {"tmrw", OFFSET, 1},
    {"pojutrze", OFFSET, 2},
    {"sty", MONTH, 1},
    {"stycznia", MONTH, 1},
    {"styczen", MONTH, 1},
    {"lut", MONTH, 2},
    {"lutego", MONTH, 2},
    {"luty", MONTH, 2},
    {"marca", MONTH, 3},
    {"marzec", MONTH, 3},
    {"kwi", MONTH, 4},
    {"kwietnia", MONTH, 4},
    {"kwiecien", MONTH, 4},
    {"maja", MONTH, 5},
    {"cze", MONTH, 6},
    {"czerwca", MONTH, 6},
    {"czerwiec", MONTH, 6},
    {"lip", MONTH, 7},
    {"lipca", MONTH, 7},
    {"lipiec", MONTH, 7},
    {"sie", MONTH, 8},
    {"sierpnia", MONTH, 8},
    {"sierpien", MONTH, 8},
    {"wrz", MONTH, 9},
    {"wrzesnia", MONTH, 9},
    {"wrzesien", MONTH, 9},
    {"paz", MONTH, 10},
    {"pazdziernika", MONTH, 10},
    {"pazdziernik", MONTH, 10},
    {"lis", MONTH, 11},
    {"listopada", MONTH, 11},
    {"listopad", MONTH, 11},
    {"gru", MONTH, 12},
    {"grudnia", MONTH, 12},
    {"grudzien", MONTH, 12},
    {"jan", MONTH_FIRST, 1},
    {"january", MONTH_FIRST, 1},
    {"feb", MONTH_FIRST, 2},
    {"february", MONTH_FIRST, 2},
    {"mar", MONTH_FIRST, 3},
    {"march", MONTH_FIRST, 3},
    {"apr", MONTH_FIRST, 4},
    {"april", MONTH_FIRST, 4},
    {"maj", MONTH_FIRST, 5},
    {"may", MONTH_FIRST, 5},
    {"jun", MONTH_FIRST, 6},
    {"june", MONTH_FIRST, 6},
    {"jul", MONTH_FIRST, 7},
    {"july", MONTH_FIRST, 7},
    {"aug", MONTH_FIRST, 8},
    {"august", MONTH_FIRST, 8},
    {"sep", MONTH_FIRST, 9},
    {"sept", MONTH_FIRST, 9},
    {"september", MONTH_FIRST, 9},
    {"oct", MONTH_FIRST, 10},
    {"october", MONTH_FIRST, 10},
    {"nov", MONTH_FIRST, 11},
    {"november", MONTH_FIRST, 11},
    {"dec", MONTH_FIRST, 12},
    {"december", MONTH_FIRST, 12},
    {"min", UNIT, MINUTES},
    {"mins", UNIT, MINUTES},
    {"minut", UNIT, MINUTES},
    {"minuty", UNIT, MINUTES},
    {"minute", UNIT, MINUTES},
    {"minutes", UNIT, MINUTES},
    {"h", UNIT, HOURS},
    {"hr", UNIT, HOURS},
    {"hrs", UNIT, HOURS},
    {"hour", UNIT, HOURS},
    {"hours", UNIT, HOURS},
    {"godz", UNIT, HOURS},
    {"godzina", UNIT, HOURS},
    {"godzine", UNIT, HOURS},
    {"godziny", UNIT, HOURS},
    {"godzin", UNIT, HOURS},
    {"dzien", UNIT, DAYS},
    {"dni", UNIT, DAYS},
    {"day", UNIT, DAYS},
    {"days", UNIT, DAYS},
    {"tydzien", UNIT, WEEKS},
    {"tygodnie", UNIT, WEEKS},
    {"tygodni", UNIT, WEEKS},
    {"tyg", UNIT, WEEKS},
    {"week", UNIT, WEEKS},
    {"weeks", UNIT, WEEKS},
    {"miesiac", UNIT, MONTHS},
    {"miesiace", UNIT, MONTHS},
    {"miesiecy", UNIT, MONTHS},
    {"month", UNIT, MONTHS},
    {"months", UNIT, MONTHS},
    {"rok", UNIT, YEARS},
    {"roku", UNIT, YEARS},
    {"lata", UNIT, YEARS},
    {"lat", UNIT, YEARS},
    {"year", UNIT, YEARS},
    {"years", UNIT, YEARS},
    {"co", EVERY, 0},
    {"every", EVERY, 0},
    {"each", EVERY, 0},
    {"kazdy", EVERY, 0},
    {"kazda", EVERY, 0},
    {"kazdego", EVERY, 0},
    {"za", IN, 0},
    {"in", IN, 0},
    {"o", FILLER, AN_HOUR},
    {"at", FILLER, AN_HOUR},
    {"od", FILLER, AN_HOUR},
    {"from", FILLER, AN_HOUR},
    {"w", FILLER, ANY},
    {"we", FILLER, ANY},
    {"on", FILLER, ANY},
    {"next", FILLER, ANY},
    {"do", TO, 0},
    {"to", TO, 0},
    {"until", TO, 0},
    {"till", TO, 0},
    {"am", AMPM, 0},
    {"pm", AMPM, 12},
    {"codziennie", REPEAT, DAILY},
    {"daily", REPEAT, DAILY},
    {"weekly", REPEAT, WEEKLY},
    {"monthly", REPEAT, MONTHLY},
    {"yearly", REPEAT, YEARLY},
    {"annually", REPEAT, YEARLY},
    {"пн", WEEKDAY_SHORT, 0},
    {"понедельник", WEEKDAY, 0},
    {"понедельникам", WEEKDAYS, 0},
    {"вт", WEEKDAY_SHORT, 1},
    {"вторник", WEEKDAY, 1},
    {"вторникам", WEEKDAYS, 1},
    {"ср", WEEKDAY_SHORT, 2},
    {"среда", WEEKDAY, 2},
    {"среду", WEEKDAY, 2},
    {"средам", WEEKDAYS, 2},
    {"чт", WEEKDAY_SHORT, 3},
    {"четверг", WEEKDAY, 3},
    {"четвергам", WEEKDAYS, 3},
    {"пт", WEEKDAY_SHORT, 4},
    {"пятница", WEEKDAY, 4},
    {"пятницу", WEEKDAY, 4},
    {"пятницам", WEEKDAYS, 4},
    {"сб", WEEKDAY_SHORT, 5},
    {"суббота", WEEKDAY, 5},
    {"субботу", WEEKDAY, 5},
    {"субботам", WEEKDAYS, 5},
    {"вс", WEEKDAY_SHORT, 6},
    {"воскресенье", WEEKDAY, 6},
    {"воскресеньям", WEEKDAYS, 6},
    {"сегодня", OFFSET, 0},
    {"завтра", OFFSET, 1},
    {"послезавтра", OFFSET, 2},
    {"янв", MONTH, 1},
    {"январь", MONTH, 1},
    {"января", MONTH, 1},
    {"фев", MONTH, 2},
    {"февр", MONTH, 2},
    {"февраль", MONTH, 2},
    {"февраля", MONTH, 2},
    {"мар", MONTH, 3},
    {"март", MONTH, 3},
    {"марта", MONTH, 3},
    {"апр", MONTH, 4},
    {"апрель", MONTH, 4},
    {"апреля", MONTH, 4},
    {"май", MONTH, 5},
    {"мая", MONTH, 5},
    {"июн", MONTH, 6},
    {"июнь", MONTH, 6},
    {"июня", MONTH, 6},
    {"июл", MONTH, 7},
    {"июль", MONTH, 7},
    {"июля", MONTH, 7},
    {"авг", MONTH, 8},
    {"август", MONTH, 8},
    {"августа", MONTH, 8},
    {"сен", MONTH, 9},
    {"сент", MONTH, 9},
    {"сентябрь", MONTH, 9},
    {"сентября", MONTH, 9},
    {"окт", MONTH, 10},
    {"октябрь", MONTH, 10},
    {"октября", MONTH, 10},
    {"ноя", MONTH, 11},
    {"нояб", MONTH, 11},
    {"ноябрь", MONTH, 11},
    {"ноября", MONTH, 11},
    {"дек", MONTH, 12},
    {"декабрь", MONTH, 12},
    {"декабря", MONTH, 12},
    {"мин", UNIT, MINUTES},
    {"минута", UNIT, MINUTES},
    {"минуту", UNIT, MINUTES},
    {"минуты", UNIT, MINUTES},
    {"минут", UNIT, MINUTES},
    {"ч", HOUR, HOURS},
    {"час", HOUR, HOURS},
    {"часа", HOUR, HOURS},
    {"часов", HOUR, HOURS},
    {"день", UNIT, DAYS},
    {"дней", UNIT, DAYS},
    {"дня", DAYTIME, DAYS},
    {"неделя", UNIT, WEEKS},
    {"неделю", UNIT, WEEKS},
    {"недели", UNIT, WEEKS},
    {"недель", UNIT, WEEKS},
    {"месяц", UNIT, MONTHS},
    {"месяца", UNIT, MONTHS},
    {"месяцев", UNIT, MONTHS},
    {"год", UNIT, YEARS},
    {"лет", UNIT, YEARS},
    {"г", YEAR, YEARS},
    {"года", YEAR, YEARS},
    {"полчаса", HALF_HOUR, 0},
    {"каждый", EVERY, 0},
    {"каждую", EVERY, 0},
    {"каждое", EVERY, 0},
    {"каждые", EVERY, 0},
    {"через", IN, 0},
    {"раз", ONCE_IN, 0},
    {"в", FILLER, CLOCK},
    {"с", FILLER, CLOCK},
    {"к", FILLER, CLOCK},
    {"во", FILLER, ANY},
    {"на", FILLER, LASTING},
    {"по", ON_EACH, 0},
    {"до", TO, 0},
    {"утра", PART_OF_DAY, MORNING},
    {"вечера", PART_OF_DAY, EVENING},
    {"ночи", PART_OF_DAY, NIGHT},
    {"го", ENDING, 0},
    {"е", ENDING, 0},
    {"й", ENDING, 0},
    {"ый", ENDING, 0},
    {"ой", ENDING, 0},
    {"м", ENDING, 0},
    {"ом", ENDING, 0},
    {"я", ENDING, 0},
    {"ю", ENDING, 0},
    {"ежедневно", REPEAT, DAILY},
    {"еженедельно", REPEAT, WEEKLY},
    {"ежемесячно", REPEAT, MONTHLY},
    {"ежегодно", REPEAT, YEARLY},
    {"аудитории", COUNTED, 0},
    {"вагоне", COUNTED, 0},
    {"доме", COUNTED, 0},
    {"зале", COUNTED, 0},
    {"кабинете", COUNTED, 0},
    {"классе", COUNTED, 0},
    {"корпусе", COUNTED, 0},
    {"номере", COUNTED, 0},
    {"офисе", COUNTED, 0},
    {"подъезде", COUNTED, 0},
    {"школе", COUNTED, 0},
    {"этаже", COUNTED, 0},
    {"раза", COUNTED, 0},
    {"у", PREPOSITION, 0},
    {"от", PREPOSITION, 0},
    {"из", PREPOSITION, 0},
    {"за", PREPOSITION, 0},
    {"под", PREPOSITION, 0},
    {"над", PREPOSITION, 0},
    {"при", PREPOSITION, 0},
    {"для", PREPOSITION, 0},
    {"без", PREPOSITION, 0},
    {"около", PREPOSITION, 0},
    {"перед", PREPOSITION, 0},
    {"после", PREPOSITION, 0},
    {"о", PREPOSITION, 0},
    {"об", PREPOSITION, 0},
};

/* Patterns, tried in this order at every word. A letter stands for a kind of word:
 *   n number   y year      : . / , - marks, - also "do" and "to"   o 22nd and the like
 *   M month    E month that may come first, as in English          W weekday   D today, tomorrow
 *   u unit     e every     i in      r daily and the like          T a time such as 18, 6:30pm
 *   In Russian: v "в"   f "на"   p "по"   z "раз"   S вторникам   s вт   h half an hour
 *   g the end of 5-го         a the word for a year after its number
 * ? makes the letter before it optional. : . / o and g are written without a space before them,
 * and so is whatever follows : . and /. */
enum {
    EVERY_N,
    EVERY_ONE,
    ONCE_IN_N,
    ONCE_IN_ONE,
    EVERY_DAY,
    EVERY_SHORT,
    REPEATS,
    IN_N,
    IN_ONE,
    IN_HALF,
    DATE,
    DAY_MONTH,
    ENDING_YEAR,
    ENDING_MONTH,
    MONTH_DAY,
    LENGTH,
    FRACTION,
    FOR_N,
    FOR_FRACTION,
    FOR_ONE,
    FOR_HALF,
    RANGE,
    TIME,
    DAY_WORD,
    WEEKDAY_WORD
};

static const struct {
    const char *form;
    uint8_t meaning;
} patterns[] = {
    {"enu", EVERY_N},          {"zvnu", ONCE_IN_N},     {"zvu", ONCE_IN_ONE},
    {"eu", EVERY_ONE},         {"eW", EVERY_DAY},       {"pS", EVERY_DAY},
    {"ps", EVERY_SHORT},       {"r", REPEATS},          {"inu", IN_N},
    {"iu", IN_ONE},            {"ih", IN_HALF},         {"n,nu", FRACTION},
    {"n.nu", FRACTION},        {"fn,nu", FOR_FRACTION}, {"fn.nu", FOR_FRACTION},
    {"n.n.ya.?", DATE},        {"n.n.?y?", DATE},       {"n/n/?y?", DATE},
    {"nMya.?", ENDING_YEAR},   {"no?My?", DAY_MONTH},   {"n-?gMya.?", ENDING_MONTH},
    {"n-?gMy?", ENDING_MONTH}, {"Eno?,?y?", MONTH_DAY}, {"nu", LENGTH},
    {"fnu", FOR_N},            {"fu", FOR_ONE},         {"fh", FOR_HALF},
    {"T-T", RANGE},            {"T", TIME},             {"D", DAY_WORD},
    {"W", WEEKDAY_WORD},
};

typedef struct {
    uint8_t kind, start, end;
    bool space, used;
    uint8_t digits;
    int32_t number;
    uint8_t word, value; /* Kind and value from the table, 0 when it is not there. */
    char mark;
} token_t;

typedef struct {
    token_t tokens[TOKENS_MAX];
    int count;
    int16_t values[8]; /* What a pattern found, in the order of its letters. */
    int16_t times[2];
    bool clock[2];                /* The time came with am or pm. */
    bool led;                     /* The first time came after "в", "с" or "к". */
    uint8_t waiting[WAITING_MAX]; /* Numbers alone that may still be the hour. */
    int waiting_count;
    /* What the line says. */
    int date_kind, year, month, date, offset, weekday;
    int32_t ahead; /* Minutes from now, for "in 2 h". */
    int time, end, length, length_at, length_took;
    int freq, interval;
} parse_t;

enum { NONE, ON_DATE, IN_DAYS, ON_WEEKDAY, IN_MINUTES };

/* --- Words --- */

/* Lower case and without Polish marks, so that "Środa", "sroda" and "środa" are one word. In
 * Cyrillic without the dots of ё. */
static uint32_t fold(uint32_t c)
{
    static const char *const from = "ąćęłńóśźżĄĆĘŁŃÓŚŹŻ", *const to = "acelnoszzacelnoszz";
    if (c < 128)
        return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if (c == 0x401 || c == 0x451)
        return 0x435;
    if (c >= 0x410 && c <= 0x44F)
        return c < 0x430 ? c + 32 : c;
    const char *p = from, *end = from + strlen(from);
    for (int i = 0; p < end; i++)
        if (gfx_utf8(&p, end) == c)
            return (uint8_t)to[i];
    return '?';
}

/* Adds a folded letter, which has one or two bytes. */
static char *put(char *out, uint32_t c)
{
    if (c >= 128)
        *out++ = (char)(0xC0 | c >> 6);
    *out++ = (char)(c < 128 ? c : 0x80 | (c & 63));
    return out;
}

static bool letter(uint32_t c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= 0xC0 && c != 0xD7 && c != 0xF7 && (c < 0x2000 || c > 0x206F));
}

static void look_up(token_t *t, const char *folded)
{
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        if (!strcmp(words[i].word, folded)) {
            t->word = words[i].kind;
            t->value = words[i].value;
            return;
        }
    }
}

static void split(parse_t *p, const char *text)
{
    const char *s = text, *end = text + strlen(text);
    bool space = true;
    p->count = 0;
    while (s < end && p->count < TOKENS_MAX) {
        const char *from = s;
        uint32_t c = gfx_utf8(&s, end);
        if (c == ' ' || c == '\t') {
            space = true;
            continue;
        }
        token_t *t = &p->tokens[p->count++];
        memset(t, 0, sizeof *t);
        t->start = (uint8_t)(from - text);
        t->space = space;
        space = false;
        if (p->count == TOKENS_MAX) {
            /* The last one takes the rest, so the title keeps it. */
            while (end > from && (end[-1] == ' ' || end[-1] == '\t'))
                end--;
            t->kind = WORD;
            t->end = (uint8_t)(end - text);
            break;
        }
        if (c >= '0' && c <= '9') {
            t->kind = NUMBER;
            t->number = (int32_t)(c - '0');
            t->digits = 1;
            for (; s < end && *s >= '0' && *s <= '9'; s++)
                if (t->digits++ < 6)
                    t->number = t->number * 10 + *s - '0';
        } else if (letter(c)) {
            char folded[2 * FOLD + 1], *out = put(folded, fold(c));
            int n = 1;
            for (const char *at = s; at < end; at = s) {
                uint32_t next = gfx_utf8(&s, end);
                if (!letter(next)) {
                    s = at;
                    break;
                }
                if (n < FOLD)
                    out = put(out, fold(next));
                n++;
            }
            *out = 0;
            t->kind = WORD;
            if (n <= FOLD)
                look_up(t, folded);
            if (!t->word && n > 3 && out - folded > 4 && !strcmp(out - 4, "ми"))
                t->word = COUNTED;
            if (n == 2 && strstr("st nd rd th", folded))
                t->mark = 'o';
        } else {
            t->kind = MARK;
            t->mark = c == 0x2013 || c == 0x2014 ? '-' : c < 128 ? (char)c : '?';
            t->word = t->mark == '-' ? TO : 0;
        }
        t->end = (uint8_t)(s - text);
    }
}

/* --- Patterns --- */

static bool loose_mark(const token_t *t)
{
    return t->kind == MARK && strchr(",-:./;", t->mark);
}

static bool unit(const token_t *t)
{
    return t->word == UNIT || t->word == HOUR || t->word == DAYTIME || t->word == YEAR;
}

/* "в", "с" or "к" stands at `at`. */
static bool clock_word(const parse_t *p, int at)
{
    return at >= 0 && p->tokens[at].word == FILLER && p->tokens[at].value == CLOCK;
}

/* The hour of 1 to 12 in a part of the day, or -1 when people do not say it so. */
static int hour_of(int hour, const token_t *part)
{
    if (hour < 1 || hour > 12)
        return -1;
    if (part->word == DAYTIME)
        return hour < 7 ? hour + 12 : hour > 9 ? hour : -1;
    if (part->value == EVENING)
        return hour > 2 && hour < 12 ? hour + 12 : -1;
    if (part->value == NIGHT)
        return hour == 12 ? 0 : hour < 6 ? hour : hour > 8 ? hour + 12 : -1;
    return hour < 12 ? hour : -1;
}

/* 18, 18:30, 18.30, 6pm, 6:30 pm. Its minute goes to p->times[which]. In Russian also "6 вечера"
 * and, after a word that leads to an hour, "3 часа 20 минут" and "3 часа дня". */
static int match_time(parse_t *p, int at, int which)
{
    const token_t *t = p->tokens;
    if (at >= p->count || t[at].kind != NUMBER || t[at].digits > 2)
        return 0;
    int hour = t[at].number, minute = 0, n = 1;
    if (at + 2 < p->count && t[at + 1].kind == MARK && strchr(":.", t[at + 1].mark) &&
        !t[at + 1].space && !t[at + 2].space && t[at + 2].kind == NUMBER && t[at + 2].digits == 2) {
        minute = t[at + 2].number;
        n = 3;
    }
    /* Not in "5 раз", "5-й" or "5й". */
    if (at + 1 < p->count && (t[at + 1].word == COUNTED || t[at + 1].word == ONCE_IN))
        return 0;
    int next = at + 1 < p->count && t[at + 1].word == TO ? at + 2 : at + 1;
    if (next < p->count && t[next].word == ENDING && !t[next].space && !t[at + 1].space)
        return 0;
    bool led = clock_word(p, at - 1) || (which == 1 && p->led);
    if (which == 0)
        p->led = led;
    if (led && n == 1 && at + 1 < p->count && t[at + 1].word == HOUR) {
        n = 2;
        if (at + 3 < p->count && t[at + 2].kind == NUMBER && t[at + 2].number < 60 &&
            t[at + 3].word == UNIT && t[at + 3].value == MINUTES) {
            minute = t[at + 2].number;
            n = 4;
        }
    }
    const token_t *part = at + n < p->count ? &t[at + n] : NULL;
    if (part && (part->word == PART_OF_DAY || part->word == DAYTIME) &&
        (led || (part->word == PART_OF_DAY && part->value != NIGHT)) && hour_of(hour, part) >= 0) {
        p->clock[which] = true;
        p->times[which] = (int16_t)(hour_of(hour, part) * 60 + minute);
        return n + 1;
    }
    if (part && unit(part))
        return 0;
    p->clock[which] = at + n < p->count && t[at + n].word == AMPM;
    if (p->clock[which]) {
        if (hour < 1 || hour > 12)
            return 0;
        hour = hour % 12 + t[at + n].value;
        n++;
    }
    if (hour > 23 || minute > 59)
        return 0;
    p->times[which] = (int16_t)(hour * 60 + minute);
    return n;
}

static bool fits(const token_t *t, char want)
{
    switch (want) {
    case 'n':
        return t->kind == NUMBER && t->digits <= 4;
    case 'y':
        return t->kind == NUMBER && t->digits == 4 && t->number >= 1900 && t->number <= 4000;
    case ':':
    case '.':
    case '/':
    case ',':
        return t->kind == MARK && t->mark == want;
    case '-':
        return t->word == TO;
    case 'o':
        return t->kind == WORD && t->mark == 'o';
    case 'M':
        return t->word == MONTH || t->word == MONTH_FIRST;
    case 'E':
        return t->word == MONTH_FIRST;
    case 'W':
        return t->word == WEEKDAY || t->word == WEEKDAY_SHORT;
    case 'S':
        return t->word == WEEKDAYS;
    case 's':
        return t->word == WEEKDAY_SHORT;
    case 'D':
        return t->word == OFFSET;
    case 'u':
        return unit(t);
    case 'a':
        return t->word == YEAR;
    case 'h':
        return t->word == HALF_HOUR;
    case 'g':
        return t->word == ENDING;
    case 'f':
        return t->word == FILLER && t->value == LASTING;
    case 'v':
        return t->word == FILLER && t->value == CLOCK;
    case 'p':
        return t->word == ON_EACH;
    case 'z':
        return t->word == ONCE_IN;
    case 'e':
        return t->word == EVERY;
    case 'i':
        return t->word == IN;
    case 'r':
        return t->word == REPEAT;
    }
    return false;
}

/* How many tokens `form` takes at `at`, 0 when it does not fit. */
static int match(parse_t *p, const char *form, int at)
{
    int start = at, letters = 0, times = 0;
    bool glued = false;
    for (const char *f = form; *f; f++) {
        if (*f == '?')
            continue;
        bool optional = f[1] == '?', took = false;
        const token_t *t = &p->tokens[at];
        if (at < p->count && !(t->space && (glued || strchr(":./og", *f)))) {
            if (*f == 'T') {
                int n = match_time(p, at, times);
                took = n > 0;
                at += took ? n - 1 : 0;
                times += took;
            } else {
                took = fits(t, *f);
            }
        }
        if (!took && !optional)
            return 0;
        if (letters < 8)
            p->values[letters++] = (int16_t)(!took ? -1 : t->kind == NUMBER ? t->number : t->value);
        at += took;
        glued = took && strchr(":./", *f);
    }
    return at - start;
}

/* A date says more than a weekday before it, as in "pt 18.12". */
static bool on_date(parse_t *p, int date, int month, int year)
{
    if ((p->date_kind && p->date_kind != ON_WEEKDAY) || month < 1 || month > 12 || date < 1 ||
        date > cal_month_days(year > 0 ? year : 2000, month))
        return false;
    p->date_kind = ON_DATE;
    p->date = date;
    p->month = month;
    p->year = year;
    return true;
}

static bool repeat(parse_t *p, int unit, int n)
{
    static const uint8_t freqs[] = {ONCE, ONCE, ONCE, DAILY, WEEKLY, MONTHLY, YEARLY};
    if (p->freq || n < 1 || n > 255 || !freqs[unit])
        return false;
    p->freq = freqs[unit];
    p->interval = n;
    return true;
}

static bool ahead(parse_t *p, int n, int unit)
{
    if (p->date_kind || n < 0 || n > 999 || unit > WEEKS || (unit <= HOURS && p->time >= 0))
        return false;
    if (unit <= HOURS) {
        p->date_kind = IN_MINUTES;
        p->ahead = n * (unit == HOURS ? 60 : 1);
    } else {
        p->date_kind = IN_DAYS;
        p->offset = n * (unit == WEEKS ? 7 : 1);
    }
    return true;
}

static bool length(parse_t *p, int whole, int tenths, int unit)
{
    int minutes = unit == HOURS ? whole * 60 + tenths * 6 : unit == MINUTES ? whole : -1;
    if (p->length || minutes <= 0 || minutes > 24 * 60 || tenths > 9 || unit > HOURS)
        return false;
    p->length = minutes;
    return true;
}

static bool at_time(parse_t *p, int start, int end)
{
    if (p->time >= 0 || p->date_kind == IN_MINUTES)
        return false;
    /* 6-8pm: the first hour is in the afternoon too. */
    if (end >= 0 && p->clock[1] && !p->clock[0] && start < 12 * 60 && start + 12 * 60 <= end)
        start += 12 * 60;
    p->time = start;
    p->end = end;
    return true;
}

static bool apply(parse_t *p, int meaning)
{
    const int16_t *v = p->values;
    switch (meaning) {
    case EVERY_N:
        return repeat(p, v[2], v[1]);
    case EVERY_ONE:
        return repeat(p, v[1], 1);
    case ONCE_IN_N:
        return repeat(p, v[3], v[2]);
    case ONCE_IN_ONE:
        return repeat(p, v[2], 1);
    case EVERY_DAY:
    case EVERY_SHORT:
        /* In "с пн по пт" the day is known, and nothing repeats. */
        if (p->freq || (meaning == EVERY_SHORT && p->date_kind))
            return false;
        p->freq = WEEKLY;
        p->interval = 1;
        if (!p->date_kind) {
            p->date_kind = ON_WEEKDAY;
            p->weekday = v[1];
        }
        return true;
    case REPEATS:
        if (p->freq)
            return false;
        p->freq = v[0];
        p->interval = 1;
        return true;
    case IN_N:
        return ahead(p, v[1], v[2]);
    case IN_ONE:
        return ahead(p, 1, v[1]);
    case IN_HALF:
        return ahead(p, 30, MINUTES);
    case FRACTION:
        return length(p, v[0], v[2], v[3]);
    case DATE:
        return on_date(p, v[0], v[2], v[4]);
    case DAY_MONTH:
        return on_date(p, v[0], v[2], v[3]);
    case ENDING_YEAR:
        return on_date(p, v[0], v[1], v[2]);
    case ENDING_MONTH:
        return on_date(p, v[0], v[3], v[4]);
    case MONTH_DAY:
        return on_date(p, v[1], v[0], v[4]);
    case LENGTH:
        return length(p, v[0], 0, v[1]);
    case FOR_N:
        return length(p, v[1], 0, v[2]);
    case FOR_FRACTION:
        return length(p, v[1], v[3], v[4]);
    case FOR_ONE:
        return length(p, 1, 0, v[1]);
    case FOR_HALF:
        return length(p, 30, 0, MINUTES);
    case RANGE:
        return at_time(p, p->times[0], p->times[1]);
    case TIME:
        return at_time(p, p->times[0], -1);
    case DAY_WORD:
        if (p->date_kind)
            return false;
        p->date_kind = IN_DAYS;
        p->offset = v[0];
        return true;
    case WEEKDAY_WORD:
        if (p->date_kind)
            return false;
        p->date_kind = ON_WEEKDAY;
        p->weekday = v[0];
        return true;
    }
    return false;
}

/* The token next to `at` on the side `way`, past loose marks, or NULL at the end of the line. */
static const token_t *beside(const parse_t *p, int at, int way)
{
    for (at += way; at >= 0 && at < p->count; at += way)
        if (!loose_mark(&p->tokens[at]))
            return &p->tokens[at];
    return NULL;
}

/* A number alone is an hour at either end of the line, or next to what the grammar took. */
static bool hour_place(const parse_t *p, int at)
{
    const token_t *before = beside(p, at, -1), *after = beside(p, at, 1);
    return !before || !after || before->used || after->used;
}

/* Whether a number after "в", "с" or "к", which is at `at`, is an hour. Among
 * the words of the title it is one only before a word that often follows an hour. */
static bool clock_place(const parse_t *p, int at)
{
    const token_t *next = at + 2 < p->count ? &p->tokens[at + 2] : NULL;
    return !next || next->kind != WORD || next->word || hour_place(p, at);
}

static void wait_for_hour(parse_t *p, int at)
{
    for (int i = 0; i < p->waiting_count; i++)
        if (p->waiting[i] == at)
            return;
    if (p->waiting_count < WAITING_MAX)
        p->waiting[p->waiting_count++] = (uint8_t)at;
}

/* `led`: a word such as "o" or "at" comes just before. After "в" a number and a unit are a time,
 * not a length. */
static int try_patterns(parse_t *p, int at, bool led)
{
    for (size_t i = 0; at < p->count && i < sizeof patterns / sizeof *patterns; i++) {
        int n = match(p, patterns[i].form, at), meaning = patterns[i].meaning;
        if ((meaning == LENGTH || meaning == FRACTION) && clock_word(p, at - 1))
            continue;
        if (n == 1 && meaning == TIME && !led && !hour_place(p, at)) {
            wait_for_hour(p, at);
            continue;
        }
        if (!n || !apply(p, meaning))
            continue;
        if (meaning >= LENGTH && meaning <= FOR_HALF) {
            p->length_at = at;
            p->length_took = n;
        }
        return n;
    }
    return 0;
}

/* --- The result --- */

/* The first letter as a capital, for the Latin letters of Europe and Cyrillic. */
static void capital(char *s)
{
    const char *p = s, *end = s + strlen(s);
    uint32_t c = gfx_utf8(&p, end), up = c;
    if (c >= 'a' && c <= 'z')
        up = c - 32;
    else if (c >= 0xE0 && c <= 0xFE && c != 0xF7)
        up = c - 32;
    else if (((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) && c % 2)
        up = c - 1;
    else if (((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) && !(c % 2))
        up = c - 1;
    else if (c >= 0x430 && c <= 0x45F)
        up = c - (c < 0x450 ? 32 : 80);
    if (up == c)
        return;
    if (up < 0x80)
        s[0] = (char)up;
    else if (p - s == 2) {
        s[0] = (char)(0xC0 | up >> 6);
        s[1] = (char)(0x80 | (up & 63));
    }
}

static void title(const parse_t *p, const char *text, char *out, size_t room)
{
    int first = 0, last = p->count - 1;
    while (first <= last && (p->tokens[first].used || loose_mark(&p->tokens[first])))
        first++;
    while (last >= first && (p->tokens[last].used || loose_mark(&p->tokens[last])))
        last--;
    size_t n = 0;
    for (int i = first; i <= last; i++) {
        const token_t *t = &p->tokens[i];
        if (t->used)
            continue;
        bool space = n && (t->space || p->tokens[i - 1].used);
        size_t size = (size_t)(t->end - t->start);
        if (n + space + size + 1 > room)
            break;
        if (space)
            out[n++] = ' ';
        memcpy(out + n, text + t->start, size);
        n += size;
    }
    out[n] = 0;
    capital(out);
}

/* The day a date without a year means: not before today. */
static int32_t coming(int32_t today, int month, int date)
{
    int y, m, d;
    cal_date(today, &y, &m, &d);
    for (int i = 0; i < 9; i++, y++)
        if (date <= cal_month_days(y, month) && cal_day(y, month, date) >= today)
            return cal_day(y, month, date);
    return NO_DAY;
}

static void resolve(const parse_t *p, int32_t today, int minute, cal_line_t *out)
{
    out->minute = (int16_t)p->time;
    out->day = NO_DAY;
    bool known = today != NO_DAY;
    switch (p->date_kind) {
    case ON_DATE:
        if (p->year > 0)
            out->day = cal_day(p->year, p->month, p->date);
        else if (known)
            out->day = coming(today, p->month, p->date);
        break;
    case IN_DAYS:
        if (known)
            out->day = today + p->offset;
        break;
    case ON_WEEKDAY:
        if (known) {
            int days = (p->weekday - cal_weekday(today) + 7) % 7;
            if (!days && p->time >= 0 && p->time <= minute)
                days = 7;
            out->day = today + days;
        }
        break;
    case IN_MINUTES:
        if (known) {
            int32_t at = today * DAY + minute + p->ahead;
            out->day = at / DAY;
            out->minute = (int16_t)(at % DAY);
        }
        break;
    default:
        if (known)
            out->day = today + (p->time >= 0 && p->time <= minute);
    }
    out->needs_clock = out->day == NO_DAY;
    if (out->minute < 0)
        out->length = DAY;
    else if (p->end >= 0)
        out->length = (int16_t)((p->end - p->time + 2 * DAY - 1) % DAY + 1);
    else
        out->length = (int16_t)(p->length ? p->length : 60);
    out->says_length = out->minute >= 0 && (p->end >= 0 || p->length);
    out->freq = (uint8_t)p->freq;
    out->interval = (uint8_t)(p->freq ? p->interval : 1);
}

void cal_parse(const char *text, int32_t today, int minute, cal_line_t *out)
{
    parse_t p;
    memset(&p, 0, sizeof p);
    p.time = p.end = -1;
    split(&p, text);
    for (int at = 0; at < p.count;) {
        const token_t *t = &p.tokens[at];
        /* Nothing begins in the middle of something else, as the 11 of 31.11 does. */
        if (!t->space && !(t[-1].kind == MARK && !strchr(":./-", t[-1].mark))) {
            at++;
            continue;
        }
        int took = try_patterns(&p, at, false);
        if (!took && p.tokens[at].word == FILLER) {
            took = try_patterns(&p, at + 1,
                                p.tokens[at].value == AN_HOUR ||
                                    (p.tokens[at].value == CLOCK && clock_place(&p, at)));
            took += took > 0;
        }
        for (int i = 0; i < took; i++)
            p.tokens[at + i].used = true;
        at += took ? took : 1;
    }
    /* A number alone next to something taken later, as the 17 of "zebranie 17 wt". */
    for (int i = 0; i < p.waiting_count && p.time < 0; i++) {
        int at = p.waiting[i];
        if (!p.tokens[at].used && hour_place(&p, at) && match_time(&p, at, 0) == 1 &&
            at_time(&p, p.times[0], -1))
            p.tokens[at].used = true;
    }
    /* A length needs a time to start from. */
    if (p.length && p.time < 0 && p.date_kind != IN_MINUTES) {
        for (int i = 0; i < p.length_took; i++)
            p.tokens[p.length_at + i].used = false;
        p.length = 0;
    }
    title(&p, text, out->title, sizeof out->title);
    resolve(&p, today, minute, out);
}
