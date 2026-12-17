#include "player/http.h"

#include <string.h>

#include "player/playlist.h"

enum { SIZE, EXTENSION, DATA, DATA_END, TRAILER, OVER };

/* Whether `s` of `n` bytes starts with `word`, which is lower case, ignoring the case of `s`. */
static bool starts(const char *s, size_t n, const char *word)
{
    size_t k = strlen(word);
    if (n < k)
        return false;
    for (size_t i = 0; i < k; i++)
        if ((s[i] >= 'A' && s[i] <= 'Z' ? s[i] | 32 : s[i]) != word[i])
            return false;
    return true;
}

static bool is(const char *s, size_t n, const char *word)
{
    return n == strlen(word) && starts(s, n, word);
}

static player_type_t type_of(const char *s, size_t n)
{
    static const char *const mp3[] = {"audio/mpeg",   "audio/mp3",   "audio/mpeg3",
                                      "audio/x-mpeg", "audio/x-mp3", "audio/mpg"};
    static const char *const list[] = {"audio/x-mpegurl", "audio/mpegurl", "audio/x-scpls",
                                       "audio/scpls", "application/pls+xml"};
    size_t k = 0;
    while (k < n && s[k] != ';' && s[k] != ' ')
        k++;
    for (size_t i = 0; i < sizeof mp3 / sizeof *mp3; i++)
        if (is(s, k, mp3[i]))
            return PLAYER_TYPE_MP3;
    for (size_t i = 0; i < sizeof list / sizeof *list; i++)
        if (is(s, k, list[i]))
            return PLAYER_TYPE_LIST;
    return !k || is(s, k, "application/octet-stream") ? PLAYER_TYPE_UNKNOWN : PLAYER_TYPE_OTHER;
}

static uint32_t number(const char *s, size_t n)
{
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9' || v > PLAYER_METAINT_MAX)
            return 0;
        v = v * 10 + (uint32_t)(s[i] - '0');
    }
    return v <= PLAYER_METAINT_MAX ? v : 0;
}

static void status(player_http_t *h, const char *s, size_t n)
{
    size_t i = starts(s, n, "icy ") ? 4 : starts(s, n, "http/") ? 5 : 0;
    if (i == 5)
        while (i < n && s[i] != ' ')
            i++;
    while (i < n && s[i] == ' ')
        i++;
    if (!i || i + 3 > n || (i + 3 < n && s[i + 3] != ' '))
        return;
    uint32_t v = number(s + i, 3);
    h->status = v >= 100 && v <= 599 ? (uint16_t)v : 0;
}

