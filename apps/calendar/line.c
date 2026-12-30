/* The line a new event is typed in, such as "wt 18:30 basen" or "Dec 22 6pm dinner". Words come
 * from one table in all languages, whatever the language of the device, and the patterns they form
 * from a second one. What no pattern takes is the title. Each part of an event is taken from its
 * first mention only, so "Basen 18" on a line that already has a time keeps the 18.
 *
 * A number alone, as in "kupić 2 bilety", is an hour only where people write one: at the start or
 * the end of the line, next to a day, a date, a length or a repeat, or after "o", "at", "od" or
 * "from". Anywhere else it stays in the title. The Russian "в", "с" and "к" stand before more than
 * hours, as in "в 5 кабинете", so after them the word behind the number decides.
 *
 * French and Spanish share short words with each other and with the rest: "mar" is Tuesday and an
 * English March, "sam" is Saturday and a name, "a" leads to an hour and is an English article. Such
 * words count only on a device in their language, or in a line with a word that is surely of it,
 * such as "demain". In such a line "18h" is an hour, while "2h" is how long something takes, unless
 * "à" or "a las" comes before it. German has short days of its own: "Mi" is Wednesday there, and
 * "So" is Sunday, where in Polish it is Saturday. "Uhr" marks a time, "Stunden" a length. */

/* A line is short, so its reader is built for size: the app stays within one page of flash. */
#ifdef __XTENSA__
#pragma GCC optimize("Os")
#endif

#include <string.h>

#include "calendar.h"
#include "gfx/text.h"
#include "sumios.h"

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
    /* In French, Spanish or German. */
    LEAD,      /* A small word before a day or an hour, see below. */
    SHORT_DAY, /* "mer": this and the next two are days only in some places, see day_place(). */
    TINY_DAY,  /* "ma", as the calendar shows it. */
    MAR,       /* Tuesday, and March in the other languages. */
    MANANA,    /* "mañana" or "morgen": tomorrow and the morning. */
    DAYPART,   /* "soir", which moves "8h" to the evening. */
    NOON,      /* An hour with a name. */
    ONE,       /* "une", as in "dans une heure". */
    HALF,      /* "media": its minutes. */
    AND,       /* "y", as in "9 y media". */
    NEXT,      /* "prochain", after a weekday. */
    UHR,       /* "Uhr" after a German time. */
    HALB,      /* "halb 9" is 8:30. */
    EACH_DAY,  /* "montags" and the like. */
    HEAD,      /* "après": one word with what follows, as in "après-demain". */
};
enum { MINUTES = 1, HOURS, DAYS, WEEKS, MONTHS, YEARS };
/* What a FILLER says about a number after it: nothing, that it is an hour, that it may be one, or
 * that it may be a length. */
enum { ANY, AN_HOUR, CLOCK, LASTING };
/* BEFORE_NOON is 1, as tomorrow is, because "mañana" is both. */
enum { MORNING, BEFORE_NOON, EVENING, NIGHT, AFTER_NOON, LATE, EARLY };
/* What a LEAD is: "à", "de", "la", "les", "ce", "le", "por", "pour" or "entre". */
enum { ANY_LEAD, AT, OF, THE, THOSE, THIS, ON, BY, FOR, BETWEEN };

/* What a word says about the language of the line, as a character before it: it tells that the line
 * is in French, it counts only when something else tells so, or it does not count on a device in
 * French. */
enum { FRENCH = 1, SPANISH = 2, GERMAN = 4, ONLY = 8, NEVER = 16 };
#define FR      "\1"
#define ES      "\2"
#define DE      "\4"
#define FR_ONLY "\11"
#define ES_ONLY "\12"
#define DE_ONLY "\14"
#define FR_ES   "\13" /* Only in either of them. */
#define NOT_FR  "\21"
#define NOT_ES  "\22"
#define NOT_DE  "\24"

typedef struct {
    const char *words; /* By spaces. */
    uint8_t kind;
    uint8_t value;
} words_t;

