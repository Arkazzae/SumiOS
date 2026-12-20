# Apps on the native desktop

The RAM and default flash builds link [app_qr](../../apps/qr/app.c) and its
[encoder](../../apps/qr/qr.c) directly. The build generates the app's
text tables from its JSON files. The adapter checks the SumiOS API number
and available state before calling the original `os_app_t` callbacks.
In [package mode](boot/README.md#execution-from-flash), the flash build
uses the same [adapter](app_host.c) with callbacks from verified
`qr.app`, `level.app`, `metronome.app`, `snake.app`, `calculator.app`,
`clock.app`, `fishing.app`, `terminal.app`, `notes.app`, `files.app`,
`calendar.app`, `paint.app`, `reader.app`, `music.app`, `remote.app`,
`recorder.app` and `tuner.app` files.
The build reads [the additional packages](boot/catalog/apps.inc) in
stable order for the launcher, service table and native cache.

The built-in QR app has 8 KiB. Package mode enforces the SDK limit of
48 KiB per app. When no app is active the [card reader](card/README.md)
can reuse the full 64 KiB backing buffer. It closes the active app before changing the mapping. The [native store](store.c)
holds 17 records of up to 571 bytes each for the sixteen slots and cursor
or draft. Closing the app saves its place. The interactive flash build
[persists these records](README.md#persistent-data) across resets in plaintext.
The USB builds and diagnostic tour use RAM only. The diagnostic clears
its QR session before interactive use.

The apps read the current English or Polish language code on open and
use the [full font table](../../components/system/src/fonts.c) in package
mode. The built-in QR app shares the launcher's 12 and 15 px Inter fonts. Packages receive a 240 × 136 surface, including the SDK padding row that
Paint writes directly. The panel and frame CRCs use the 135 visible rows. Keep
the previous frame while the app is running because some keys redraw only
the edited field. QR ignores timestamps. Level requests the next sample
after 33 ms and stores its calibration in the `level` namespace.
Metronome uses the next beat deadline and Snake requests continuous
redraws during play. Each has a separate namespace for its saved state.
The [game PRNG](effects.c) mixes in the cycle count on the board and
uses a fixed seed in the frame comparison. Do not use it for secrets.
Calculator uses [binary64 conversion](decimal.c) with integer ratios for
decimal input, e and g output, round-to-nearest and ties to even. The
[formatter](format.c) handles the formats used by the pinned packages.
The [keyboard](keys.md) sends press, repeat and release events with modifiers.
The app's typing flag selects punctuation or arrows.

Clock uses the shared [city rules](../../components/shell/src/cities.c).
Its countdown can continue on the launcher after closing the package.
The runtime copies the card text before unmapping the app and uses
monotonic time for the deadline, including while the screen is off.
Fishing uses the wall clock for daylight and the BMI270 for tilt. Hold
Space to charge a cast and release to throw.

The [file API](card/README.md#files-in-apps) backs nine packages. SD Notes
saves plain text in `/notes`. The built-in Notes keeps one short draft in
the flash store. Calendar and Clock have separate reminder records. The
launcher shows an expired alarm until acknowledgement, then the earliest
deadline. The test stores an event in `/calendar/calendar.ics`, leaves
the calendar, draws a rectangle in Paint and reads a book before the alert
fires. See `sd-restored.png`, `gallery.png`, `page.png` and
`reminder-alert.png` in `build/s3`.

Music browses album folders in `/music`. The app uses the compact local
player, which copies the playlist before returning. It can keep playing
after the app closes. The [tour](tour.c) creates a silent MP3, opens
the album, starts playback, pauses and stops it. See `music.png`,
`album.png`, `music-playing.png` and `music-paused.png`.

IR Remote loads its preset list and submits one command to the test
register model. The tour verifies that closing the app releases the
channel. Recorder receives 1,024 silent samples, pauses, finalizes a
WAV file and starts playback from it. Tuner switches mode and adjusts
its reference pitch. These cases use the [device API](../../sdk/include/sumios/devices.h)
with no physical microphone, speaker or infrared output.

## Host regression

Run `make s3` from the repository root to build and execute the
[standalone QR regression](app_test.c). The [build script](build.sh)
also generates its dictionaries and compiles the freestanding support
code. Use `make test-s3-apps` to compare the packaged app with the host
implementation and exercise the shell under QEMU.

The test resumes a draft, finishes typing SUMIOS, saves and reopens it,
then deletes it. It compares all 32,400 visible pixels in the enlarged
view against the same encoder's module grid. A second check reads the
first 46 bits directly from the pixels, removes mask 0 and checks the
alphanumeric payload. This is specific to the SUMIOS fixture and does
not validate error correction.

In a separate check, macOS Vision decoded SUMIOS from both unscaled host
previews (`editor.png` and `qr.png`) using `VNDetectBarcodesRequest`.
This verifies the rendered images, independent of the app's encoder.
