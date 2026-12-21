# Apps and sources

Writing an app works today, on a computer. Packages and sources are the plan, and their format is not final.

## Writing an app

An app includes [`sumios.h`](../sdk/include/sumios.h) and fills in one table. This one counts how often Enter is pressed:

```c
#include <stdio.h>
#include <string.h>

#include "sumios.h"

typedef struct {
    int count;
} counter_t;

static void open(void *app, int64_t now)
{
    counter_t *c = app;
    (void)now;
    os_load("count", &c->count, sizeof c->count);
}

static void close(void *app)
{
    counter_t *c = app;
    os_save("count", &c->count, sizeof c->count);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    counter_t *c = app;
    (void)now;
    if (key->code != OS_KEY_ENTER)
        return false;
    c->count += key->kind == OS_PRESS;
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    counter_t *c = app;
    char text[16];
    (void)now;
    snprintf(text, sizeof text, "%d", c->count);
    gfx_clear(s, gfx_rgb(0x10, 0x3A, 0x2A));
    gfx_number_style_t style = {GFX_FX(72), GFX_CENTER, false, {0xFFFF, 255}};
    gfx_number(s, GFX_FX(120), GFX_FX(90), text, &style);
    return OS_NEVER;
}

const os_app_t app_counter = {SUMIOS_API, sizeof(counter_t), open, close, key, draw};
```

- **State lives in the app's memory.** The system clears it, passes it to every function and takes it back. An app has no global variables that change, and it does not call `malloc`.
- **The picture stays.** `draw()` finds what it drew last time, so it can draw only the part that changed. It returns when it wants to draw next, and the device rests until then. Only columns that changed are sent to the panel, so an app that writes pixels itself marks them with `gfx_surface_dirty`.
- **Movement follows the time.** Compute positions from `now`. An animation then has the same speed when a frame is late.
- **Esc leaves.** Return `false` for keys the app has no use for. When it has several screens, Esc goes back one, and from the first one it leaves.
- **Save as you go.** Leaving an app closes it. The next time it should be where it was. `os_save` says false when the store is full, and `os_forget` takes a value away.
- From the C library an app can use `string.h`, `math.h`, `snprintf`, and the number, sorting and searching functions of `stdlib.h`. What comes from the system is listed in [`sdk/exports.h`](../sdk/exports.h). The string functions, `abs`, `div` and `qsort` are in the chip's ROM, and `bsearch`, `atoi`, `atol`, `atof` and `strtof` are built into the app from [`sdk/libc.c`](../sdk/libc.c). Memory, files, time and random numbers come from the system.
- [`tools/apps/build.py`](../tools/apps/build.py) makes the package. It refuses an app that has a global variable that changes, calls something it does not have, or is larger than 256 KB, and says why. The folder needs an `app.json` with the id, name, version, a one-line summary and optionally an icon.
- The launcher shows the name in the language of the device when `app.json` has it, such as `"names": {"pl": "Notatki"}`, and the English name otherwise. Codes have two lower case letters, and a name has at most 31 bytes and only characters the fonts have. A game says `"group": "games"`, so that the launcher puts it with the others.
- **A game's cover.** The Games screen shows the chosen game on its cover, and the others as small covers in a row. Add `"cover": "cover.png"` to `app.json` with a PNG of 240 × 135 pixels in at most 16 colours, without transparency, next to `app.c`. The top 100 rows show behind the name, darker at the bottom left where the words are, so keep the subject at the right and the top. The build packs it with its palette, about 20 KB, and makes the small cover of 57 × 32 by averaging. A game without a cover shows its icon on grey.

### Building packages

