#include "player/playlist.h"

#include <stdint.h>
#include <string.h>

/* Windows-1252 from 0x80 to 0x9F, which Latin-1 leaves to control characters. 0 is unused. */
static const uint16_t windows[32] = {
    0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
    0x2039, 0x0152, 0,      0x017D, 0,      0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
    0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178,
};

/* The length of the UTF-8 character at `s`, 0 if it is not a valid one or does not end in time. */
static size_t utf8(const uint8_t *s, size_t n, uint32_t *c)
{
    static const uint32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
    size_t len = s[0] < 0x80   ? 1
                 : s[0] < 0xC2 ? 0
                 : s[0] < 0xE0 ? 2
                 : s[0] < 0xF0 ? 3
                 : s[0] < 0xF5 ? 4
                               : 0;
    if (!len || len > n)
        return 0;
    uint32_t v = len == 1 ? s[0] : s[0] & (0x7F >> len);
    for (size_t i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80)
            return 0;
        v = v << 6 | (s[i] & 0x3F);
    }
    if (v < least[len] || v > 0x10FFFF || (v >= 0xD800 && v < 0xE000))
        return 0;
    *c = v;
    return len;
}

/* Valid UTF-8, maybe cut inside its last character. A lone lead byte at the end is taken as
 * Latin-1 unless an earlier character already showed that the text is UTF-8. */
static bool is_utf8(const uint8_t *s, size_t n)
{
    bool wide = false;
    uint32_t c;
    for (size_t i = 0; i < n;) {
        size_t len = utf8(s + i, n - i, &c);
        if (!len) {
            size_t want = s[i] < 0xC2 ? 0 : s[i] < 0xE0 ? 2 : s[i] < 0xF0 ? 3 : s[i] < 0xF5 ? 4 : 0;
            if (n - i >= want)
                return false;
            for (size_t k = i + 1; k < n; k++)
                if ((s[k] & 0xC0) != 0x80)
                    return false;
            return wide || n - i > 1;
        }
        wide |= len > 1;
        i += len;
    }
    return true;
}

static int hex(const char *s)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char d = s[i];
        int x = d >= '0' && d <= '9'                 ? d - '0'
                : (d | 32) >= 'a' && (d | 32) <= 'f' ? (d | 32) - 'a' + 10
                                                     : -1;
        if (x < 0)
            return -1;
        v = v << 4 | x;
    }
    return v;
}

/* A \uXXXX escape, or a pair of them for a character beyond 0xFFFF. Returns its length. */
static size_t escape(const char *s, size_t n, uint32_t *c)
{
    int v = n >= 6 && s[0] == '\\' && s[1] == 'u' ? hex(s + 2) : -1;
    if (v < 0)
        return 0;
    if (v >= 0xD800 && v < 0xDC00 && n >= 12 && s[6] == '\\' && s[7] == 'u') {
        int low = hex(s + 8);
        if (low >= 0xDC00 && low < 0xE000) {
            *c = 0x10000 + ((uint32_t)(v - 0xD800) << 10) + (uint32_t)(low - 0xDC00);
            return 12;
        }
    }
    *c = v >= 0xD800 && v < 0xE000 ? 0xFFFD : (uint32_t)v;
    return 6;
}

static size_t encode(uint32_t c, char *out)
{
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    size_t n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (size_t i = n - 1; i > 0; i--, c >>= 6)
        out[i] = (char)(0x80 | (c & 0x3F));
    out[0] = (char)((0xF00 >> n) | c);
    return n;
}

size_t player_text(char *out, size_t out_size, const char *in, size_t size)
{
    const uint8_t *s = (const uint8_t *)in;
    size_t n = 0, o = 0;
    while (n < size && s[n])
        n++;
    bool wide = is_utf8(s, n);
    for (size_t i = 0, len; i < n && out_size; i += len) {
        uint32_t c = s[i];
        if (!(len = escape(in + i, n - i, &c))) {
            len = 1;
            if (c >= 0x80 && wide && !(len = utf8(s + i, n - i, &c)))
                break; /* Cut inside the last character. */
            if (c >= 0x80 && !wide)
                c = c < 0xA0 ? windows[c - 0x80] : c;
        }
        if (!c || c == 0xFEFF)
            continue;
        if (c < 0x20 || (c >= 0x7F && c < 0xA0))
            c = ' ';
        if (c == ' ' && !o)
            continue;
        char bytes[4];
        size_t k = encode(c, bytes);
        if (o + k >= out_size)
            break;
        memcpy(out + o, bytes, k);
        o += k;
    }
    while (o && out[o - 1] == ' ')
        o--;
    if (out_size)
        out[o] = 0;
    return o;
}