/* Written without accents, with е for ё, and in lower case, as typed words are compared. */
static const words_t words[] = {
    {DE "montag", WEEKDAY, 0},
    {DE "dienstag", WEEKDAY, 1},
    {DE "mittwoch", WEEKDAY, 2},
    {DE "donnerstag", WEEKDAY, 3},
    {DE "freitag", WEEKDAY, 4},
    {DE "samstag " DE "sonnabend", WEEKDAY, 5},
    {DE "sonntag", WEEKDAY, 6},
    {DE_ONLY "mo", SHORT_DAY, 0},
    {DE_ONLY "di", SHORT_DAY, 1},
    {DE_ONLY "mi", SHORT_DAY, 2},
    {DE_ONLY "do", SHORT_DAY, 3},
    {DE_ONLY "fr", SHORT_DAY, 4},
    {DE_ONLY "sa", SHORT_DAY, 5},
    {DE_ONLY "so", SHORT_DAY, 6},
    {DE "montags", EACH_DAY, 0},
    {DE "dienstags", EACH_DAY, 1},
    {DE "mittwochs", EACH_DAY, 2},
    {DE "donnerstags", EACH_DAY, 3},
    {DE "freitags", EACH_DAY, 4},
    {DE "samstags", EACH_DAY, 5},
    {DE "sonntags", EACH_DAY, 6},
    {"pn poniedzialek " NOT_ES "pon " NOT_FR "mon monday lun " FR "lundi " ES "lunes понедельник",
     WEEKDAY, 0},
    {"wt wtorek " NOT_FR "tue tues tuesday " FR "mardi " ES "martes вторник", WEEKDAY, 1},
    {NOT_ES "sr sroda srode wed wednesday " FR "mercredi " ES "miercoles " ES_ONLY
            "mie среда среду",
     WEEKDAY, 2},
    {"cz czw czwartek thu thur thurs thursday " FR "jeudi " ES "jueves jue четверг", WEEKDAY, 3},
    {NOT_FR "pt piatek fri friday " FR "vendredi " FR_ONLY "ven " ES "viernes " ES_ONLY
            "vie пятница пятницу",
     WEEKDAY, 4},
    {NOT_DE "so sb sob sobota sobote sat saturday sab " FR "samedi " ES "sabado суббота субботу", WEEKDAY,
     5},
    {NOT_FR "nd ndz niedz niedziela niedziele sun sunday " FR "dimanche " FR_ONLY "dim " ES_ONLY
            "domingo " ES_ONLY "dom воскресенье",
     WEEKDAY, 6},
    {"пн", WEEKDAY_SHORT, 0},
    {"вт", WEEKDAY_SHORT, 1},
    {"ср", WEEKDAY_SHORT, 2},
    {"чт", WEEKDAY_SHORT, 3},
    {"пт", WEEKDAY_SHORT, 4},
    {"сб", WEEKDAY_SHORT, 5},
    {"вс", WEEKDAY_SHORT, 6},
    {FR_ONLY "mer", SHORT_DAY, 2},
    {FR_ONLY "jeu", SHORT_DAY, 3},
    {FR_ONLY "sam", SHORT_DAY, 5},
    {FR_ES "lu", TINY_DAY, 0},
    {FR_ES "ma", TINY_DAY, 1},
    {FR_ONLY "me " ES_ONLY "mi", TINY_DAY, 2},
    {FR_ONLY "je " ES_ONLY "ju", TINY_DAY, 3},
    {FR_ONLY "ve " ES_ONLY "vi", TINY_DAY, 4},
    {FR_ES "sa", TINY_DAY, 5},
    {FR_ONLY "di " ES_ONLY "do", TINY_DAY, 6},
    {"понедельникам " FR "lundis", WEEKDAYS, 0},
    {"вторникам " FR "mardis", WEEKDAYS, 1},
    {"средам " FR "mercredis", WEEKDAYS, 2},
    {"четвергам " FR "jeudis", WEEKDAYS, 3},
    {"пятницам " FR "vendredis", WEEKDAYS, 4},
    {"субботам " FR "samedis " ES "sabados", WEEKDAYS, 5},
    {"воскресеньям " FR "dimanches " ES "domingos", WEEKDAYS, 6},
    {DE "heute", OFFSET, 0},
    {DE "ubermorgen " DE "uebermorgen", OFFSET, 2},
    {DE "januar", MONTH, 1},
    {DE "februar", MONTH, 2},
    {DE "marz " DE "maerz " DE_ONLY "maer", MONTH, 3},
    {DE "juni", MONTH, 6},
    {DE "juli", MONTH, 7},
    {DE "oktober " DE "okt", MONTH, 10},
    {DE "dezember " DE "dez", MONTH, 12},
    {"dzis dzisiaj today tonight " FR "aujourdhui " ES "hoy сегодня", OFFSET, 0},
    {"jutro tomorrow tmrw " FR "demain завтра", OFFSET, 1},
    {ES "manana " DE "morgen", MANANA, 1},
    {"pojutrze " FR "apresdemain " ES "pasadomanana послезавтра", OFFSET, 2},
    {"sty stycznia styczen " FR "janvier janv " ES "enero ene янв январь января", MONTH, 1},
    {"lut lutego luty " FR "fevrier fevr fev " ES "febrero фев февр февраль февраля", MONTH, 2},
    {"marca marzec " FR_ONLY "mars " ES "marzo мар март марта", MONTH, 3},
    {"kwi kwietnia kwiecien " FR "avril avr " ES "abril abr апр апрель апреля", MONTH, 4},
    {"maja " FR "mai " ES_ONLY "mayo май мая", MONTH, 5},
    {"cze czerwca czerwiec " FR "juin junio июн июнь июня", MONTH, 6},
    {"lip lipca lipiec " FR "juillet juil julio июл июль июля", MONTH, 7},
    {"sie sierpnia sierpien " FR "aout " ES "agosto " ES_ONLY "ago авг август августа", MONTH, 8},
    {"wrz wrzesnia wrzesien " FR "septembre " ES "septiembre setiembre сен сент сентябрь сентября",
     MONTH, 9},
    {"paz pazdziernika pazdziernik " FR "octobre " ES "octubre окт октябрь октября", MONTH, 10},
    {NOT_FR "lis listopada listopad " FR "novembre " ES "noviembre ноя нояб ноябрь ноября", MONTH,
     11},
    {"gru grudnia grudzien " FR "decembre " ES "diciembre dic дек декабрь декабря", MONTH, 12},
    {"jan january", MONTH_FIRST, 1},
    {"feb february", MONTH_FIRST, 2},
    {"mar", MAR, 3},
    {"march", MONTH_FIRST, 3},
    {"apr april", MONTH_FIRST, 4},
    {NOT_FR "maj may", MONTH_FIRST, 5},
    {"jun june", MONTH_FIRST, 6},
    {"jul july", MONTH_FIRST, 7},
    {"aug august", MONTH_FIRST, 8},
    {"sep sept september", MONTH_FIRST, 9},
    {"oct october", MONTH_FIRST, 10},
    {"nov november", MONTH_FIRST, 11},
    {"dec december", MONTH_FIRST, 12},
    {DE "minuten", UNIT, MINUTES},
    {DE "stunde " DE "stunden " DE "std", UNIT, HOURS},
    {DE_ONLY "tag " DE "tage " DE "tagen", UNIT, DAYS},
    {DE "woche " DE "wochen", UNIT, WEEKS},
    {DE "monat " DE "monate " DE "monaten", UNIT, MONTHS},
    {DE "jahr " DE "jahre " DE "jahren", UNIT, YEARS},
    {"min mins minut minuty minute minutes minuto minutos мин минута минуту минуты минут", UNIT,
     MINUTES},
    {"h hr hrs hour hours godz godzina godzine godziny godzin heure heures hora horas " ES_ONLY
     "hs",
     UNIT, HOURS},
    {"dzien dni day days jour jours dia dias день дней", UNIT, DAYS},
    {"tydzien tygodnie tygodni tyg week weeks semaine semaines semana semanas неделя неделю недели "
     "недель",
     UNIT, WEEKS},
    {"miesiac miesiace miesiecy month months mois meses " ES_ONLY "mes месяц месяца месяцев", UNIT,
     MONTHS},
    {"rok roku lata lat year years ans annee annees ano anos год лет", UNIT, YEARS},
    {"ч час часа часов", HOUR, HOURS},
    {"дня", DAYTIME, DAYS},
    {"г года", YEAR, YEARS},
    {"полчаса", HALF_HOUR, HOURS},
    {DE "jeden " DE "jede " DE "jedes " DE "alle", EVERY, 0},
    {DE "um " DE "von " DE "ab", FILLER, AN_HOUR},
    {DE "bis", TO, 0},
    {DE "uhr", UHR, 0},
    {DE "halb", HALB, 0},
    {DE "nachsten " DE "naechsten " DE "kommenden", LEAD, ANY_LEAD},
    {DE "fur " DE "fuer", LEAD, FOR},
    {DE "zwischen", LEAD, BETWEEN},
    {DE "und", AND, 0},
    {DE "mittags " DE "mittag", NOON, 12},
    {DE "mitternacht", NOON, 0},
    {DE "morgens " DE "fruh " DE "frueh " DE "vormittag", DAYPART, BEFORE_NOON},
    {DE "abend " DE "abends " DE "nachmittag " DE "nachmittags", DAYPART, AFTER_NOON},
    {DE "nacht " DE "nachts", DAYPART, LATE},
    {DE "ein " DE "einem " DE "einer " DE "eine", ONE, 0},
    {DE "halbe " DE "halben", HALF, 30},
    {DE "taglich " DE "taeglich", REPEAT, DAILY},
    {DE "wochentlich " DE "woechentlich", REPEAT, WEEKLY},
    {DE "monatlich", REPEAT, MONTHLY},
    {DE "jahrlich " DE "jaehrlich", REPEAT, YEARLY},
    {"co every each kazdy kazda kazdego " FR "chaque " FR "tous " FR "toutes " ES "cada " ES
     "todos " ES "todas каждый каждую каждое каждые",
     EVERY, 0},
    {"za in " FR "dans " ES "dentro " ES_ONLY "en через", IN, 0},
    {"раз", ONCE_IN, 0},
    {NOT_ES "o at od from", FILLER, AN_HOUR},
    {"w we on next во", FILLER, ANY},
    {"в с к", FILLER, CLOCK},
    {"на", FILLER, LASTING},
    {FR_ES "a " FR_ONLY "vers " FR_ONLY "des", LEAD, AT},
    {FR_ES "de " FR_ONLY "du " ES_ONLY "del", LEAD, OF},
    {FR_ES "la " ES_ONLY "las", LEAD, THE},
    {FR_ONLY "les " ES_ONLY "los", LEAD, THOSE},
    {FR_ONLY "ce " FR_ONLY "cet " FR_ONLY "cette " ES_ONLY "este " ES_ONLY "esta", LEAD, THIS},
    {FR_ONLY "le " ES_ONLY "el", LEAD, ON},
    {ES_ONLY "por", LEAD, BY},
    {FR_ONLY "pour " ES_ONLY "para", LEAD, FOR},
    {FR_ES "entre", LEAD, BETWEEN},
    {FR_ONLY "au pendant " ES_ONLY "al " ES_ONLY "sobre desde durante proximo", LEAD, ANY_LEAD},
    {"по", ON_EACH, 0},
    {"do to until till jusqua hasta до", TO, 0},
    {"am", AMPM, 0},
    {"pm", AMPM, 12},
    {"утра", PART_OF_DAY, MORNING},
    {"вечера", PART_OF_DAY, EVENING},
    {"ночи", PART_OF_DAY, NIGHT},
    {FR "matin matins mananas", DAYPART, BEFORE_NOON},
    {FR "soir soirs apresmidi lapresmidi aprem " ES "tarde tardes", DAYPART, AFTER_NOON},
    {FR "nuit nuits " ES "noche noches", DAYPART, LATE},
    {"madrugada", DAYPART, EARLY},
    {FR_ONLY "midi " ES "mediodia", NOON, 12},
    {FR "minuit " ES "medianoche", NOON, 0},
    {"un une una", ONE, 0},
    {"et y", AND, 0},
    {"demi demie media", HALF, 30},
    {"quart cuarto", HALF, 15},
    {"prochain queviene", NEXT, 0},
    {"apres lapres aujourd jusqu l pasado que santo", HEAD, 0},
    {"santodomingo", 0, 0}, /* A city and not a day. */
    {"го е й ый ой м ом я ю e er ere eme", ENDING, 0},
    {"codziennie daily ежедневно", REPEAT, DAILY},
    {"weekly еженедельно", REPEAT, WEEKLY},
    {"monthly ежемесячно", REPEAT, MONTHLY},
    {"yearly annually ежегодно", REPEAT, YEARLY},
    {"аудитории вагоне доме зале кабинете классе корпусе номере офисе подъезде школе этаже раза",
     COUNTED, 0},
    {"у от из за под над при для без около перед после о об", PREPOSITION, 0},
};