Run `python tools/apps/build.py` from the repository root to write the packages and
`apps.bin` to `build/apps/`. Use `--out DIR` to choose another folder. Building needs
Python 3.9 or later and the Xtensa ESP toolchain on PATH (`xtensa-esp32s3-elf-gcc`
with picolibc and `objdump`). The [ELF reader](../tools/xtensa_elf.py) extracts the linked
sections and symbols using Python's standard library. The build runs without ESP-IDF or a ROM image.
The optional `--flash PORT` operation uses pyserial and the
[SumiOS flash tool](../tools/s3_flash.py). **It replaces all installed apps.**
It requires the 8 MiB release layout on an unprotected test board. It
checks the boot header and partition table before erasing and checks
the ROM's digest before requesting a reset. The transfer protocol has
only been tested with a [simulated serial bridge](../tests/test_s3_flash.py).
Back up the board before hardware testing.

[rom.py](../tools/apps/rom.py) lists the 29 allowed libc functions and 90 libgcc
helpers. The ESP32-S3 linker addresses are the public `__call_<name>` entry points
in Espressif's `esp-rom-elfs` release 20260528. The implementation symbols can have
different addresses. To check all entries against that release, run
`python tools/apps/rom.py path/to/esp32s3_rev0_rom.elf` (ELF SHA-256
`c0ce0f338d1de1bdc6efbef1591779a2a42c1ab7d759d3c6ae8ae63a7dd34cfd`).

### Sound that goes on

Radio and music keep playing after the app is closed, so the system plays them. The app hands over a list, and may close at once:

```c
const os_track_t stations[] = {
    {"http://stream.example/radio", "Radio One", NULL, NULL, 0xF800},
    {"/music/song.mp3", "Song", "Album", &song_cover, 0},
};
os_play(stations, 2, 0);
```

`os_playing` says what plays, `os_pause`, `os_step`, `os_play_seek` and `os_stop` change it, and all of them work only on the app's own list. A picture is 96 x 96 pixels in 16 colours, 4,640 bytes, constant in the app. Without one the system draws the first letter of the title on `colour`. Sound starts only from `os_play`: never by itself when an app opens.

Colours and the layout are up to the app. Text is at least 12 px high, and the bottom row of the surface is never visible. [design.md](design.md) says how the system looks and why.

`os_time` gives local time in the zone chosen in Settings, and `os_zone_offset` that zone's difference from UTC at any moment, such as the time of a meeting next summer. For other places, `os_city_find` finds one of the system's cities by name in the user's language, `os_city_name` gives its name and `os_city_offset` the difference from UTC at a moment, summer time included. [`apps/clock`](../apps/clock) shows them in use.

Texts in several languages go into `text/en.json` and its translations, next to `app.c`. The build turns them into `text.h`, and `text_in(os_language(), TEXT_TITLE)` gives the one to show. [translating.md](translating.md) describes the files. A count that can be a fraction is written `{{count, fraction}}` and passed as the text to show, such as `text_hours(os_language(), out, sizeof out, "1,5")`.

### Chat

The [Chat service](../sdk/include/sumios/chat.h) checks the running app's ID and task. Only
`chat` can select a profile, inspect the endpoint, model and presence of a key, or send messages.
The system reads [the profile file](../examples/chat.txt) from `/chat.txt` on the microSD card.
The file is reserved in the device file API and Portal. Keys are plaintext on removable media.
Use a trusted card and trusted native packages, which share the firmware's address space.

Copy only the sections you use. Each starts with `[ollama]`, `[google]`, `[openai]`,
`[anthropic]` or `[custom]`. For Ollama and custom, put the full Chat Completions `url=`
first. Other providers have fixed URLs. Next comes `model=`, then `key=` for the three cloud
providers and optionally for custom. Keep the ASCII file within 4096 bytes and each section
body below 768 bytes. Both LF and CRLF work. The sample names are editable examples.

`os_chat_send` copies up to 11 messages and 2048 bytes of UTF-8. Poll `os_chat_read` for the
answer, up to 2047 bytes. Switching profiles, cancelling and closing discard the answer.
A new send may return `OS_CHAT_BUSY` while the old connection closes. A request already
sent can still be processed by the provider. The stage uses offline fixtures only.