/* --- Lists --- */

static bool space(char c)
{
    return c == ' ' || c == '\t';
}

/* The next line without its end and the spaces around it, also an empty one. */
static bool next_line(player_list_t *l, const char **line, size_t *n)
{
    const char *t = l->text;
    if (l->at >= l->size)
        return false;
    if (!l->at && l->size >= 3 && !memcmp(t, "\xEF\xBB\xBF", 3))
        l->at = 3;
    size_t a = l->at, b = a;
    while (b < l->size && t[b] != '\n' && t[b] != '\r')
        b++;
    l->at = b + 1;
    while (a < b && space(t[a]))
        a++;
    while (b > a && space(t[b - 1]))
        b--;
    *line = t + a;
    *n = b - a;
    return true;
}

static bool starts(const char *s, size_t n, const char *word)
{
    size_t k = strlen(word);
    if (n < k)
        return false;
    for (size_t i = 0; i < k; i++)
        if ((s[i] | 32) != word[i])
            return false;
    return true;
}

/* `word` with a number and "=", such as File12=. Returns the number, -1 if it is not one, and
 * leaves the value in *s and *n. */
static long numbered(const char **s, size_t *n, const char *word)
{
    size_t i = strlen(word);
    long v = 0;
    if (!starts(*s, *n, word) || i >= *n || (*s)[i] < '0' || (*s)[i] > '9')
        return -1;
    for (; i < *n && (*s)[i] >= '0' && (*s)[i] <= '9'; i++)
        v = v < 100000000 ? v * 10 + ((*s)[i] - '0') : v;
    while (i < *n && space((*s)[i]))
        i++;
    if (i >= *n || (*s)[i] != '=')
        return -1;
    for (i++; i < *n && space((*s)[i]); i++)
        ;
    *s += i;
    *n -= i;
    return v;
}

static bool address(const char *s, size_t n)
{
    if (!starts(s, n, "http://") && !starts(s, n, "https://"))
        return false;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)s[i] <= ' ' || (unsigned char)s[i] >= 0x7F)
            return false;
    return n > (s[4] == ':' ? 7u : 8u);
}

/* The name after the first comma outside quotes of an #EXTINF line. */
static void extinf(const char **s, size_t *n)
{
    bool quoted = false;
    size_t i = 8;
    for (; i < *n && (quoted || (*s)[i] != ','); i++)
        quoted ^= (*s)[i] == '"';
    i += i < *n;
    *s += i;
    *n -= i;
}

static void pls_title(const player_list_t *l, long number, const char **name, size_t *size)
{
    player_list_t all = {l->text, l->size, 0};
    const char *s;
    size_t n;
    while (next_line(&all, &s, &n))
        if (numbered(&s, &n, "title") == number) {
            *name = s;
            *size = n;
            return;
        }
}

void player_list_open(player_list_t *l, const char *text, size_t size)
{
    *l = (player_list_t){text, size, 0};
}

bool player_list_next(player_list_t *l, char *url, size_t url_size, char *name, size_t name_size)
{
    const char *s, *title = NULL;
    size_t n, title_size = 0;
    while (next_line(l, &s, &n)) {
        if (!n)
            continue;
        if (*s == '#') {
            if (starts(s, n, "#extinf:")) {
                extinf(&s, &n);
                title = s;
                title_size = n;
            }
            continue;
        }
        long number = numbered(&s, &n, "file");
        if (number >= 0) {
            title = NULL;
            pls_title(l, number, &title, &title_size);
        }
        if (address(s, n) && n < url_size) {
            memcpy(url, s, n);
            url[n] = 0;
            player_text(name, name_size, title ? title : "", title_size);
            return true;
        }
        title = NULL;
    }
    return false;
}
