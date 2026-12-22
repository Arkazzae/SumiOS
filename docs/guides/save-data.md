# Save data

When the user comes back, the app should be where they left it. Up to 1 KB per value goes into the system's store, anything larger or anything the user may want to copy goes on the [card](files.md).

<!-- frame
typedef struct { uint8_t version, bar, accent; uint16_t bpm; } saved_t;
typedef struct { int count; saved_t is; int score, best; bool over; char draft[200]; const char *notice; } state_t;
enum { VERSION = 1, BARS = 4, LEVELS = 9 };
static void build(uint8_t *world, size_t size, int level) { }
-->

## Settings

Keep what is saved in a structure of its own, with a version. [Metronome](../../apps/metronome/app.c) does it like this:

```c
typedef struct {
    uint8_t version, bar, accent;
    uint16_t bpm;
} saved_t;
```

Load it in `open` and trust nothing. The value may come from an older version of your app:

```c
saved_t was;
if (os_load("settings", &was, sizeof was) == sizeof was && was.version == VERSION &&
    was.bar < BARS && was.accent <= 1 && was.bpm >= 20 && was.bpm <= 300)
    a->is = was;
else
    a->is = (saved_t){VERSION, 2, 1, 96};
```

Save it in `close`:

```c
os_save("settings", &a->is, sizeof a->is);
```

When you add a field, raise `VERSION`. To keep the settings of users who update, check for the old size and version too, and copy what still fits.

## A high score

`close` does not run when the battery dies or the app crashes. Save what would hurt to lose at the moment it happens, as [Snake](../../apps/snake/app.c) does when a game ends:

```c
if (a->over && a->score > a->best) {
    a->best = a->score;
    os_save("best", &a->best, sizeof a->best);
}
```

Do not save in every frame. The value ends up in flash, which wears out, see [`os_save`](../reference/system.md#os_save) for when.

## When it cannot be saved

`os_save` returns `false` when there is no room. For a setting that hardly matters, ignore it. For something the user typed, say so and keep it on the screen:

```c
if (!os_save("draft", a->draft, strlen(a->draft)))
    a->notice = "Not saved: no room";
```

## A large game

48 KB of memory is enough for most games. A big map, or a picture put together in memory, can need more. A large app asks for a small state and one block of up to 200 KB. In its `os_app_t`, write `OS_LARGE(sizeof(game_t), 160 * 1024)` where `sizeof(game_t)` stood:

```c
typedef struct { uint8_t version, level; uint16_t x, y; } place_t;
typedef struct { place_t at; int64_t started; } game_t;

static void open(void *app, int64_t now)
{
    game_t *g = app;
    size_t size;
    uint8_t *world = os_memory(&size);
    place_t was;
    if (os_load("place", &was, sizeof was) == sizeof was && was.version == VERSION &&
        was.level < LEVELS)
        g->at = was;
    g->started = now;
    build(world, size, g->at.level); /* The same level gives the same world. */
}

static void close(void *app)
{
    game_t *g = app;
    g->at.version = VERSION;
    os_save("place", &g->at, sizeof g->at);
}
```

`close` has one second, and the block is gone after it. So save where the player is, and build the block again in `open`. If the player changes the block, such as a map they draw, write each change to the [card](files.md) when it happens, a piece in each `draw`. Then only the last piece is left for `close`.

The block is memory that the system uses for other things. While the game is open:

- Music stops, and does not come back by itself. [`os_notes`](../reference/devices.md#os_notes) and [`os_tone`](../reference/system.md#os_tone) still sound
- There is no network. A request answers `OS_OFFLINE`

Opening it can take a second, until the memory is free. Only the [native build](../../targets/s3/README.md) opens a large app, the release system refuses it. The reference has [every answer](../reference/app.md#os_memory).

## Times

`now` starts again when the device restarts. Save the time of day instead, from [`os_time`](../reference/system.md#os_time), if you need to know how long the app was away. [Clock](../../apps/clock/app.c) saves both and compares them in `open`, so its timer survives a restart.

## Test it

In the simulator, leave the app with Esc or F1 and press **Open again**. The values are in `build/sim/<app>/values`. To be a new user again, stop the simulator, delete that file and start it. For what happens without room, `stage_values_full(true)` in a [test](test-an-app.md) makes every `os_save` fail.

The exact rules are at [`os_save`](../reference/system.md#os_save) and [`os_load`](../reference/system.md#os_load).