static void header(player_http_t *h, const char *s, size_t n)
{
    const char *colon = memchr(s, ':', n);
    if (!colon)
        return;
    size_t k = (size_t)(colon - s), a = k + 1;
    while (k && s[k - 1] == ' ')
        k--;
    while (a < n && (s[a] == ' ' || s[a] == '\t'))
        a++;
    while (n > a && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        n--;
    const char *v = s + a;
    n -= a;
    if (is(s, k, "content-type"))
        h->type = (uint8_t)type_of(v, n);
    else if (is(s, k, "icy-metaint"))
        h->metaint = number(v, n);
    else if (is(s, k, "icy-name"))
        player_text(h->name, sizeof h->name, v, n);
    else if (is(s, k, "content-length"))
        h->sized = (h->left = number(v, n)) > 0; /* Above PLAYER_METAINT_MAX: not known. */
    else if (is(s, k, "transfer-encoding"))
        h->chunked = n >= 7 && starts(v + n - 7, 7, "chunked");
    else if (is(s, k, "location") && n < sizeof h->location) {
        memcpy(h->location, v, n);
        h->location[n] = 0;
    }
}

void player_http_start(player_http_t *h)
{
    memset(h, 0, sizeof *h);
}

size_t player_http_head(player_http_t *h, const uint8_t *in, size_t size)
{
    size_t i = 0;
    while (i < size && !h->done && !h->bad) {
        char c = (char)in[i++];
        if (++h->total > PLAYER_HEAD_MAX) {
            h->bad = true;
            break;
        }
        if (c != '\n') {
            h->line[h->length < PLAYER_LINE_MAX ? h->length : PLAYER_LINE_MAX - 1] = c;
            h->length += h->length <= PLAYER_LINE_MAX;
            continue;
        }
        size_t n = h->length;
        h->length = 0;
        if (n > PLAYER_LINE_MAX) {
            h->bad |= !h->status; /* A status line that long is not one. */
            continue;
        }
        n -= n && h->line[n - 1] == '\r';
        if (!h->status) {
            status(h, h->line, n);
            h->bad = !h->status;
        } else if (!n) {
            h->done = true;
            if (h->chunked) /* Content-Length means nothing then. */
                h->left = h->sized = 0;
        } else {
            header(h, h->line, n);
        }
    }
    return i;
}

static int hex(unsigned c)
{
    return c >= '0' && c <= '9'                 ? (int)c - '0'
           : (c | 32) >= 'a' && (c | 32) <= 'f' ? (int)(c | 32) - 'a' + 10
                                                : -1;
}

static void size_line(player_http_t *h)
{
    h->bad = !h->digits;
    h->chunk = h->left ? DATA : TRAILER;
    h->digits = false;
    h->blank = true;
}

/* One byte of the framing between chunks. */
static void frame(player_http_t *h, unsigned c)
{
    int x = hex(c);
    switch (h->chunk) {
    case SIZE:
        if (x >= 0 && h->left < 1u << 27) {
            h->left = h->left << 4 | (unsigned)x;
            h->digits = true;
        } else if (c == '\n') {
            size_line(h);
        } else {
            h->bad = c != ';' && c != ' ' && c != '\t' && c != '\r';
            h->chunk = EXTENSION;
        }
        break;
    case EXTENSION:
        if (c == '\n')
            size_line(h);
        break;
    case DATA_END:
        h->bad = c != '\r' && c != '\n';
        h->chunk = c == '\n' ? SIZE : DATA_END;
        break;
    case TRAILER: /* Ends with an empty line. */
        if (c == '\n')
            h->chunk = h->blank ? OVER : TRAILER;
        h->over = h->chunk == OVER;
        h->blank = c == '\n' || (h->blank && c == '\r');
        break;
    }
}

size_t player_http_body(player_http_t *h, uint8_t *data, size_t size)
{
    if (!h->chunked && h->sized) {
        size = size < h->left ? size : h->left;
        h->left -= (uint32_t)size;
        h->over = !h->left;
    }
    if (!h->chunked)
        return size;
    size_t out = 0;
    for (size_t i = 0; i < size && !h->bad && h->chunk != OVER;) {
        if (h->chunk != DATA) {
            frame(h, data[i++]);
            continue;
        }
        size_t n = size - i < h->left ? size - i : h->left;
        memmove(data + out, data + i, n);
        out += n;
        i += n;
        h->left -= (uint32_t)n;
        h->chunk = h->left ? DATA : DATA_END;
    }
    return out;
}

static bool follows(const char *to, bool secure)
{
    size_t n = strlen(to);
    return starts(to, n, "https://") ? n > 8 : !secure && starts(to, n, "http://") && n > 7;
}

player_event_t player_http_verdict(const player_http_t *h, bool secure)
{
    unsigned s = h->status;
    if (h->bad || !h->done)
        return PLAYER_LOST;
    if (s == 301 || s == 302 || s == 303 || s == 307 || s == 308)
        return follows(h->location, secure) ? PLAYER_MOVED : PLAYER_REFUSED;
    if (s >= 500 || s == 408 || s == 429)
        return PLAYER_LOST;
    if (s < 200 || s > 299)
        return PLAYER_REFUSED;
    return h->type == PLAYER_TYPE_OTHER ? PLAYER_NOT_MP3 : PLAYER_TICK;
}