/* Patterns, tried in this order at every word. A letter stands for a kind of word:
 *   n number   y year      : . / , - marks, - also "do" and "to"   o 22nd and the like
 *   M month    E month that may come first, as in English          W weekday   D today, tomorrow
 *   u unit     e every     i in      r daily and the like          T a time such as 18, 6:30pm
 *   ~ the dot of "janv."
 *   In Russian: v "в"   f "на"   p "по"   z "раз"   S вторникам   s вт   h half an hour
 *   g the end of 5-го         a the word for a year after its number
 *   In French and Spanish: l "de"   L "la", "les"   P "les"   c "ce"   N "le"   b "por"   1 "une"
 *   X lundi, lundis   q "soir"   x "prochain"   m "demi"   H hours and minutes such as 1h30
 *   B& "entre" and "et"   j "montags"
 * ? makes the letter before it optional. : . / ~ o and g are written without a space before them,
 * and so is whatever follows : . and /. */
enum {
    EVERY_N,
    EVERY_ONE,
    EVERY_PART,
    EVERY_DAY,
    EVERY_SHORT,
    REPEATS,
    IN_SPAN,
    IN_N,
    IN_ONE,
    IN_HALF,
    DATE,
    DAY_MONTH,
    ENDING_YEAR,
    MONTH_DAY,
    WEEKDAY_DATE,
    DATE_ALONE,
    SPAN,
    LENGTH,
    FRACTION,
    FOR_N,
    FOR_FRACTION,
    FOR_ONE,
    FOR_HALF,
    RANGE,
    TIME,
    DAY_WORD,
    THIS_PART,
    WEEKDAY_WORD,
    PART
};

