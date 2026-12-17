/* The entries of an .m3u or .pls list, and text from strangers made safe to show.
 *
 * Needs only the C library, so an app can compile playlist.c into itself. People write these
 * files by hand: any line ends, a byte order mark or none, UTF-8 or Latin-1, spaces anywhere. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *text;
    size_t size, at;
} player_list_t;

/* `text` is the whole file, or as much of it as was read, and stays the caller's. */
void player_list_open(player_list_t *l, const char *text, size_t size);

/* The next entry whose address starts with http:// or https:// and fits `url`. Its name, from
 * #EXTINF in m3u or TitleN in pls, goes to `name` as player_text makes it, "" when there is none.
 * False after the last. */
bool player_list_next(player_list_t *l, char *url, size_t url_size, char *name, size_t name_size);

/* Writes `size` bytes of `in`, up to a zero, as text that can be shown: valid UTF-8 when it is,
 * Windows-1252 otherwise, \uXXXX escapes decoded, control characters as spaces, spaces at both
 * ends taken off. Cut at a whole character to fit `out_size`, ended with a zero. Returns the
 * length. */
size_t player_text(char *out, size_t out_size, const char *in, size_t size);
