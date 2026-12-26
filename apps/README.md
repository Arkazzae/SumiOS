# Official apps

Each app has its own folder: `app.c`, a test and the approved pictures. They use [`sumios.h`](../sdk/include/sumios.h) and nothing else, like everyone's apps. [Writing an app](../docs/apps.md#writing-an-app) explains how that works.

They run in tests on a computer. `python3 tools/apps/build.py --out build/appset` builds them into packages. `make s3-apps` puts all of them into the [build of the system](../targets/s3/README.md#build-and-preview).

| App | |
| --- | --- |
| [`calculator`](calculator) | A calculator that works like a paper tape |
| [`calendar`](calendar) | Events and reminders on the microSD card |
| [`clock`](clock) | The time in other cities, a timer, a stopwatch and Pomodoro |
| [`files`](files) | What is on the microSD card, and what fills it |
| [`fishing`](fishing) | Cast, reel in a fish and keep an album |
| [`gameboy`](gameboy) | Play Flux Flip or open .gb files on a microSD card |
| [`level`](level) | A spirit level, on an edge or lying down |
| [`metronome`](metronome) | Beats and accents |
| [`nes`](nes) | Play Orbit Rush or open .nes files on a microSD card |
| [`notes`](notes) | Notes and lists to tick off, saved as plain text files |
| [`paint`](paint) | Draw, stamp and save pictures |
| [`qr`](qr) | Create and save QR codes |
| [`radio`](radio) | Internet radio and background playback |
| [`reader`](reader) | A bookshelf and a reader for text and EPUB files |
| [`snake`](snake) | The classic, with a snake that glides |
| [`spectrum`](spectrum) | The sound around you as bars, a wave or a waterfall |
| [`synth`](synth) | Two octaves on the keyboard, with the names of the chords |
| [`terminal`](terminal) | A read-only shell for the card with pipes and command history (in development) |
| [`weather`](weather) | Hours, seven days and the air of up to 8 places |

## Published versions

Each version is built once, by `python tools/apps/publish.py`, and kept in `store/`. A device takes the newest one for an interface it has. [Sources](../docs/apps.md#sources) explains the index, `sumios.json`.

<!-- versions: made by tools/apps/publish.py -->
| App | Version | Interface | SumiOS since |
| --- | --- | --- | --- |
| `calculator` | 1.2.0 | 4 | 0.1.0-alpha.7 |
| `calculator` | 1.1.0 | 3 | 0.1.0-alpha.3 |
| `calendar` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `calendar` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `chat` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `clock` | 1.3.0 | 4 | 0.1.0-alpha.7 |
| `clock` | 1.0.2 | 3 | 0.1.0-alpha.3 |
| `docker` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `files` | 1.3.0 | 4 | 0.1.0-alpha.7 |
| `files` | 1.0.2 | 3 | 0.1.0-alpha.3 |
| `fishing` | 1.2.0 | 4 | 0.1.0-alpha.7 |
| `fishing` | 1.1.0 | 3 | 0.1.0-alpha.3 |
| `ftp` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `gameboy` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `github` | 1.1.1 | 4 | 0.1.0-alpha.7 |
| `keyboard` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `level` | 1.2.0 | 4 | 0.1.0-alpha.7 |
| `level` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `mail` | 1.1.2 | 4 | 0.1.0-alpha.7 |
| `metronome` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `metronome` | 1.0.0 | 3 | 0.1.0-alpha.3 |
| `music` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `nami` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `nes` | 1.0.0 | 4 | 0.1.0-alpha.7 |
| `news` | 1.1.1 | 4 | 0.1.0-alpha.7 |
| `notes` | 1.2.0 | 4 | 0.1.0-alpha.7 |
| `notes` | 1.0.2 | 3 | 0.1.0-alpha.3 |
| `paint` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `paint` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `passwords` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `qr` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `qr` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `radio` | 1.2.0 | 4 | 0.1.0-alpha.7 |
| `radio` | 1.0.0 | 3 | 0.1.0-alpha.3 |
| `reader` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `reader` | 1.0.0 | 3 | 0.1.0-alpha.3 |
| `recorder` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `remote` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `snake` | 1.3.0 | 4 | 0.1.0-alpha.7 |
| `snake` | 1.1.0 | 3 | 0.1.0-alpha.3 |
| `spectrum` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `ssh` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `synth` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `terminal` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `tuner` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `vpn` | 1.2.0 | 4 | 0.1.0-alpha.7 |
| `weather` | 2.1.0 | 4 | 0.1.0-alpha.7 |
<!-- end of versions -->
