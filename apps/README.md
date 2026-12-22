# Official apps

Each app has its own folder: `app.c`, a test and the approved pictures. They use [`sumios.h`](../sdk/include/sumios.h) and nothing else, like everyone's apps. [Writing an app](../docs/apps.md#writing-an-app) explains how that works.

They run in tests on a computer. `python tools/apps/build.py --flash <port>` builds them into packages and installs all of them on the device, replacing the apps that were there.

| App | |
| --- | --- |
| [`calculator`](calculator) | A calculator that works like a paper tape |
| [`calendar`](calendar) | Events and reminders on the microSD card |
| [`clock`](clock) | The time in other cities, a timer, a stopwatch and Pomodoro |
| [`files`](files) | What is on the microSD card, and what fills it |
| [`fishing`](fishing) | Cast, reel in a fish and keep an album |
| [`level`](level) | A spirit level, on an edge or lying down |
| [`metronome`](metronome) | Beats and accents |
| [`notes`](notes) | Notes and lists to tick off, saved as plain text files |
| [`paint`](paint) | Draw, stamp and save pictures |
| [`qr`](qr) | Create and save QR codes |
| [`radio`](radio) | Internet radio and background playback |
| [`reader`](reader) | A bookshelf and a reader for text and EPUB files |
| [`snake`](snake) | The classic, with a snake that glides |
| [`spectrum`](spectrum) | The sound around you as bars, a wave or a waterfall |
| [`synth`](synth) | Two octaves on the keyboard, with the names of the chords (sounds only on the native build) |
| [`terminal`](terminal) | A read-only shell for the card with pipes and command history (in development) |
| [`weather`](weather) | Hours, seven days and the air of up to 8 places (downloads only on the native build) |

## Published versions

Each version is built once, by `python tools/apps/publish.py`, and kept in `store/`. A device takes the newest one for an interface it has. [Sources](../docs/apps.md#sources) explains the index, `sumios.json`.

<!-- versions: made by tools/apps/publish.py -->
| App | Version | Interface | SumiOS since |
| --- | --- | --- | --- |
| `calculator` | 1.1.0 | 3 | 0.1.0-alpha.3 |
| `calendar` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `chat` | 1.0.0 | 4 | 0.1.0-alpha.6 |
| `clock` | 1.1.0 | 4 | 0.1.0-alpha.6 |
| `clock` | 1.0.2 | 3 | 0.1.0-alpha.3 |
| `files` | 1.1.0 | 4 | 0.1.0-alpha.6 |
| `files` | 1.0.2 | 3 | 0.1.0-alpha.3 |
| `fishing` | 1.1.0 | 3 | 0.1.0-alpha.3 |
| `level` | 1.1.0 | 4 | 0.1.0-alpha.6 |
| `level` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `metronome` | 1.0.0 | 3 | 0.1.0-alpha.3 |
| `notes` | 1.1.0 | 4 | 0.1.0-alpha.6 |
| `notes` | 1.0.2 | 3 | 0.1.0-alpha.3 |
| `paint` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `qr` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `radio` | 1.1.0 | 4 | 0.1.0-alpha.6 |
| `radio` | 1.0.0 | 3 | 0.1.0-alpha.3 |
| `reader` | 1.0.0 | 3 | 0.1.0-alpha.3 |
| `snake` | 1.2.0 | 4 | 0.1.0-alpha.6 |
| `snake` | 1.1.0 | 3 | 0.1.0-alpha.3 |
| `terminal` | 1.0.0 | 4 | 0.1.0-alpha.6 |
| `vpn` | 1.1.0 | 4 | 0.1.0-alpha.6 |
| `weather` | 1.0.0 | 4 | 0.1.0-alpha.6 |
<!-- end of versions -->
