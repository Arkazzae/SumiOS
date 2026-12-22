# Sound

An app can beep, and it can start music that goes on without it.

<!-- frame
typedef struct { int count; bool failed; os_playing_t seen; int64_t ring; } state_t;
static void show(gfx_surface_t *s, const char *text) { }
-->

## Beep

```c
os_tone(1760, 30);
```

That is the sound of [Snake](../../apps/snake/app.c) eating: 1760 Hz for 30 ms. It uses 110 Hz for 300 ms for a crash. A tone starts at once and the call does not wait.

There is one tone at a time. For a melody, play the next note from `draw` when its time has come:

```c
static const uint16_t notes[] = {523, 659, 784, 1047};
int note = (int)((now - a->ring) / 150000);
if (note >= 4)
    return OS_NEVER;
os_tone(notes[note], 140);
return a->ring + (note + 1) * 150000LL;
```

Set `a->ring = now` in `key` to start it. A key pressed meanwhile draws again and restarts the note, so an app with other keys should remember the last note it played.

For an instrument, or for several notes at once, use [`os_notes`](../reference/devices.md#os_notes). It holds up to eight notes until you let them go, but only on the native build.

The user may have set the volume to 0, so show the event as well.

## Play files and streams

Hand over a list. The system plays it, shows it on the home screen, and goes on after your app has closed. It plays MP3 only.

```c
if (key->kind == OS_PRESS && key->code == OS_KEY_ENTER) {
    const os_track_t tracks[] = {
        {"/music/one.mp3", "One", "The Band", NULL, gfx_rgb(40, 90, 220)},
        {"/music/two.mp3", "Two", "The Band", NULL, gfx_rgb(40, 90, 220)},
    };
    a->failed = !os_play(tracks, 2, 0);
}
```

Start it from a key, never on your own when the app opens.

## Show what plays

Ask in `draw`. When the app opens again and its list still plays, it finds out the same way:

```c
if (!os_playing(&a->seen))
    return OS_NEVER; /* Nothing, or the list of another app. */
char line[40];
switch (a->seen.state) {
case OS_STARTING:
    show(s, "Connecting");
    break;
case OS_WAITING:
    show(s, "Lost the station, trying again");
    break;
case OS_BROKEN:
    show(s, a->seen.why == OS_PLAY_NO_NETWORK ? "No network" : "Cannot play this");
    break;
default:
    snprintf(line, sizeof line, "%u:%02u", (unsigned)a->seen.seconds / 60,
             (unsigned)a->seen.seconds % 60);
    show(s, line);
}
return now + 250000;
```

[`os_pause`](../reference/play.md#os_pause), [`os_step`](../reference/play.md#os_step) and [`os_play_seek`](../reference/play.md#os_play_seek) control the list, [`os_stop`](../reference/play.md#os_stop) ends it.

## Try it

The simulator plays tones and notes when you tick **Sound**. It does not play music: a file "lasts" 180 seconds, and a stream starts after 0.4 seconds. That is enough to check the screen. In a [test](test-an-app.md), `stage_tone()` gives the last tone and `stage_network(false)` cuts a stream off.

[Music](../../apps/music/app.c) plays from the card, [Radio](../../apps/radio/app.c) plays streams. Limits and states are in [Music and radio](../reference/play.md).