Cloud profiles use the system HTTPS trust bundle and hostname checks. As elsewhere in the
firmware, the current TLS configuration omits certificate date checks. Redirects are rejected.
Only Ollama accepts plain HTTP, with no key and a private IPv4 literal. Anyone able to observe
or change traffic on that network may read or alter messages. Prefer HTTPS.

## Trying an app

```sh
make sim APP=snake
```

This builds the app with the computer's own C compiler and prints an address such as `http://localhost:4610`. Open it in a browser. When you save a file of the app, the new version starts a moment later. It keeps its saved values and the card. An app outside this repository works the same way: `node tools/sim/sim.mjs ../my-app`. The build goes to `build/sim/<app>` in the folder you start it from. Besides the compiler you need Node 20 or newer and `python3`.

- While the screen has the focus, keys go to the app. F1 is G0, F2 moves to the tools.
- Time can be paused, moved one picture at a time or slowed to a quarter.
- The card is the folder `build/sim/<app>/card`, read when the app starts. The simulator writes there only what the app changed. Files dropped on the page go onto the card.
- A mistake with memory stops the app, and the page shows the report with the file and the line.
- The speed is the computer's, not the device's.

To debug, attach to the running program, `build/sim/<app>/app`. Its process number is printed when it starts.

```sh
lldb -p <process>
(lldb) breakpoint set -f app.c -n draw
(lldb) continue
(lldb) next
(lldb) print now
(lldb) detach
```

Time does not jump while the debugger holds the app. A save starts a new program, so attach again after it. In VS Code with the CodeLLDB extension, the same is a configuration in `launch.json`:

```json
{ "type": "lldb", "request": "attach", "name": "Simulator", "program": "${workspaceFolder}/build/sim/snake/app" }
```

## Testing an app

[`tools/stage`](../tools/stage/stage.h) plays the system on a computer. A test opens the app, presses keys, lets time pass and compares the screen with approved pictures:

```c
stage_open(&app_counter);
stage_press(OS_KEY_ENTER, 0);
CHECK(stage_picture("one"));
```

`stage_file_text` and `stage_file_bytes` give what the app wrote on the card. The stage also plays: a stream answers 0.4 s after it is opened and plays until `stage_network(false)`, a file lasts 180 s, `stage_says` sets the name of the song and `stage_tracks` gives the list the app asked for.

`make build/host/app_<name>` builds the test in `apps/<name>/test.c`, and `make test` runs all of them. A new or changed picture goes to `build/pictures/`. If it is right, copy it to `apps/<name>/pictures/`.

[`apps/level`](../apps/level) is a complete small app to start from.

## A window in the Portal

