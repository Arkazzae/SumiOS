# Official apps

Each app has its own folder: `app.c`, a test and the approved pictures. They use [`sumios.h`](../sdk/include/sumios.h) and nothing else, like everyone's apps. [Writing an app](../docs/apps.md#writing-an-app) explains how that works.

They run in tests on a computer. `python3 tools/apps/build.py --out build/appset` builds them into packages. The [system build](../targets/s3/README.md#build-and-preview) installs the six in [preinstalled.txt](preinstalled.txt). The Store installs others on microSD, or directly in flash without a card.

| App | |
| --- | --- |
| [`browser`](browser) | Sumi Browser reads HTTPS pages, fills in forms and stores bookmarks |
| [`calculator`](calculator) | A calculator that works like a paper tape |
| [`calendar`](calendar) | Events and reminders on the microSD card |
| [`chat`](chat) | Ask your own AI provider and keep conversations on the card |
| [`clock`](clock) | The time in other cities, a timer, a stopwatch and Pomodoro |
| [`docker`](docker) | Inspect containers and logs and control their state |
| [`files`](files) | What is on the microSD card, with pictures, an editor for text and what fills it |
| [`fishing`](fishing) | Cast, reel in a fish and keep an album |
| [`flashcards`](flashcards) | A practice deck, custom TSV decks and a review of mistakes |
| [`ftp`](ftp) | Browse a remote folder and transfer files to and from the card |
| [`gameboy`](gameboy) | Play Flux Flip or open .gb and .gbc files on a microSD card |
| [`gba`](gba) | Fly through crystals in Sun Run or try .gba files from /gba. No audio yet. |
| [`github`](github) | Follow repository activity, read issues and review changes |
| [`keyboard`](keyboard) | Type, move the pointer and change slides |
| [`level`](level) | A spirit level, on an edge or lying down |
| [`mail`](mail) | Read mail, write replies and send messages |
| [`map`](map) | Download city maps over Wi-Fi to microSD, open maps offline and mark a place |
| [`metronome`](metronome) | Beats and accents |
| [`music`](music) | Browse albums and play MP3 files on your card |
| [`nami`](nami) | Browse and stream your music from Subsonic servers |
| [`nes`](nes) | Play Orbit Rush or open .nes files on a microSD card |
| [`news`](news) | Read RSS and Atom feeds offline |
| [`nightsky`](nightsky) | Find stars, planets and constellations offline and align the map with the Moon |
| [`notes`](notes) | Notes and lists to tick off, saved as plain text files |
| [`p8`](p8) | Play Glow Tide or open small PICO-8 cartridges from /p8 on the card |
| [`paint`](paint) | Draw, stamp and save pictures |
| [`passwords`](passwords) | Unlock an encrypted vault and read one-time codes |
| [`pce`](pce) | Catch lights in Firefly or play PC Engine and TurboGrafx-16 HuCards from /pce |
| [`pedometer`](pedometer) | Daily steps, estimated distance and optional background counting |
| [`qr`](qr) | Create and save QR codes |
| [`radio`](radio) | Internet radio and background playback |
| [`reader`](reader) | A bookshelf and a reader for text and EPUB files |
| [`recorder`](recorder) | Record voice notes to the card and listen to them |
| [`remote`](remote) | Control appliances with the infrared LED |
| [`slide2048`](slide2048) | Slide and merge the tiles to reach 2048, by [KikyTokamuro](https://github.com/KikyTokamuro) |
| [`sms`](sms) | Play Star Tide or open Master System and Game Gear games from /sms |
| [`snake`](snake) | The classic, with a snake that glides |
| [`snes`](snes) | Play Sky Post or try .sfc and .smc cartridges. Audio is unavailable. |
| [`spectrum`](spectrum) | The sound around you as bars, a wave or a waterfall |
| [`ssh`](ssh) | Run commands on a configured SSH host |
| [`sushi`](sushi) | Decode, unpack, hash and convert text, and make passwords and keys |
| [`synth`](synth) | Two octaves on the keyboard, with the names of the chords |
| [`terminal`](terminal) | A read-only shell for the card with pipes and command history (in development) |
| [`toolkit`](toolkit) | Wi-Fi channels and a live signal graph, ping, a port range, Wake-on-LAN and a sweep of your network |
| [`torch`](torch) | White, warm or red light with ten brightness levels |
| [`tuner`](tuner) | Tune a guitar using the microphone |
| [`video`](video) | Converted SVI videos with sound from the card |
| [`vpn`](vpn) | Try WireGuard and check an OpenVPN profile |
| [`weather`](weather) | Hours, seven days and the air of up to 8 places |
| [`wikipedia`](wikipedia) | Search Wikipedia over Wi-Fi, read, and keep the articles on the card |

For offline installs, `python3 tools/apps/publish.py --image --tag` makes `build/apps/apps.bin` with the starter apps and `build/apps/optional-sd.zip` with the others. Copy selected files from the archive into `/apps` on a FAT32 card. See [file formats and controls](../docs/owner/apps.md).

For local testing, run `python3 tools/apps/build.py` and then `python3 tools/apps/publish.py --image`. This includes unpublished builds in the archive. Use firmware built from the same sources so it recognizes the packages. Put the Game Boy, SNES, Sega 8-bit, PC Engine and GBA packages in `/apps` on the card. Their games go in `/gb`, `/snes`, `/sms`, `/pce` and `/gba`, respectively.

For a device with this build and no card, [USB transfer](../targets/s3/transfer.md) also accepts individual packages up to 64,144 bytes. For example, run `python3 tools/portal_usb/transfer.py PORT app store/pedometer/1.0.4.app` on the transfer screen. Pedometer requires the system step counter introduced in 0.1.0-alpha.9.

## Testing the Store on dev

Building from a local `dev` branch selects the `dev` catalogue in both the Wi-Fi Store and the USB Portal. Other branches and detached checkouts use the public Store. To select a channel explicitly, run `S3_STORE_CHANNEL=dev make s3-factory` or `S3_STORE_CHANNEL=release make s3-factory`. The selection only affects apps.

Push the app sources to `dev`. The [Dev Store workflow](../.github/workflows/dev-apps.yml) compares them with the last published packages. It builds new apps and changed apps only. A new app starts at the version in `app.json`. If you change an existing app and leave its version alone, the workflow advances the patch number (for example, `1.2.3` becomes `1.2.4`). A higher version you set takes precedence. Prereleases advance their own counter.

The bot commits the updated manifests, packages, version table, catalogue and signed list together. Pull the bot's commit before the next push. When the published inputs match, there is no compiler download or bot commit.

Once the workflow succeeds, refresh the Store. The Wi-Fi Store and USB Portal look up the latest commit on `dev` once per refresh. They fetch the signed list, catalogue and packages at that commit, so you can finish a download even if another build publishes in the meantime. If the GitHub API is unavailable or rate limited, the Store uses the branch URLs and updates may take a few minutes to appear.

New apps and updates work on existing dev firmware with the signed dev Store if its API and SDK services match. The installer checks the package header, size and SHA-256 independently of the index.

## Published versions

Each version is built once by `python3 tools/apps/publish.py`. A device takes the newest version supported by its app interface and SDK services. **SumiOS since** gives the first release with both the required interface and enough [SDK services](../docs/versioning.md#app-interface) for that package. [Sources](../docs/apps.md#sources) explains the index, `sumios.json`.

<!-- versions: made by tools/apps/publish.py -->
| App | Version | Interface | SumiOS since |
| --- | --- | --- | --- |
| `browser` | 0.1.5 | 4 | 0.1.0-alpha.12 |
| `browser` | 0.1.3 | 4 | 0.1.0-alpha.9 |
| `calculator` | 1.2.2 | 4 | 0.1.0-alpha.7 |
| `calculator` | 1.1.0 | 3 | 0.1.0-alpha.3 |
| `calendar` | 1.2.3 | 4 | 0.1.0-alpha.10 |
| `calendar` | 1.1.1 | 4 | 0.1.0-alpha.7 |
| `calendar` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `chat` | 1.1.3 | 4 | 0.1.0-alpha.7 |
| `clock` | 1.3.2 | 4 | 0.1.0-alpha.7 |
| `clock` | 1.0.2 | 3 | 0.1.0-alpha.3 |
| `docker` | 1.1.3 | 4 | 0.1.0-alpha.7 |
| `files` | 1.5.2 | 4 | 0.1.0-alpha.10 |
| `files` | 1.4.0 | 4 | 0.1.0-alpha.7 |
| `files` | 1.3.1 | 4 | 0.1.0-alpha.7 |
| `files` | 1.0.2 | 3 | 0.1.0-alpha.3 |
| `fishing` | 1.2.4 | 4 | 0.1.0-alpha.7 |
| `fishing` | 1.1.0 | 3 | 0.1.0-alpha.3 |
| `flashcards` | 1.0.4 | 4 | 0.1.0-alpha.10 |
| `flashcards` | 1.0.1 | 4 | 0.1.0-alpha.7 |
| `ftp` | 1.1.3 | 4 | 0.1.0-alpha.7 |
| `gameboy` | 1.2.4 | 4 | 0.1.0-alpha.10 |
| `gameboy` | 1.2.1 | 4 | 0.1.0-alpha.7 |
| `gba` | 0.1.21 | 4 | 0.1.0-alpha.10 |
| `gba` | 0.1.8 | 4 | 0.1.0-alpha.10 |
| `gba` | 0.1.7 | 4 | 0.1.0-alpha.10 |
| `gba` | 0.1.0 | 4 | 0.1.0-alpha.7 |
| `github` | 1.1.5 | 4 | 0.1.0-alpha.7 |
| `keyboard` | 1.1.4 | 4 | 0.1.0-alpha.7 |
| `level` | 1.2.3 | 4 | 0.1.0-alpha.7 |
| `level` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `mail` | 1.1.5 | 4 | 0.1.0-alpha.7 |
| `map` | 1.5.4 | 4 | 0.1.0-alpha.9 |
| `map` | 1.1.0 | 4 | 0.1.0-alpha.7 |
| `metronome` | 1.1.2 | 4 | 0.1.0-alpha.7 |
| `metronome` | 1.0.0 | 3 | 0.1.0-alpha.3 |
| `music` | 1.1.4 | 4 | 0.1.0-alpha.10 |
| `music` | 1.1.1 | 4 | 0.1.0-alpha.7 |
| `nami` | 1.1.3 | 4 | 0.1.0-alpha.7 |
| `nes` | 1.1.6 | 4 | 0.1.0-alpha.10 |
| `nes` | 1.1.2 | 4 | 0.1.0-alpha.7 |
| `news` | 1.1.4 | 4 | 0.1.0-alpha.7 |
| `nightsky` | 1.0.0 | 4 | 0.1.0-alpha.7 |
| `notes` | 1.2.4 | 4 | 0.1.0-alpha.7 |
| `notes` | 1.0.2 | 3 | 0.1.0-alpha.3 |
| `p8` | 1.0.4 | 4 | 0.1.0-alpha.10 |
| `p8` | 1.0.1 | 4 | 0.1.0-alpha.7 |
| `paint` | 1.1.5 | 4 | 0.1.0-alpha.10 |
| `paint` | 1.1.2 | 4 | 0.1.0-alpha.7 |
| `paint` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `passwords` | 1.1.4 | 4 | 0.1.0-alpha.7 |
| `pce` | 0.1.4 | 4 | 0.1.0-alpha.10 |
| `pce` | 0.1.0 | 4 | 0.1.0-alpha.7 |
| `pedometer` | 1.0.4 | 4 | 0.1.0-alpha.9 |
| `qr` | 1.1.2 | 4 | 0.1.0-alpha.7 |
| `qr` | 1.0.1 | 3 | 0.1.0-alpha.3 |
| `radio` | 1.3.3 | 4 | 0.1.0-alpha.7 |
| `radio` | 1.0.0 | 3 | 0.1.0-alpha.3 |
| `reader` | 1.2.2 | 4 | 0.1.0-alpha.10 |
| `reader` | 1.1.2 | 4 | 0.1.0-alpha.7 |
| `reader` | 1.0.0 | 3 | 0.1.0-alpha.3 |
| `recorder` | 1.1.4 | 4 | 0.1.0-alpha.7 |
| `remote` | 1.1.3 | 4 | 0.1.0-alpha.7 |
| `slide2048` | 1.0.2 | 4 | 0.1.0-alpha.7 |
| `sms` | 0.1.5 | 4 | 0.1.0-alpha.10 |
| `sms` | 0.1.0 | 4 | 0.1.0-alpha.7 |
| `snake` | 1.3.2 | 4 | 0.1.0-alpha.7 |
| `snake` | 1.1.0 | 3 | 0.1.0-alpha.3 |
| `snes` | 0.1.6 | 4 | 0.1.0-alpha.10 |
| `snes` | 0.1.1 | 4 | 0.1.0-alpha.7 |
| `spectrum` | 1.1.3 | 4 | 0.1.0-alpha.7 |
| `ssh` | 1.1.4 | 4 | 0.1.0-alpha.7 |
| `sushi` | 1.0.3 | 4 | 0.1.0-alpha.7 |
| `synth` | 1.1.4 | 4 | 0.1.0-alpha.7 |
| `terminal` | 1.1.3 | 4 | 0.1.0-alpha.7 |
| `toolkit` | 1.1.3 | 4 | 0.1.0-alpha.7 |
| `torch` | 1.0.0 | 4 | 0.1.0-alpha.7 |
| `tuner` | 1.1.3 | 4 | 0.1.0-alpha.7 |
| `video` | 2.0.3 | 4 | 0.1.0-alpha.10 |
| `video` | 2.0.0 | 4 | 0.1.0-alpha.7 |
| `vpn` | 1.2.3 | 4 | 0.1.0-alpha.7 |
| `weather` | 2.1.3 | 4 | 0.1.0-alpha.7 |
| `wikipedia` | 2.0.4 | 4 | 0.1.0-alpha.9 |
| `wikipedia` | 1.0.1 | 4 | 0.1.0-alpha.7 |
<!-- end of versions -->