static const struct {
    const char *form;
    uint8_t meaning;
} patterns[] = {
    {"j", EVERY_DAY},            {"n~l?M~?y?", DAY_MONTH},    {"Nq", PART},
    {"eL?nu", EVERY_N},          {"zvnu", EVERY_N},           {"zvu", EVERY_ONE},
    {"eL?u", EVERY_ONE},         {"eL?X", EVERY_DAY},         {"pS", EVERY_DAY},
    {"PX", EVERY_DAY},           {"eL?q", EVERY_PART},        {"ps", EVERY_SHORT},
    {"r", REPEATS},              {"il?H", IN_SPAN},           {"il?nu", IN_N},
    {"il?1?u", IN_ONE},          {"ih", IN_HALF},             {"i1?m-?u", IN_HALF},
    {"n,nu", FRACTION},          {"n.nu", FRACTION},          {"fn,nu", FOR_FRACTION},
    {"fn.nu", FOR_FRACTION},     {"n.n.ya.?", DATE},          {"n.n.?y?", DATE},
    {"n/n/?y?", DATE},           {"nl?Mly", DATE},            {"nMya.?", ENDING_YEAR},
    {"no?l?M~?y?", DAY_MONTH},   {"n-?gM~?ya.?", DAY_MONTH},  {"n-?gM~?y?", DAY_MONTH},
    {"Eno?,?y?", MONTH_DAY},     {"W~?n", WEEKDAY_DATE},      {"Nn", DATE_ALONE},
    {"Nun", DATE_ALONE},         {"H", SPAN},                 {"nu", LENGTH},
    {"fnu", FOR_N},              {"fu", FOR_ONE},             {"fh", FOR_HALF},
    {"T-L?T", RANGE},            {"BL?T&L?T", RANGE},         {"T", TIME},
    {"D", DAY_WORD},             {"cq", THIS_PART},           {"W~?x?", WEEKDAY_WORD},
    {"bLq", PART},               {"q", PART},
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
    uint8_t own, tongue; /* Languages of the device and of the line. */
    int16_t values[8];   /* What a pattern found, in the order of its letters. */
    int16_t last;        /* The same for its last letter. */
    int16_t times[2], span;
    bool clock[2];                /* The time came with am or pm. */
    bool led;                     /* The first time came after "в", "с" or "к". */
    uint8_t waiting[WAITING_MAX]; /* Numbers alone that may still be the hour. */
    int waiting_count;
    /* What the line says. */
    int date_kind, year, month, date, offset, weekday;
    int32_t ahead; /* Minutes from now, for "in 2 h". */
    int time, end, length, length_at, length_took;
    bool said;           /* Whether the time came with a part of the day. */
    int part, part_took; /* The place of a part of the day on its own, plus 1. */
    int freq, interval;
    int32_t today;
} parse_t;

