#include "player/icy.h"

#include <string.h>

#include "player/playlist.h"

static const char key[] = "StreamTitle='";

void player_icy_start(player_icy_t *s, uint32_t every)
{
    memset(s, 0, sizeof *s);
    s->every = s->left = every;
}

/* The title ends at the first "';". Without one it was cut short, and ends with the text. */
static void finish(player_icy_t *s)
{
    char said[OS_SAYS_MAX + 1];
    size_t end = 0, n = 0;
    while (end < s->raw_length && s->raw[end])
        end++;
    while (n < end && !(s->raw[n] == '\'' && n + 1 < end && s->raw[n + 1] == ';'))
        n++;
    n -= n == end && n && s->raw[n - 1] == '\'';
    player_text(said, sizeof said, s->raw, n);
    if (!strcmp(said, "_"))
        *said = 0;
    if (strcmp(said, s->says)) {
        strcpy(s->says, said);
        s->fresh = true;
    }
}

static void text(player_icy_t *s, char c)
{
    if (s->taking) {
        if (s->raw_length < PLAYER_RAW_MAX)
            s->raw[s->raw_length++] = c;
    } else if (c == key[s->match]) {
        s->taking = ++s->match == sizeof key - 1;
    } else {
        s->match = c == key[0];
    }
}

size_t player_icy_strip(player_icy_t *s, uint8_t *data, size_t size)
{
    if (!s->every)
        return size;
    size_t out = 0;
    for (size_t i = 0; i < size;) {
        if (s->left) {
            size_t n = size - i < s->left ? size - i : s->left;
            memmove(data + out, data + i, n);
            out += n;
            i += n;
            s->left -= (uint32_t)n;
            continue;
        }
        if (!s->block) {
            s->meta = (uint16_t)(data[i++] * 16);
            s->block = true;
            s->taking = false;
            s->match = 0;
            s->raw_length = 0;
        } else if (s->meta) {
            text(s, (char)data[i++]);
            s->meta--;
        }
        if (s->block && !s->meta) {
            if (s->taking)
                finish(s);
            s->block = false;
            s->left = s->every;
        }
    }
    return out;
}
