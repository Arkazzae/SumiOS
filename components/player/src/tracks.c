#include "player/tracks.h"

#include <string.h>

static bool starts(const char *s, const char *word)
{
    for (; *word; s++, word++)
        if ((*s >= 'A' && *s <= 'Z' ? *s | 32 : *s) != *word)
            return false;
    return true;
}

static bool stream(const char *source)
{
    return starts(source, "http://") || starts(source, "https://");
}

/* Bytes the texts of the list take, with their ends, or 0 when it breaks a limit. */
static size_t measure(const os_track_t *tracks, int count)
{
    size_t total = 0;
    if (!tracks || count < 1 || count > OS_TRACKS_MAX)
        return 0;
    for (int i = 0; i < count; i++) {
        const os_track_t *k = &tracks[i];
        if (!k->source || !k->title || (!stream(k->source) && *k->source != '/'))
            return 0;
        size_t source = strlen(k->source);
        if (source > OS_SOURCE_MAX)
            return 0;
        total += source + strlen(k->title) + (k->line ? strlen(k->line) + 1 : 0) + 2;
    }
    return total <= OS_TRACKS_TEXT ? total : 0;
}

static const char *keep(char **at, const char *text)
{
    if (!text)
        return NULL;
    size_t n = strlen(text) + 1;
    memcpy(*at, text, n);
    *at += n;
    return *at - n;
}

bool player_tracks_copy(player_tracks_t *t, const os_track_t *tracks, int count)
{
    if (!measure(tracks, count))
        return false;
    char *at = t->text;
    t->count = (uint8_t)count;
    t->live = 0;
    for (int i = 0; i < count; i++) {
        os_track_t *k = &t->list[i];
        *k = tracks[i];
        k->source = keep(&at, tracks[i].source);
        k->title = keep(&at, tracks[i].title);
        k->line = keep(&at, tracks[i].line);
        t->live |= (uint32_t)stream(k->source) << i;
    }
    return true;
}

void player_picture(const os_picture_t *p, uint16_t *to, size_t stride)
{
    const uint8_t *from = p->pixels;
    for (int y = 0; y < OS_PICTURE_SIZE; y++, to += stride)
        for (int x = 0; x < OS_PICTURE_SIZE; x += 2, from++) {
            to[x] = p->colours[*from & 15];
            to[x + 1] = p->colours[*from >> 4];
        }
}
