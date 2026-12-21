# Music and radio

[`sumios/play.h`](../../sdk/include/sumios/play.h). The system plays a list, which goes on after the app has closed. There is one list for the whole device. It shows on the home screen, where the user can pause it and step.

<!-- frame
typedef struct { int count; bool failed; uint32_t length; os_playing_t seen; uint16_t cover[OS_ALBUM_SIZE * OS_ALBUM_SIZE]; } state_t;
-->

It plays MP3 only, from the card or from an `http://` or `https://` stream, also one behind an `.m3u` or `.pls` list. In the simulator nothing is loaded: a stream starts after 0.4 s, and a file lasts 180 s.

Every function acts only on the list of the app that calls it. Start music from a key, never on your own when the app opens.

## os_track_t

```c type
typedef struct {
    const char *source;
    const char *title;
    const char *line;
    const os_picture_t *picture;
    uint16_t colour;
} os_track_t;
```

- `source`: `http://`, `https://`, or a path that starts with `/`. At most `OS_SOURCE_MAX` (511) bytes.
- `title`: required.
- `line`: shown until the stream says what it plays. `NULL` for none.
- `picture`: has to be a `const` in the app. `NULL`, or a picture in the app's memory, shows the first letter of the title on `colour`. The native build shows the picture only while the app is open.
- `colour`: RGB565.

## os_picture_t

```c type
typedef struct {
    uint16_t colours[16];
    uint8_t pixels[OS_PICTURE_SIZE * OS_PICTURE_SIZE / 2];
} os_picture_t;
```

A picture of `OS_PICTURE_SIZE` (96) pixels a side in 16 RGB565 colours, 4,640 bytes. Rows run from the top, two pixels to a byte, the left one in the low four bits.

## os_play

```c
bool os_play(const os_track_t *tracks, int count, int first);
```

Plays a list from track `first`, and replaces what played before, also another app's.

- `count`: 1 to `OS_TRACKS_MAX` (32).
- `first`: 0 to `count - 1`.

The system copies the list and its texts, so both may be on the stack. All texts together take at most `OS_TRACKS_TEXT` (4096) bytes, with one more for the end of each.

**Returns** `true` when the list is accepted. It has not started yet: watch [`os_playing`](#os_playing). `false`: the list breaks one of these limits, or there is no memory. What played before goes on then. The native build refuses streams unless it is built with its network.

```c
const os_track_t tracks[] = {
    {"/music/one.mp3", "One", "The Band", NULL, gfx_rgb(40, 90, 220)},
    {"https://stream.example/radio", "Radio", NULL, NULL, gfx_rgb(220, 60, 60)},
};
a->failed = !os_play(tracks, 2, 0);
```

## os_play_compact

```c
bool os_play_compact(const os_track_t *tracks, int count, int first);
```

Like [`os_play`](#os_play), but it buffers 16 KB instead of 32 KB. Use it when the app needs memory for something else while a stream plays, such as [`os_play_album`](#os_play_album). A weak network interrupts it sooner. **Interface 4** and later.

## os_playing_t

```c type
typedef struct {
    uint8_t state;
    uint8_t why;
    uint8_t track;
    bool live;
    uint32_t seconds, length;
    char says[OS_SAYS_MAX + 1];
} os_playing_t;
```

- `track`: from 0, its place in the list.
- `live`: the track is a stream.
- `seconds`: played so far. `length`: of the file, 0 for a stream and while it is not known.
- `says`: what the stream says it plays, often `Artist - Title`, or an empty text.

| `state` | Meaning |
| --- | --- |
| `OS_SILENT` (0) | Stopped, or the list has ended |
| `OS_STARTING` (1) | Connecting, or filling the buffer |
| `OS_PLAYING` (2) | |
| `OS_PAUSED` (3) | |
| `OS_WAITING` (4) | The stream was lost. It tries again after 2 s, then 4 s, up to 64 s |
| `OS_BROKEN` (5) | It gave up, `why` says why |

| `why` | Meaning |
| --- | --- |
| `OS_PLAY_FINE` (0) | |
| `OS_PLAY_NO_NETWORK` (1) | No connection, after about 6 minutes of trying |
| `OS_PLAY_REFUSED` (2) | The server said no, or the file is missing |
| `OS_PLAY_NOT_MP3` (3) | |
| `OS_PLAY_NO_MEMORY` (4) | |

A file that cannot be played is skipped. The state is `OS_BROKEN` only when every file failed.

## os_playing

```c
bool os_playing(os_playing_t *out);
```

Gives what this app's list is doing.

**Returns** `false` when no list plays or another app started it, and leaves `out` alone. Ask in `draw`, a few times a second while the state is on the screen.

```c
if (!os_playing(&a->seen))
    return OS_NEVER;
return now + 250000;
```

## os_pause

```c
void os_pause(bool pause);
```

Pauses or resumes. A paused stream stays connected for 10 s. After that it connects again and goes on live. `os_pause(false)` also starts a list that has ended or broken off, from the current track.

## os_step

```c
void os_step(int by);
```

Moves by a number of tracks and plays: 1 for the next, -1 for the one before. It wraps around at both ends. The new track opens 300 ms after the last step, so several quick steps connect only once.

## os_play_seek

```c
void os_play_seek(uint32_t seconds);
```

Goes to a place in a file, in seconds from its start. Nothing happens for a stream, or when the list has ended or is broken.

## os_stop

```c
void os_stop(void);
```

Ends the list and gives its memory back. `os_playing` is `false` from then on. The card on the home screen goes away.

## os_play_album

```c
bool os_play_album(const os_playing_t *expected, uint16_t *out);
```

Looks up the cover of the song a stream says it plays.

**It sends the artist and title to MusicBrainz and the Cover Art Archive.** Ask the user first and keep it off until they agree, as [`apps/radio`](../../apps/radio/app.c) does.

- `expected`: what `os_playing` gave. The track and `says` have to be those that play now, in state `OS_PLAYING`. `NULL` cancels and frees the cover.
- `out`: room for `OS_ALBUM_SIZE` (76) × 76 pixels in RGB565, 11,552 bytes, or `NULL` to only ask whether it is ready.

**Returns** `true` once the cover is there. `false` while it loads, when none was found, or when there is no memory for it. Call it again from `draw` while the song is on the screen. **Interface 4** and later. In the simulator it is always `false`.

```c
if (a->seen.live && a->seen.says[0] && os_play_album(&a->seen, a->cover))
    gfx_image(s, &(gfx_image_t){a->cover, 76, 76, 76}, 20, 20, GFX_FX(8));
```