enum { NONE, ON_DATE, IN_DAYS, ON_WEEKDAY, IN_MINUTES };

/* --- Words --- */

/* Lower case and without accents, so that "Środa", "sroda" and "środa" are one word. In Cyrillic
 * without the dots of ё. */
static uint32_t fold(uint32_t c)
{
    static const char *const from = "ąćęłńśźżĄĆĘŁŃŚŹŻ", *const to = "acelnszzacelnszz";
    if (c < 128)
        return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if (c < 0x100)
        return (uint8_t)"aaaaaaaceeeeiiiidnooooo?ouuuuypy"[c & 31];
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

static bool look_up(parse_t *p, token_t *t, const char *folded)
{
    size_t n = strlen(folded);
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        for (const char *w = words[i].words; w; w = strchr(w, ' ')) {
            w += *w == ' ';
            int tongue = (uint8_t)*w < ' ' ? *w++ : 0;
            if (strncmp(w, folded, n) || (w[n] && w[n] != ' '))
                continue;
            if (tongue & ONLY ? !(tongue & p->tongue) : tongue & NEVER && tongue & p->own)
                continue;
            if (tongue < ONLY)
                p->tongue |= (uint8_t)tongue;
            t->word = words[i].kind;
            t->value = words[i].value;
            return true;
        }
    }
    return false;
}

/* Adds the word at `s` to the `n` letters in `folded`. Returns where it ends. */
static const char *gather(const char *s, const char *end, char *folded, int *n)
{
    char *out = folded + strlen(folded);
    for (const char *at = s; at < end; s = at) {
        uint32_t c = gfx_utf8(&at, end);
        if (!letter(c))
            break;
        if ((*n)++ < FOLD)
            out = put(out, fold(c));
    }
    *out = 0;
    return s;
}

/* "aujourd’hui", "après-demain" and "que viene": a word goes on past one mark or space when the
 * table has it whole. */
static const char *join(parse_t *p, token_t *t, const char *s, const char *end, char *folded, int n)
{
    while (t->word == HEAD) {
        const char *next = s;
        size_t size = strlen(folded);
        uint32_t c = s < end ? gfx_utf8(&next, end) : 0;
        t->word = 0;
        if (c != ' ' && c != '-' && c != '\'' && c != 0x2019)
            break;
        next = gather(next, end, folded, &n);
        if (folded[size] && n <= FOLD && look_up(p, t, folded))
            s = next;
    }
    return s;
}

