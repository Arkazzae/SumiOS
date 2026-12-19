#include "album.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

static bool letter(unsigned c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

/* No user-supplied URL, credentials or search syntax. Keep only words and a few common
 * punctuation marks, encoded as data inside two fixed phrase queries. */
static bool phrase(char *out, const char *from, const char *end)
{
    static const char digits[] = "0123456789ABCDEF";
    bool word = false;
    size_t run = 0;
    while (from < end) {
        unsigned c = (unsigned char)*from++;
        if (letter(c) || (c >= 'A' && c <= 'Z')) {
            /* Skip opaque tokens and labels commonly used for credentials. */
            if (++run > 24)
                return false;
            if (run == 1) {
                static const char *const labels[] = {"password", "token", "bearer", "apikey",
                                                     "api key", "secret", "authorization"};
                for (size_t i = 0; i < sizeof labels / sizeof labels[0]; i++)
                    if (!strncasecmp(from - 1, labels[i], strlen(labels[i])))
                        return false;
            }
            *out++ = (char)c;
            word = true;
            continue;
        }
        run = 0;
        if (c == '.' && from < end && *from != ' ' && *from != '.')
            return false; /* Bare domains and numeric addresses. */
        if (c >= 128)
            word = true;
        else if (!strchr(" .,'()-&!", c))
            return false;
        *out++ = '%';
        *out++ = digits[c >> 4];
        *out++ = digits[c & 15];
    }
    *out = 0;
    return word;
}

bool album_query(char url[ALBUM_URL], const char *says)
{
    const char *split = strstr(says, " - ");
    size_t n = strlen(says);
    if (!split || n >= OS_SAYS_MAX || strstr(says, "://") || strstr(says, "www."))
        return false;
    char artist[3 * OS_SAYS_MAX + 1], title[3 * OS_SAYS_MAX + 1];
    if (!phrase(artist, says, split) || !phrase(title, split + 3, says + n))
        return false;
    int len = snprintf(url, ALBUM_URL,
                       "https://musicbrainz.org/ws/2/recording?query=artist%%3A%%22%s%%22"
                       "%%20AND%%20recording%%3A%%22%s%%22%%20AND%%20status%%3Aofficial"
                       "%%20AND%%20NOT%%20comment%%3A%%28karaoke%%20OR%%20live%%20OR%%20remix%%29"
                       "&fmt=json&limit=1", artist, title);
    return len > 0 && len < ALBUM_URL;
}

bool album_redirect(const char *url)
{
    if (strncmp(url, "https://", 8) || strlen(url) >= ALBUM_URL)
        return false;
    const char *host = url + 8, *path = strchr(host, '/');
    if (!path || path - host < 11 || memcmp(path - 11, "archive.org", 11) ||
        (path - host > 11 && path[-12] != '.'))
        return false;
    for (const char *p = host; p < path; p++)
        if (!letter((unsigned char)*p) && *p != '-' && *p != '.')
            return false;
    for (const char *p = path; *p; p++)
        if (!letter((unsigned char)*p) && !strchr("/_-.", *p))
            return false;
    return strstr(path, "/mbid-") && !strstr(path, "..") &&
           strlen(path) >= 13 && !strcmp(path + strlen(path) - 13, "_thumb250.jpg");
}

static bool event(void *arg, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    album_search_t *s = arg;
    if (kind != JSON_STRING || n != 36 || j->depth != 6 || strcmp(j->key[1], "recordings") ||
        j->index[2] || strcmp(j->key[3], "releases") || strcmp(j->key[5], "release-group") ||
        strcmp(j->key[6], "id"))
        return true;
    for (int i = 0; i < 36; i++) {
        bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? text[i] != '-' : !letter((unsigned char)text[i]) || text[i] > 'f')
            return false;
    }
    memcpy(s->group, text, 37);
    return false;
}

void album_start(album_search_t *s)
{
    *s = (album_search_t){0};
    json_start(&s->json, event, s);
}

bool album_feed(album_search_t *s, const void *bytes, size_t n)
{
    return json_feed(&s->json, bytes, n);
}

player_event_t album_pressure(bool live, bool busy, int64_t released, int64_t now)
{
    /* The idle task reclaims a deleted task's stack after the worker releases its lock. */
    bool transient = busy || (released && now - released < PLAYER_GAP_US);
    return live && transient ? PLAYER_LOST : PLAYER_NO_MEMORY;
}