An app can bring its own window to the [Portal](portal.md#windows-that-apps-bring). Put its page in a `portal/` folder next to `app.c`, with `index.html` and `icon.svg`, and add a `portal` key to `app.json`:

```json
"portal": {
  "service": ["hosts", "list", "read", "diff"],
  "account": "repo token? actions!",
  "help": {"en": "Enter owner/repo.", "pl": "Podaj repozytorium."},
  "examples": {"repo": "owner/repo"},
  "window": [896, 556]
}
```

- `service` lists the calls the window may make to the app's own service on the device, up to 16 names of `a-z`. `settings`, `save`, `poll` and `cancel` belong to the Portal and are refused.
- `binary` lists the calls of `service` that answer in bytes instead of text, such as a picture. Each answer has at most 32 KiB.
- `account` lists the fields of the app's account in the syntax of the network manifest: `?` marks an optional field, `!` a yes/no field and `*` a secret. `password` and `token` are always secret. At most 8 fields, none named `name`, `keep` or `stored`. Without it the window has no account.
- `help` is the hint above the account form by language, at most 240 bytes. `examples` fills empty fields with a sample.
- `window` is the first width and height, from 320 × 240 to 1600 × 1200. The default is 896 × 556.

The page loads [`sumi.js`](../sdk/portal/sumi.js), which the build adds, and talks to the Portal through it:

```js
const hello = await sumi.ready()            // { id, version, language }
const rows = await sumi.service('list', '0') // the service's answer, as text
sumi.account()                               // the Portal's own form for the account
if (await sumi.confirm('Stop “web”?', { ok: 'Stop' })) { /* … */ } // a question in the window
sumi.unsaved(true)                           // the Portal asks before it closes the window
```

A refused or failed call rejects with an error whose `word` says why: `denied`, `too-large`, `busy`, `https`, `closed` or `failed`. A device error also has its `code`. `sumi.confirm` answers true or false, and Esc means false: `window.confirm` does nothing in the sandbox. A call listed in `binary` gives a `Uint8Array`. One call runs at a time, the next ones wait, and an argument has at most 6000 bytes. The page has no network and no storage. Its scripts and styles are files in `portal/`, never inline, and it builds its elements without `innerHTML`.

A window can also load [`ui.js`](../sdk/portal/ui.js) and [`ui.css`](../sdk/portal/ui.css), the parts the official windows share: the bar with the profile menu, one task at a time, errors in English and Polish, and a list with search and a reader. The build adds each of them only when `index.html` names it. The page's own `style.css` comes after `ui.css` and sets the colours. The sandbox lets no form be submitted, so `ui.form` checks the fields and calls the window's own function instead. [`apps/news/portal`](../apps/news/portal) is the shortest example.

The build makes `<id>.portal` next to the package: `python3 tools/apps/portal.py apps/<id> build/apps/<id>.portal`, or `tools/apps/build.py` with the package. Names in `portal/` have `a-z`, `0-9`, `_` and `-`, at most 18 before one of `.html`, `.js`, `.css`, `.svg`, `.json` or `.png`. The whole file has at most 16 files and 64 KiB. The files in `portal/` are part of the app's sources, so a change to them needs a higher version. [`apps/github/portal`](../apps/github/portal) is a complete window. Copy the file to `/apps` on the card next to the app. The Portal shows it only while the app is installed, and never under the id of one of its own windows.

## Cardputer development bundle

The [Polish setup and controls guide](aplikacje.md) covers the thirteen new packages, the
two ESP-IDF builds, card layout, keyboard shortcuts and [example profiles](../examples/accounts/).
The Cardputer connects to each configured service directly. Its seven [Portal windows](portal.md#application-windows) share the profiles on the memory card. Those of Docker, GitHub, Mail, Nami, News and SSH come with their apps.

The [connection API](../sdk/include/sumios/connect.h) gives the foreground package one
outstanding request. The [device API](../sdk/include/sumios/devices.h) leases audio, infrared,
HID and gyroscope access. The [vault API](../sdk/include/sumios/vault.h) derives keys on a
worker and provides authenticated encryption and TOTP operations. Exiting an app releases its
devices and discards pending responses. Host tests use fixtures in [tools/stage](../tools/stage)
and OpenSSL libcrypto for the vault. On macOS, set `OPENSSL_ROOT` if OpenSSL 3 is outside
the default Homebrew prefix.

## Sources

A source is a GitHub repository with a file called `sumios.json` in its root. The official source is this repository, with the apps in [`apps/`](../apps/).

On Wi-Fi the device reads `https://raw.githubusercontent.com/owner/repository/HEAD/sumios.json`, the file on the default branch, and downloads packages from the addresses in it. For now the store reads only the official source. Adding other sources comes later.

```json
{
  "format": 1,
  "name": "Example apps",
  "apps": [
    {
      "id": "snake",
      "name": "Snake",
      "names": {"pl": "Wąż"},
      "summary": "Eat, grow, do not bite yourself",
      "group": "games",
      "versions": [
        {
          "version": "1.3.0",
          "api": 3,
          "size": 48212,
          "sha256": "…",
          "file": "store/snake/1.3.0.app",
          "icon": ["QQoUggABAgMA"],
          "sources": "…"
        },
        {
          "version": "1.2.0",
          "api": 2,
          "size": 47904,
          "sha256": "…",
          "file": "https://example.com/snake-1.2.0.app"
        }
      ]
    }
  ]
}
```

- It is a plain file, not the GitHub API, whose limits are low for devices without an account.
- `versions` come newest first, at most one for each `api`, the number of the app interface it was built for, explained in [versioning.md](versioning.md). A device takes the first one whose `api` it has.
- `file` is relative to `sumios.json`, or a full `https` address for packages kept somewhere else.
- `group` is `none` or `games`. `names` may be empty, and `summary` has at most 127 bytes.
- `icon` is the package's packed icon, in the format of [`gfx/path.h`](../components/gfx/include/gfx/path.h), so that one download shows the whole list. It is base64 in strings of at most 252 characters, each of which a device decodes on its own, and at most 512 bytes in all. It is an empty list for an app without an icon.
- `sources` is a hash of what the package was made from. Devices ignore it.
- `portal`, for an app with a [window in the Portal](#a-window-in-the-portal), gives the `file`, `size` and `sha256` of its extension, such as `store/github/1.0.0.portal`. A system that has no use for it leaves it alone.
- An app is identified by source and `id` together. Two sources can both have a `snake`, and an app is only ever updated from the source it came from.
- A repository template with a ready build makes the packages and this file, so an author only writes the app.

### The official source

The packages of the official apps are in `store/`, one file for each version, and [`sumios.json`](../sumios.json) lists them. Only the `version` in an app's `app.json` is written by hand. To publish new versions, a maintainer runs `python tools/apps/publish.py`. It checks GCC and objdump against the [pinned toolchain](https://github.com/espressif/crosstool-NG/releases/tag/esp-15.2.0_20251204). Run `python tools/apps/publish.py --check-toolchain` to check the tools without writing files.

- A version is built once. Its package is never made again or replaced, even when the SDK or the compiler changes. A window in the Portal is made with it, as `store/<id>/<version>.portal`, and never made again either. An app that wants such a change gets it with a higher version. Publishing and `--check` refuse a file in `store/` whose checksum is not the one in the index.
- The C files and headers, the texts, `app.json` without its version and the icon are the app's sources. If they differ from what the newest published version was made from, the version has to be higher. Tests and pictures do not count.
- When a new version is built for the same interface, the older one leaves `store/` and the index. One built for an older interface stays, for devices that do not have the new one.
- `--list` shows what is published and what waits, and the table at the end of [`apps/README.md`](../apps/README.md) says the same.

GitHub checks every push and pull request without ESP-IDF: the index is exactly what the tool writes, the packages match their sizes, checksums and headers, and changed sources have a higher version. A pull request does not have to publish. A tag does: every app needs its current version published. The full image of a release takes the apps from `store/`, so one version of an app is one file everywhere. A build of `main` takes a fresh package for an app that is not published yet.

### The store

On the device, Store is the tile before Settings. It needs Wi-Fi and offers a shortcut to Settings when Wi-Fi is off. Each page shows up to 16 valid offers from the official index, in source order before sorting. On that page updates come first, then new apps, then installed apps, each group by name. The launcher can show 200 installed apps across flash and the card.

- Use Left and Right on the list, or choose Previous page or Next page. The title shows the page number and page count. Each page change reads the index again. Esc from an app returns to its row.
- The store chooses the newest version this system can run. When two or more updates are available, the batch action updates just the current page.
- An app opens to a page with Install, Update and Remove, or Open and Remove. An app whose every version needs a newer system offers to update the system instead.
- With a microSD card in place, the store puts new packages in `/apps`. It reads the temporary file back, checks its header, CRC and SHA-256 against the offer, then publishes it as `sumi-<id>-<crc>.app`. The store waits for the launcher to list it before offering Open. Removing the card during the download stops the operation.
- Without a card, open the store again to install a new package in flash. A card entry that has never been copied to flash does not prevent this. Downloads to flash use free pages and keep the first word until the whole file and its hash have been checked. If there is no room in a row the store says how many KB it needs and how many are free.
- Updates stay on the original medium. Remove asks first and leaves saved values and personal files alone. Updating or removing a managed card package also retires its matching copy in flash. The store leaves manually named card files alone. Resolve conflicting packages on the card and reopen the store before trying again.
- The store downloads only while it is open. Esc stops a download, and so does leaving the store.

### Installing through the USB Portal

In the [experimental USB Portal](portal-usb.md), the computer downloads the package and
sends it over the paired USB connection. The Cardputer does not start Wi-Fi for the
selection, transfer, update or removal. This path does not switch to a network download
if the computer disconnects.

The [build tool](../tools/apps/usb_store.py) reads the checkout's `sumios.json` and keeps
one compatible version per official app in firmware, with English and Polish names, API,
relative path, size and SHA-256. The browser may see a newer live catalogue. The firmware
chooses the exact version and verifies the bytes against its own table. If that package
is no longer available at the published path, the USB installation cannot proceed.

The worker accepts sequential pieces of up to 2048 bytes for the current selection.
A busy response leaves the offset unchanged. A missing piece for 30 seconds stops the
transfer. After cancellation or failure, select the app again and start at byte zero.
The same flash and microSD checks apply as on Wi-Fi. An incomplete update never
replaces the previous version.

## Packages

A package is one `.app` file with the code, the launcher icon, the name and its translations, the group and a game's cover. The header, the names and the icon take at most the first 4 KB, and the cover follows them. [`sdk/package.h`](../sdk/package.h) has the layout. The code is ready to run from flash as it is, see [architecture.md](architecture.md#running-installed-apps). The store installs it over Wi-Fi or through the experimental USB Portal. Copying it to the `apps` folder on the microSD card works too, see below, so the store is never required.

The system checks the size and the checksum before it installs anything, and an interrupted download leaves the installed version alone.

## Apps on the card

Put `.app` files in the folder `apps` at the root of the microSD card. The launcher, search and the Games tile list them with the installed apps, in your language when the app has it. The first time one opens, the system copies it to flash and shows how far it is. After that it opens at once, like an installed app, also without the card.

- The partition has 44 pages of 64 KB for apps. When it is full, an app copied earlier makes room if its exact file is still on the card, the one opened longest ago first. An app installed only in flash, or one whose file is gone or changed, never goes this way. When nothing can make room, the app says so, and removing one in the store helps.
- A newer version on the card, or another build of the same version, replaces the copy the next time the app opens.
- Without the card, the apps copied earlier still open. The others say they need the card.
- Subfolders and files whose names do not end in `.app` are left alone.
- The launcher shows 200 apps at most: every app in flash, then those only on the card, by id. Further ones on the card are not listed until there is room.
- Apps on the card do not open while the store installs an app or the system looks for or installs an update: wait a moment.

**The shelf.** The last 64 KB page of the partition holds the index of up to 400 files in `/apps`. It keeps each package’s id, name, group and version. If the page would fill up, the index leaves out some icons first, then translations if necessary. The launcher can fall back to the English name. The package on the card stays whole, and once copied to flash it supplies its full icon and translations. The launcher reads it straight from flash, so it shows at once and the list stays when the card is out. The system reads the folder after it starts, and once the launcher or search has slid in: at most once a minute while a card is in, and every 10 s while there is none, so a card that goes in is noticed. Many new apps show up 16 at a time. Keys typed meanwhile wait until it is done.

## Trust

**An app has full access to the device.** It runs as native code and the chip has no practical way to fence it in, so it can read saved Wi-Fi passwords and everything on the card.

- Adding a source shows this warning once, with the name of the repository.
- The store always shows which source an app comes from.
- No source except the official one is added by default or suggested.
- The checksum proves that the file is the one the source published. It does not prove that the app is safe.
