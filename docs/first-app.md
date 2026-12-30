# Your first app

You will write a counter, run it in your browser, and turn it into a package for the Cardputer. You need Git, `make`, a C compiler, `python3` and [Node](https://nodejs.org) 20 or newer. A Cardputer is not needed until the last step.

<p>
  <img src="first-app/pictures/zero.png" width="240" alt="After step 1: a white 0 on dark green">
  <img src="first-app/pictures/ring-seven.png" width="240" alt="After step 4: the number 7 in a ring that is seven tenths full">
</p>

## 1. Put something on the screen

Get SumiOS, and make a folder for the app next to it:

```sh
git clone https://github.com/Arkazzae/SumiOS
mkdir tally
```

Save this as `tally/app.c`:

```c
#include <stdio.h>

#include "sumios.h"

typedef struct {
    int count;
} tally_t;

static void open(void *app, int64_t now)
{
    (void)app, (void)now;
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)key, (void)now;
    return false;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    tally_t *t = app;
    (void)now;
    char text[16];
    snprintf(text, sizeof text, "%d", t->count);
    gfx_number_style_t style = {GFX_FX(72), GFX_CENTER, false, {gfx_rgb(255, 255, 255), 255}};
    gfx_clear(s, gfx_rgb(16, 58, 42));
    gfx_number(s, GFX_FX(120), GFX_FX(94), text, &style);
    return OS_NEVER;
}

const os_app_t app_tally = {SUMIOS_API, sizeof(tally_t), open, close, key, draw};
```

Run it from the SumiOS folder:

```sh
cd SumiOS
node tools/sim/sim.mjs ../tally
```

```text
tally: http://localhost:4610
…/SumiOS/build/sim/tally/app runs as process 56354
built and started in 2015 ms
```

Open the address. The screen shows a white 0 on green. Leave the simulator running: from now on it builds and starts the app again each time you save.

The last line of the file is the app. The system finds four functions there and calls them when the app opens, a key moves, a picture is due and the app closes. `tally_t` is the app's memory. The system clears it before `open` and hands it to each function as `app`.

If it does not start:

- **`No file in … defines a const os_app_t`**: the last line of the listing is missing.
- **`AddressSanitizer: SEGV on unknown address 0x000000000000`**: one of the four functions is `NULL`. All four are required, even when they do nothing.
- **`There is no folder …`**: the path is wrong.
- **`An id has 1 to 15 lower case letters, digits and -`**: rename the folder.

## 2. Answer keys

Replace `key`:

```c
static bool key(void *app, const os_key_t *key, int64_t now)
{
    tally_t *t = app;
    (void)now;
    int step = key->code == OS_KEY_ENTER ? 1 : key->code == OS_KEY_BACKSPACE ? -1 : 0;
    if (!step)
        return false;
    if (key->kind != OS_RELEASE && t->count + step >= 0)
        t->count += step;
    return true;
}
```

Save, and click the screen in the browser so that keys go to the app. Enter counts up and Backspace down. Hold one and it repeats: a held key sends `OS_PRESS` once, then `OS_REPEAT`, and `OS_RELEASE` at the end. Without the check for `OS_RELEASE` every press would count twice.

Return `false` for a key you have no use for. Esc then closes the app, which is why this one needs no code for leaving. After Esc, **Open again** on the page starts it.

You did not ask for a new picture. The system draws after every key.

## 3. Remember the count

Close the app and open it again: the count is 0, because the app's memory is gone when it closes. Replace `open` and `close`:

```c
static void open(void *app, int64_t now)
{
    tally_t *t = app;
    (void)now;
    os_load("count", &t->count, sizeof t->count);
}

static void close(void *app)
{
    tally_t *t = app;
    os_save("count", &t->count, sizeof t->count);
}
```

The first time there is no value named `count`. `os_load` then leaves the variable as it was, which is 0. On the computer the value is kept in `build/sim/tally/values`. Delete that file while the simulator is stopped to start from nothing.

## 4. Make it move

A ring fills up with every count, and ten make it full. The app remembers the count before the last key and when the key came. `draw` works out from the time how far the ring has got. Add `MOVE` and `ring`, and replace the rest:

```c
enum { MOVE = 250000 }; /* Microseconds. */

typedef struct {
    int count, before;
    int64_t changed;
} tally_t;

static void open(void *app, int64_t now)
{
    tally_t *t = app;
    (void)now;
    os_load("count", &t->count, sizeof t->count);
    t->before = t->count;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    tally_t *t = app;
    int step = key->code == OS_KEY_ENTER ? 1 : key->code == OS_KEY_BACKSPACE ? -1 : 0;
    if (!step)
        return false;
    if (key->kind != OS_RELEASE && t->count + step >= 0) {
        t->before = t->count;
        t->count += step;
        t->changed = now;
    }
    return true;
}

/* How much of the ring `count` fills, in 1/65536 of a turn. Ten is a full ring. */
static int32_t ring(int count)
{
    return count ? ((count - 1) % 10 + 1) * 65536 / 10 : 0;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    tally_t *t = app;
    uint16_t white = gfx_rgb(255, 255, 255), green = gfx_rgb(80, 220, 140);
    int64_t past = now - t->changed < MOVE ? now - t->changed : MOVE;
    int32_t from = ring(t->before), to = ring(t->count);
    int32_t sweep = from + (int32_t)((to - from) * past / MOVE);

    char text[16];
    snprintf(text, sizeof text, "%d", t->count);
    gfx_number_style_t style = {GFX_FX(48), GFX_CENTER, false, {white, 255}};
    gfx_clear(s, gfx_rgb(16, 58, 42));
    gfx_arc(s, GFX_FX(120), GFX_FX(67), GFX_FX(54), GFX_FX(8), 0, 65536, (gfx_ink_t){white, 40});
    if (sweep)
        gfx_arc(s, GFX_FX(120), GFX_FX(67), GFX_FX(54), GFX_FX(8), 0, sweep,
                (gfx_ink_t){green, 255});
    gfx_number(s, GFX_FX(120), GFX_FX(84), text, &style);
    return past < MOVE ? now : OS_NEVER;
}
```

`draw` returns when it wants to be called next. `now` means the next frame, and `OS_NEVER` means after the next key. With `OS_NEVER` at the end, a finished app uses no power for drawing. To check, tick **Tint what changed** on the page: the screen stays untinted when nothing moves.

Because the position follows from the time and not from a count of frames, the ring takes 250 ms on a slow frame rate too.

## 5. Name it and give it an icon

Save this as `tally/app.json`:

```json
{
  "id": "tally",
  "name": "Tally",
  "version": "1.0.0",
  "summary": "Counts to ten, and on",
  "icon": "icon.svg"
}
```

The `id` belongs to the table in `app.c`: an app with the id `tally` has the table `app_tally`.

Save this as `tally/icon.svg`, four strokes:

```svg
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256">
<path d="M52 56L72 56L72 200L52 200Z M96 56L116 56L116 200L96 200Z M140 56L160 56L160 200L140 200Z M184 56L204 56L204 200L184 200Z"/>
</svg>
```

An icon is one path in a square of 256 units, with only `M`, `L`, `Q` and `Z` and whole numbers. [Icon and cover](guides/icon-and-cover.md) shows how to draw one and turn it into this form. The simulator does not show the icon.

## 6. Make the package

The device runs its own machine code, so this step needs another compiler: Xtensa GCC. Download the `xtensa-esp-elf-15.2.0_20251204` archive for your computer from [Espressif's release](https://github.com/espressif/crosstool-NG/releases/tag/esp-15.2.0_20251204), about 170 MB, and unpack it. Then, in the terminal you build in:

```sh
export PATH="$PATH:/where/you/unpacked/it/xtensa-esp-elf/bin"
```

Build from the SumiOS folder:

```sh check gcc
python3 tools/apps/build.py ../tally
```

```text
app           version   bytes  pages    code  constants  icon  cover  memory   block  needs
tally           1.0.0     …      1     …         …    41      0      16       0     46
```

The package is `build/apps/tally.app`, less than 1 KB. If the build stops instead:

- **`xtensa-esp32s3-elf-gcc is not on PATH`**: type the `export` line again. It counts only for one terminal.
- **`there is no const os_app_t app_…`**: the `id` in `app.json` and the name of the table do not match.
- **`error: 'open' defined but not used`**: every warning is an error here. The simulator only prints them, so look at its terminal first.

[Build errors](reference/build-errors.md) has the others.

## 7. Put it on the Cardputer

Copy `build/apps/tally.app` into the folder `apps` in the root of the microSD card, put the card in, and open the launcher. The app is there, and the first start copies it to the device's flash.

Your app is not one of the project's, so the device asks you first. Open **Settings → This device → Apps from outside SumiOS** and turn on **Allow these apps**. Then open the app, read the question and press `Enter`.

<img src="../tests/screens/outside-app-en.png" width="240" alt="The question before an app from outside SumiOS opens">

Your answer counts for this exact package. After a change build it again, copy it over the old file and allow it once more. While you work on an app you can turn off **Ask about new ones** in the same place.

Without taking the card out, you can send the app over the USB cable. On the device open **Settings → Portal → One file from a script**, then run this with the port of your Cardputer in place of `PORT`:

```sh
python3 tools/portal_usb/transfer.py PORT app ../tally
```

It builds the folder first. Compare the name and the six digits on both screens and press `Enter` on the device, which allows the app as well. The app goes straight to flash and waits in the launcher. This works for packages of up to 64,144 bytes. [USB transfer](../targets/s3/transfer.md) has the details.

## Next

- [Guides](README.md#write-an-app) for one task at a time: drawing, typing, files, sound, tests.
- [Reference](reference/README.md) for every function.
- [`apps/level`](../apps/level) and [`apps/metronome`](../apps/metronome), two small apps that are finished.

The files of this page are in [`docs/first-app`](first-app).
