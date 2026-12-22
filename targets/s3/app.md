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
`recorder.app`, `tuner.app`, `spectrum.app`, `synth.app`, `passwords.app`,
`keyboard.app`, `weather.app`, `news.app`, `nami.app`, `chat.app`, `mail.app`,
`ftp.app`, `github.app`, `docker.app` and `ssh.app` files. The last nine reach the network
through the [service layer](svc/README.md#the-job-layer-and-accounts):
Weather's forecast, Chat's calls and the job layer behind News, Nami,
Mail, FTP, GitHub, Docker and [SSH](svc/README.md#ssh). With no Wi-Fi
link yet they show their offline or setup screens, and the tour opens
each of them.
Nothing in the system names them. The launcher, search, transfers and
launches take every app by its id from the library, which reads the apps
partition and `/apps` on the card. An app opens if it is official, see
[Apps](card/README.md#apps).

The built-in QR app has 8 KiB. Package mode enforces the SDK limit of
48 KiB per app. Closing an app clears its declared state. The [shell](home.c)
borrows the same 64 KiB page for its white layer, columns and pictures.
The [card reader](card/README.md) and [USB transfer](transfer.md) use the
page for package staging outside the shell. While no app is open, the
library of apps keeps its state at the end of the page. The [USB Portal](net/README.md)
uses that page for network buffers and session state while it is open.
Closing the Portal clears this state. The [native store](store.c)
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
[formatter](format.c) handles the formats used by the packages.
The [keyboard](keys.md) sends press, repeat and release events with modifiers.
The app's typing flag selects punctuation or arrows.

Clock uses the shared [city rules](../../components/shell/src/cities.c).
Its countdown can continue on the launcher after closing the package.
The runtime copies the card text before unmapping the app and uses
monotonic time for the deadline, including while the screen is off.
Fishing uses the wall clock for daylight and the BMI270 for tilt. Hold
Space to charge a cast and release to throw.

The [file API](card/README.md#files-in-apps) backs ten packages. SD Notes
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

## Keyboard and Mouse

Opening [the app](../../apps/keyboard/app.c) leaves the USB port in
serial mode. Ctrl+U enables the [wired HID driver](usb/README.md).
The tour uses a simulated bus to check the keyboard, mouse, presentation
timer and shortcuts. See `keyboard.png`, `usb-connect.png`, `usb-key.png`,
`usb-mouse.png`, `usb-slides.png` and `usb-shortcuts.png` in `build/s3`.

## Passwords and 2FA

Use a spare card and test credentials. The [package](../../apps/passwords/app.c)
reads and writes `/passwords/vault.bin` in the same SV01 format as the
release. A new vault needs a passphrase of at least 12 characters entered
twice. Press Ctrl+N to add an entry. Set the date, time and city before
using one-time codes. The port has no network time synchronization.

The [key derivation job](vault.c) performs 600,000 iterations of
[PBKDF2-HMAC-SHA256](https://www.rfc-editor.org/rfc/rfc8018#section-5.2).
One scheduler pass runs at most 64 additional iterations after the
first. The job retains HMAC state and intermediate values in RAM. Exiting
the app clears the job, including any result the app has yet to collect.
The [AES-256-GCM implementation](vault_gcm.c) checks the full 16-byte tag
before decrypting. The [chip driver](vault_engine.c) uses the SHA and
AES registers directly. SHA-1 is used only for the existing
[TOTP](https://www.rfc-editor.org/rfc/rfc6238) format.

The [random source](vault_random.c) pauses battery measurement to run the
digital SAR ADCs on internal channels while reading the RNG. It restores
the peripheral settings before returning. Its one analogue register goes
through the [PHY's bus code](radio/phy/analog.h), not the boot ROM. See the [ESP32-S3 reference
manual](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=920),
chapters 18, 19, 25 and 39. Failed register checks or repeated adjacent
samples stop the request. These checks cannot establish entropy quality.

`make test-s3-host` exercises authentication failures, the full KDF,
cancellation and ADC handoff with register models. `make test-s3-interop`
uses the simulator's OpenSSL development headers to compare key derivation,
TOTP MACs and encryption in both directions. The [QEMU test](boot/vault_session.c)
uses synthetic input, a disposable FAT32 volume and deterministic test
salt and nonces. It compares both complete files with SHA-256 digests
from the [OpenSSL reference](../../tools/vault/openssl.c), closes and
reopens the package and reads the saved record. Factory packaging excludes
this test image. On-device entropy, timing and card recovery are unverified.
The code has not been independently audited. Packages share system
privileges and the vault cannot protect secrets from a compromised system.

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
