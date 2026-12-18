/* Sound that goes on after the app is closed: radio stations, or music from the card.
 *
 * The system plays one list at a time for the whole device. An app hands it over and may close;
 * the home screen can pause it and go to the next track. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    OS_TRACKS_MAX = 32,
    OS_SOURCE_MAX = 511,   /* Bytes of an address or a path. */
    OS_TRACKS_TEXT = 4096, /* Bytes of all the texts of a list together, each with its end. */
    OS_SAYS_MAX = 127,     /* Bytes of what the stream says it plays. */
    OS_PICTURE_SIZE = 96,
};

/* 96 x 96 pixels in 16 colours, 4,640 bytes. Row by row, two pixels per byte, the even x in the
 * low nibble, like GFX_WHITE4. */
typedef struct {
    uint16_t colours[16]; /* RGB565. */
    uint8_t pixels[OS_PICTURE_SIZE * OS_PICTURE_SIZE / 2];
} os_picture_t;

typedef struct {
    const char *source; /* http://, https:// or a path on the card. MP3, or a list of streams. */
    const char *title;  /* Such as the name of the station. */
    const char *line;   /* Shown until the stream says what it plays, or NULL. */
    /* A constant of the app, or NULL: then the system draws the first letter of the title. */
    const os_picture_t *picture;
    uint16_t colour; /* RGB565, for the card. */
} os_track_t;

/* Plays the list from track `first`, and replaces whatever was playing, also from another app. The
 * system copies the texts, so the list may be built on the stack. The pictures stay where they are.
 * False when the list breaks a limit above, or the system has no memory for playing. */
bool os_play(const os_track_t *tracks, int count, int first);

typedef enum {
    OS_SILENT,   /* Stopped, or at the end of the list. */
    OS_STARTING, /* Connecting, or filling the buffer. */
    OS_PLAYING,
    OS_PAUSED,
    OS_WAITING, /* Lost the network or the stream, and tries again soon. */
    OS_BROKEN,  /* Gave up. `why` says why. */
} os_play_state_t;

typedef enum {
    OS_PLAY_FINE,
    OS_PLAY_NO_NETWORK,
    OS_PLAY_REFUSED, /* The server said no, or the file is not on the card. */
    OS_PLAY_NOT_MP3,
    OS_PLAY_NO_MEMORY,
} os_play_why_t;

typedef struct {
    uint8_t state; /* os_play_state_t */
    uint8_t why;   /* os_play_why_t, while waiting or broken. */
    uint8_t track;
    bool live;                  /* A stream: no length, no seeking. */
    uint32_t seconds, length;   /* Played of this track, and its length, 0 when not known. */
    char says[OS_SAYS_MAX + 1]; /* What the stream plays now, such as "Artist - Title", or "". */
} os_playing_t;

/* False when the list that plays is not this app's. */
bool os_playing(os_playing_t *out);

/* These act on this app's list only, and do nothing to another's. */
void os_pause(bool pause);           /* A stream paused for long starts again where it is live. */
void os_step(int by);                /* Next or previous, around the ends. */
void os_play_seek(uint32_t seconds); /* Within a file. */
void os_stop(void);

enum { OS_ALBUM_SIZE = 76 };
/* Opt-in only. For the calling app's current live track, send the artist and title in
 * expected->says to MusicBrainz and look up its front cover at Cover Art Archive.
 * Poll while visible. True when ready, copying OS_ALBUM_SIZE squared RGB565 pixels
 * into out if non-NULL. NULL expected cancels the lookup and releases its cache. */
bool os_play_album(const os_playing_t *expected, uint16_t *out);

/* Like os_play, with the smaller 16 KiB ring from the start. This leaves more
 * memory for another connection at the cost of buffering less audio. */
bool os_play_compact(const os_track_t *tracks, int count, int first);