static void split(parse_t *p, const char *text)
{
    const char *s = text, *end = text + strlen(text);
    bool space = true;
    p->count = 0;
    while (s < end && p->count < TOKENS_MAX) {
        const char *from = s;
        uint32_t c = gfx_utf8(&s, end);
        if (c == ' ' || c == '\t' || c == 0xA0) {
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
            char folded[2 * FOLD + 1] = "";
            int n = 0;
            s = gather(from, end, folded, &n);
            t->kind = WORD;
            if (n <= FOLD && look_up(p, t, folded))
                s = join(p, t, s, end, folded, n);
            size_t size = strlen(folded);
            if (!t->word && n > 3 && size > 4 && !strcmp(folded + size - 4, "ми"))
                t->word = COUNTED;
            /* Only French writes "18h30" in one word. */
            if (t->word == UNIT && t->value == HOURS && !t->space && n == 1 && s < end &&
                *s >= '0' && *s <= '9')
                p->tongue |= FRENCH;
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
    if (part->value == BEFORE_NOON)
        return hour;
    if (part->value == AFTER_NOON)
        return hour % 12 + 12;
    if (part->value == EARLY)
        return hour % 12;
    if (part->value == LATE)
        return hour == 12 ? 0 : hour < 5 ? hour : hour + 12;
    if (part->value == EVENING)
        return hour > 2 && hour < 12 ? hour + 12 : -1;
    if (part->value == NIGHT)
        return hour == 12 ? 0 : hour < 6 ? hour : hour > 8 ? hour + 12 : -1;
    return hour < 12 ? hour : -1;
}

static bool is(const parse_t *p, int at, int word)
{
    return at >= 0 && at < p->count && p->tokens[at].word == word;
}

static bool lead(const parse_t *p, int at, int value)
{
    return is(p, at, LEAD) && p->tokens[at].value == value;
}

static bool hours(const parse_t *p, int at)
{
    return is(p, at, UNIT) && p->tokens[at].value == HOURS;
}

/* "1h30", "1 h 30" or "1 h 30 min", in French and Spanish. */
static int match_span(parse_t *p, int at)
{
    const token_t *t = &p->tokens[at];
    if (!p->tongue || at + 2 >= p->count || t->kind != NUMBER || t->digits > 2 ||
        !hours(p, at + 1) || t[2].kind != NUMBER || t[2].digits > 2 || t[2].number > 59)
        return 0;
    bool said = is(p, at + 3, UNIT) && t[3].value == MINUTES;
    if (!said && (t[2].digits != 2 || t[2].space != t[1].space))
        return 0;
    p->span = (int16_t)(t->number * 60 + t[2].number);
    return 3 + said;
}

/* 18, 18:30, 18.30, 6pm, 6:30 pm. Its minute goes to p->times[which]. In Russian also "6 вечера"
 * and, after a word that leads to an hour, "3 часа 20 минут" and "3 часа дня". In French and
 * Spanish "18h", "18h30", "9 y media", "midi" and "6 de la tarde". */
static int match_time(parse_t *p, int at, int which)
{
    const token_t *t = p->tokens;
    p->clock[which] = false;
    if (is(p, at, NOON)) {
        p->times[which] = (int16_t)(t[at].value * 60);
        return 1;
    }
    if (is(p, at, HALB) && at + 1 < p->count && t[at + 1].kind == NUMBER &&
        t[at + 1].number >= 1 && t[at + 1].number <= 24) {
        p->times[which] = (int16_t)(t[at + 1].number * 60 - 30);
        return 2;
    }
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
    if (is(p, at + n, UHR))
        n++;
    else if (p->tongue & (FRENCH | SPANISH)) {
        if (n == 1 && match_span(p, at) == 3) {
            minute = p->span % 60;
            n = 3;
        } else {
            n += hours(p, at + n);
        }
        if (is(p, at + n, AND) && is(p, at + n + 1, HALF)) {
            minute = t[at + n + 1].value;
            n += 2;
        }
        int end = at + n;
        while (lead(p, end, OF) || (end > at + n && lead(p, end, THE)))
            end++;
        if (end > at + n && hour > 0 && hour < 13 &&
            (is(p, end, DAYPART) || (is(p, end, MANANA) && lead(p, end - 1, THE)))) {
            p->clock[which] = true;
            p->times[which] = (int16_t)(hour_of(hour, &t[end]) * 60 + minute);
            return end + 1 - at;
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
        return t->word == TO || (t->word == LEAD && t->value == AT);
    case 'o':
        return t->kind == WORD && t->mark == 'o';
    case '~':
        return t->mark == '.';
    case 'M':
        return t->word == MONTH || t->word == MONTH_FIRST || t->word == MAR;
    case 'E':
        return t->word == MONTH_FIRST || t->word == MAR;
    case 'X':
        if (t->word == WEEKDAYS)
            return true; /* fall through */
    case 'W':
        return t->word == WEEKDAY || t->word == WEEKDAY_SHORT ||
               (t->word >= SHORT_DAY && t->word <= MAR);
    case 'j':
        return t->word == EACH_DAY;
    case 'S':
        return t->word == WEEKDAYS;
    case 's':
        return t->word == WEEKDAY_SHORT;
    case 'D':
        return t->word == OFFSET || t->word == MANANA;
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
    case '1':
        return t->word == ONE;
    case 'm':
        return t->word == HALF;
    case '&':
        return t->word == AND;
    case 'q':
        return t->word == DAYPART || t->word == MANANA;
    case 'x':
        return t->word == NEXT;
    case 'L':
        return t->word == LEAD && (t->value == THE || t->value == THOSE);
    }
    /* The rest are small words. */
    static const char leads[] = {[OF] = 'l', [THOSE] = 'P', [THIS] = 'c', [ON] = 'N',
                                 [BY] = 'b',  [BETWEEN] = 'B'};
    return t->word == LEAD && t->value < sizeof leads && leads[t->value] == want;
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
        if (at < p->count && !(t->space && (glued || strchr(":./~og", *f)))) {
            if (*f == 'T' || *f == 'H') {
                int n = *f == 'T' ? match_time(p, at, times) : match_span(p, at);
                took = n > 0;
                at += took ? n - 1 : 0;
                times += took;
            } else {
                took = fits(t, *f);
            }
        }
        if (!took && !optional)
            return 0;
        p->last = (int16_t)(!took ? -1 : t->kind == NUMBER ? t->number : t->value);
        if (took && t->word == MAR && strchr("WX", *f))
            p->last = 1;
        if (letters < 8)
            p->values[letters++] = p->last;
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

/* "mardi 22" and "le 22": the next day with that date, when it is that weekday. Without the
 * weekday it is -1. */
static bool on_next(parse_t *p, int date, int weekday)
{
    int y, m, d;
    int32_t day = p->today;
    if ((p->date_kind && p->date_kind != ON_WEEKDAY) || (day == NO_DAY && weekday >= 0))
        return false;
    if (day != NO_DAY)
        while (cal_date(day, &y, &m, &d), d != date)
            day++;
    if (weekday >= 0 && cal_weekday(day) != weekday)
        return false;
    p->date_kind = IN_DAYS;
    p->offset = (int)(day - p->today);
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
    p->said = p->clock[0] || (end >= 0 && p->clock[1]);
    return true;
}

static bool apply(parse_t *p, int meaning)
{
    const int16_t *v = p->values, last = p->last;
    switch (meaning) {
    case EVERY_N:
        return repeat(p, last, v[2]);
    case EVERY_ONE:
        return repeat(p, last, 1);
    case EVERY_PART:
        return !p->part && repeat(p, DAYS, 1);
    case EVERY_DAY:
    case EVERY_SHORT:
        /* In "с пн по пт" the day is known, and nothing repeats. */
        if (p->freq || (meaning == EVERY_SHORT && p->date_kind))
            return false;
        p->freq = WEEKLY;
        p->interval = 1;
        if (!p->date_kind) {
            p->date_kind = ON_WEEKDAY;
            p->weekday = last;
        }
        return true;
    case REPEATS:
        if (p->freq)
            return false;
        p->freq = v[0];
        p->interval = 1;
        return true;
    case IN_SPAN:
        return ahead(p, p->span, MINUTES);
    case IN_N:
        return ahead(p, v[2], last);
    case IN_ONE:
        return ahead(p, 1, last);
    case IN_HALF:
        return last == HOURS && ahead(p, 30, MINUTES);
    case FRACTION:
        return length(p, v[0], v[2], v[3]);
    case DATE:
        return on_date(p, v[0], v[2], v[4]);
    case DAY_MONTH:
        return on_date(p, v[0], v[3], v[5]);
    case ENDING_YEAR:
        return on_date(p, v[0], v[1], v[2]);
    case MONTH_DAY:
        return on_date(p, v[1], v[0], v[4]);
    case WEEKDAY_DATE:
        return on_next(p, last, v[0]);
    case DATE_ALONE:
        return on_next(p, last, -1);
    case SPAN:
        return length(p, p->span, 0, MINUTES);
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
    case THIS_PART:
        if (p->date_kind || (meaning == THIS_PART && p->part))
            return false;
        p->date_kind = IN_DAYS;
        p->offset = meaning == DAY_WORD ? v[0] : 0;
        return true;
    case WEEKDAY_WORD:
        if (p->date_kind)
            return false;
        p->date_kind = ON_WEEKDAY;
        p->weekday = v[0];
        return true;
    case PART:
        return !p->part;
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

/* A day of the month alone: not in "22/12", "22 janvier", "14h", "14-16" or "3 días". */
static bool date_alone(parse_t *p, int at)
{
    const token_t *t = &p->tokens[at], *next = t + 1;
    if (at >= p->count || t->kind != NUMBER || t->digits > 2 || t->number < 1 || t->number > 31)
        return false;
    if (at + 1 >= p->count)
        return true;
    return !unit(next) && next->word != ENDING && next->word != COUNTED &&
           !(next->kind == MARK && at + 2 < p->count && !next[1].space) && !match(p, "nl?M", at) &&
           !match(p, "n~M", at);
}

/* Whether a word that may be an ordinary one is a day: before a number, as in "mar 18h30" and "sam
 * à 9h", first on the line, or last after what was taken. "ma" is one only before an hour that says
 * so or a whole date. "mar 18:30" is on a Tuesday in every language, "mar 18" in March. */
static bool day_place(parse_t *p, int at)
{
    int word = p->tokens[at].word, next = at + 1;
    if (word == MAR && !(p->tongue & (FRENCH | SPANISH)))
        return match_time(p, next, 0) > 2;
    if (lead(p, at - 1, THE)) /* "la mer" */
        return false;
    if (word == SHORT_DAY && (p->tongue & GERMAN) && lead(p, at - 1, ON))
        return true; /* "Kino am Fr" */
    while (next < p->count && (p->tokens[next].word == LEAD || p->tokens[next].mark == '.' ||
                                (is(p, next, FILLER) && p->tokens[next].value == AN_HOUR)))
        next++;
    bool number = next < p->count && p->tokens[next].kind == NUMBER;
    if (word == TINY_DAY)
        return number && (match_time(p, next, 0) > 1 || match(p, "nl?M", next) ||
                          match(p, "n/n", next) || match(p, "n.n", next));
    return number || (at ? next == p->count && p->tokens[at - 1].used : next == 1);
}

/* In French and Spanish "18h" is an hour, while "2h" is how long something takes, unless something
 * says it is an hour. After an hour only a later one is another: "10h piscine, 14h ciné", "travail
 * 9h 8h". `led` comes from an "à" before it. */
static bool is_hour(parse_t *p, int at, int led)
{
    const token_t *t = &p->tokens[at];
    int n = match_time(p, at, 0);
    if (led || (n && p->clock[0]) ||
        (match(p, "T-L?T", at) && (t[n].kind == MARK || lead(p, at - 1, OF))))
        return true;
    if (is(p, at - 1, EVERY) || lead(p, at - 1, THOSE) || (p->time >= 0 && is(p, at - 1, LEAD)))
        return false; /* "toutes les 8 heures", "pendant 8h" */
    return (t->number < 1 || t->number > 5) && t->number * 60 > p->time;
}

/* What the words around say against a pattern that takes `n` words at `at`. */
static bool out_of_place(parse_t *p, int at, int n, int meaning, int led)
{
    const token_t *t = &p->tokens[at], *before = at ? t - 1 : NULL;
    bool romance = p->tongue & (FRENCH | SPANISH);
    switch (meaning) {
    case DATE:
        return is(p, at + n, UHR);
    case MONTH_DAY:
        if (t->word == MAR)
            return romance || match_time(p, at + 1, 0) > 2;
        return romance && match_time(p, at + 1, 0) > 1; /* "MAJ 18h" */
    case WEEKDAY_DATE:
        if (!romance || !date_alone(p, at + n - 1))
            return true; /* fall through */
    case WEEKDAY_WORD:
        return t->word >= SHORT_DAY && t->word <= MAR && !day_place(p, at);
    case DATE_ALONE:
        return !date_alone(p, at + n - 1) || (n == 2 ? !clock_place(p, at) : t[1].value != DAYS);
    case DAY_WORD:
        return t->word == MANANA && lead(p, at - 1, THE);
    case PART: /* "soir" goes on from a day, and "por la tarde" stands anywhere. */
        if (n == 2) /* "am Abend" */
            return !(p->tongue & GERMAN);
        if ((p->tongue & GERMAN) && t->word == DAYPART &&
            (p->time >= 0 || is(p, at + 1, FILLER) || is(p, at - 1, EACH_DAY)))
            return false;
        return n == 1 && !(before && before->used &&
                           (fits(before, 'W') || fits(before, 'D') || fits(before, 'x')));
    case SPAN:
    case LENGTH:
    case TIME:
        if (!p->tongue || t->kind != NUMBER)
            return false;
        if (romance && hours(p, at + 1))
            return is_hour(p, at, led) == (meaning != TIME);
        /* "table pour 4", "du 5 au 8 mai" */
        return meaning == TIME && n == 1 && (lead(p, at - 1, FOR) || lead(p, at - 1, OF));
    }
    return false;
}

/* `led`: 2 when a word such as "o" or "at" comes just before, 1 when it is an "à". After "в" a
 * number and a unit are a time, not a length. */
static int try_patterns(parse_t *p, int at, int led)
{
    for (size_t i = 0; at < p->count && i < sizeof patterns / sizeof *patterns; i++) {
        int meaning = patterns[i].meaning;
        int n = match(p, patterns[i].form, at);
        if (!n || out_of_place(p, at, n, meaning, led))
            continue;
        match(p, patterns[i].form, at); /* The places around were matched in between. */
        if ((meaning == LENGTH || meaning == FRACTION) && clock_word(p, at - 1))
            continue;
        if (n == 1 && meaning == TIME && p->tokens[at].kind == NUMBER && led < 2 &&
            !hour_place(p, at)) {
            wait_for_hour(p, at);
            continue;
        }
        if (!apply(p, meaning))
            continue;
        if (meaning >= SPAN && meaning <= FOR_HALF) {
            p->length_at = at;
            p->length_took = n;
        }
        if (meaning == PART || meaning == THIS_PART || meaning == EVERY_PART) {
            p->part = at + n;
            p->part_took = meaning == PART ? n : 0;
        }
        return n;
    }
    return 0;
}

/* The time in a part of the day that stands elsewhere: "esta tarde a las 6". */
static int in_part(const parse_t *p, int time)
{
    int hour = time / 60;
    return hour < 1 || hour > 11 ? time : hour_of(hour, &p->tokens[p->part - 1]) * 60 + time % 60;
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
    p.today = today;
    const char *language = os_language();
    p.own = !strcmp(language, "fr") ? FRENCH
            : !strcmp(language, "es") ? SPANISH
            : !strcmp(language, "de") ? GERMAN
                                      : 0;
    p.tongue = p.own;
    split(&p, text);
    /* Once more when a word told the language, for the ones before it. */
    if (p.tongue != p.own)
        split(&p, text);
    /* In "am Montag" and "am 12." the word belongs to the date. Keep the English "9am". */
    if (p.tongue & GERMAN)
        for (int i = 0; i + 1 < p.count; i++) {
            token_t *t = &p.tokens[i];
            if (t->word == AMPM && !t->value && t->space &&
                (fits(t + 1, 'W') || fits(t + 1, 'q') || t[1].kind == NUMBER || t[1].word == LEAD)) {
                t->word = LEAD;
                t->value = ON;
            }
        }
    for (int at = 0; at < p.count;) {
        const token_t *t = &p.tokens[at];
        /* Nothing begins in the middle of something else, as the 11 of 31.11 does. */
        if (!t->space && !(t[-1].kind == MARK && !strchr(":./-", t[-1].mark))) {
            at++;
            continue;
        }
        int took = try_patterns(&p, at, 0), led = 0;
        if (!took && p.tokens[at].word == FILLER) {
            bool hour = p.tokens[at].value == AN_HOUR ||
                        (p.tokens[at].value == CLOCK && clock_place(&p, at));
            took = try_patterns(&p, at + 1, hour ? 2 : 0);
            took += took > 0;
        }
        for (int i = at; !took && is(&p, i, LEAD); i++) {
            /* "a las 9", and only "à 9h", not "à 9". */
            led = lead(&p, i, AT) ? 1 : i > at && lead(&p, i, THE) ? 2 : led;
            took = try_patterns(&p, i + 1, led);
            took += took ? i + 1 - at : 0;
            /* A length without a time goes back to the title with "pendant". */
            if (took && p.length_at == i + 1) {
                p.length_took += p.length_at - at;
                p.length_at = at;
            }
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
    /* So does "por la tarde", which says more of an hour that is there. */
    if (p.part && p.time >= 0 && !p.said) {
        int time = in_part(&p, p.time);
        p.end = p.end >= 0 && time != p.time ? in_part(&p, p.end) : p.end;
        p.time = time;
    }
    for (int i = 0; p.time < 0 && i < p.part_took; i++)
        p.tokens[p.part - 1 - i].used = false;
    /* A length needs a time to start from. */
    if (p.length && p.time < 0 && p.date_kind != IN_MINUTES) {
        for (int i = 0; i < p.length_took; i++)
            p.tokens[p.length_at + i].used = false;
        p.length = 0;
    }
    title(&p, text, out->title, sizeof out->title);
    resolve(&p, today, minute, out);
}
