/* The list of stations, from a .m3u file: #EXTINF lines give names, other lines addresses. */
#include <string.h>

#include "radio.h"

enum { KEY_MAX = 16 }; /* The longest folded name and its end. */

/* Folded names of the stations with a drawn cover, in the order of radio_covers. */
static const char known[COVERS][KEY_MAX] = {
    "rmffm",    "radiozet",       "radioeska",     "voxfm",           "antyradio",
    "radio357", "radionowyswiat", "zloteprzeboje", "heart",           "capital",
    "heart80s", "radiox",         "classicfm",     "lbc",             "bbcworldservice",
    "kexp",     "radioparadise",  "fip",           "deutschlandfunk", "wbezchicago",
};

enum { CYRILLIC = 128 }; /* The letters а to я fold to this and up. */

/* Polish letters and the letter without the mark. */
static const struct {
    uint16_t code;
    char base;
} marks[] = {
    {0x104, 'a'}, {0x105, 'a'}, {0x106, 'c'}, {0x107, 'c'}, {0x118, 'e'}, {0x119, 'e'},
    {0x141, 'l'}, {0x142, 'l'}, {0x143, 'n'}, {0x144, 'n'}, {0xd3, 'o'},  {0xf3, 'o'},
    {0x15a, 's'}, {0x15b, 's'}, {0x179, 'z'}, {0x17a, 'z'}, {0x17b, 'z'}, {0x17c, 'z'},
};

static char fold(uint32_t c)
{
    if (c == 0x401 || c == 0x451)
        c = 0x435; /* ё is е. */
    if (c >= 0x410 && c <= 0x44f)
        return (char)(CYRILLIC + (c - 0x410) % 32);
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'))
        return (char)c;
    if (c >= 'A' && c <= 'Z')
        return (char)(c + 32);
    for (size_t i = 0; i < sizeof marks / sizeof *marks; i++)
        if (marks[i].code == c)
            return marks[i].base;
    return 0;
}

uint8_t radio_look(const char *title)
{
    char key[KEY_MAX] = "";
    size_t n = 0;
    uint32_t hash = 0;
    const char *end = title + strlen(title);
    for (uint32_t c; (c = gfx_utf8(&title, end));) {
        char f = fold(c);
        if (!f)
            continue;
        hash = hash * 31 + (uint8_t)f;
        if (n < KEY_MAX)
            key[n++] = f;
    }
    for (int i = 0; n < KEY_MAX && i < COVERS; i++)
        if (!strcmp(key, known[i]))
            return (uint8_t)i;
    return (uint8_t)(COVERS + hash % LETTERS);
}

/* Spaces and control characters at both ends go, and inside they become spaces. */
static char *trim(char *s, size_t *n)
{
    while (*n && (uint8_t)*s <= ' ') {
        s++;
        (*n)--;
    }
    while (*n && (uint8_t)s[*n - 1] <= ' ')
        (*n)--;
    for (size_t i = 0; i < *n; i++)
        if ((uint8_t)s[i] < ' ' || s[i] == 127)
            s[i] = ' ';
    return s;
}

/* At most `max` bytes, never in the middle of a character. */
static size_t cut(const char *s, size_t n, size_t max)
{
    if (n <= max)
        return n;
    while (max && ((uint8_t)s[max] & 0xc0) == 0x80)
        max--;
    return max;
}

static bool starts(const char *s, size_t n, const char *with)
{
    size_t k = strlen(with);
    return n >= k && !memcmp(s, with, k);
}

/* #EXTINF:<seconds> <attributes>,<name>. A comma inside quotes belongs to an attribute. */
static void name(list_t *l, char *s, size_t n)
{
    bool quoted = false;
    size_t i = 0;
    for (; i < n && (s[i] != ',' || quoted); i++)
        quoted ^= s[i] == '"';
    size_t k = i < n ? n - i - 1 : 0;
    char *t = trim(s + i + (i < n), &k);
    k = cut(t, k, TITLE_MAX);
    memcpy(l->title, t, k);
    l->title[k] = 0;
}

static char *put(list_t *l, const char *s, size_t n, uint16_t *at)
{
    *at = l->used;
    char *to = memcpy(l->text + l->used, s, n);
    to[n] = 0;
    l->used = (uint16_t)(l->used + n + 1);
    return to;
}

/* An address. Without a name before it, the name of its server stands for it. False when the list
 * is full. The name belongs to this line whether it is an address or not. */
static bool add(list_t *l, const char *s, size_t n)
{
    size_t scheme = starts(s, n, "http://") ? 7 : starts(s, n, "https://") ? 8 : 0;
    if (!scheme || n > OS_SOURCE_MAX || memchr(s, ' ', n))
        return true;
    const char *host = s + scheme, *title = l->title;
    size_t h = 0, k = strlen(title);
    while (h < n - scheme && !strchr("/:?#", host[h]))
        h++;
    if (!h)
        return true;
    if (!k) {
        title = host;
        k = cut(host, h, TITLE_MAX);
    }
    if (l->count == OS_TRACKS_MAX || l->used + n + k + 2 > OS_TRACKS_TEXT) {
        l->more = true;
        return false;
    }
    station_t *st = &l->stations[l->count++];
    put(l, s, n, &st->source);
    st->look = radio_look(put(l, title, k, &st->title));
    return true;
}

static bool take(list_t *l)
{
    size_t n = l->length;
    char *s = l->line;
    if (starts(s, n, "\xef\xbb\xbf")) {
        s += 3;
        n -= 3;
    }
    s = trim(s, &n);
    if (starts(s, n, "#EXTINF:")) {
        name(l, s + 8, n - 8);
    } else if (n && *s != '#') {
        bool more = add(l, s, n);
        *l->title = 0;
        return more;
    }
    return true;
}

bool list_feed(list_t *l, const char *data, size_t size)
{
    l->read += (uint32_t)size;
    for (size_t i = 0; i < size; i++) {
        if (data[i] == '\n') {
            bool more = l->skipping || take(l);
            l->length = 0;
            l->skipping = false;
            if (!more)
                return false;
        } else if (l->length == LINE_MAX) {
            l->skipping = true;
        } else if (!l->skipping) {
            l->line[l->length++] = data[i];
        }
    }
    return true;
}

void list_end(list_t *l)
{
    if (l->length && !l->skipping)
        take(l);
    l->length = 0;
    l->skipping = false;
}

uint32_t list_hash(const list_t *l)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < l->used; i++)
        h = (h ^ (uint8_t)l->text[i]) * 16777619u;
    return h;
}
