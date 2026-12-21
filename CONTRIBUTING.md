# Contributing

SumiOS is young, so a good question or a measurement is worth as much as code.

## What helps now

- **A Cardputer ADV on your desk.** Several decisions wait for measurements on the real device. They are listed in [rendering.md](docs/rendering.md#to-measure-first) and in section 9 of [hardware.md](docs/hardware.md).
- **Code for the current step.** The order of work is in [architecture.md](docs/architecture.md#order-of-work), and open tasks are in the [issues](../../issues).
- **Corrections.** If a document is wrong, open an issue and say how you know.
- **Your language.** A translation is one file, and you can add it in the browser: [translating.md](docs/translating.md).

For anything larger than a fix, open an issue first. It is no fun to finish something and then hear that it does not fit.

**Your own app does not have to be here.** It belongs in your repository, and people copy the package to their card: [Your first app](docs/first-app.md). Official apps are a short list on purpose.

## Building

Drawing code, apps and their tests run on a computer. You need `make`, a C compiler, `python3` and OpenSSL 3. If it is installed in an unusual place, set `OPENSSL_ROOT`.

```sh
make test
```

For the [native ESP32-S3 port](targets/s3/README.md), add Xtensa GCC and run `make s3`. With Espressif QEMU, run `make test-s3` for cold boot and `make test-s3-apps` for execution from flash. These targets operate offline. Keep native images separate from release updates.

`make s3-factory` builds an experimental [Cardputer ADV installer](targets/s3/install.md) with full flash backup and restore. Verify it without a device using `python3 -IBS build/s3/sumios-s3-install.pyz check`. The current installation tests run on virtual flash.

The release firmware needs [ESP-IDF 6.1.1](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/get-started/). It has the home screen, the launcher, search and settings, and opens installed apps. It logs over USB.

```sh
idf.py build
idf.py -p <port> flash monitor
```

Apps are not part of the firmware. `python tools/apps/build.py --flash <port>` installs the official ones and **replaces every app on the device**. It needs Xtensa GCC, pyserial and a board with the 8 MB release layout. Its transfer was tested only with a simulated serial port.

This replaces whatever is on the device. To be able to go back, save it first with `esptool -p <port> read-flash 0 0x800000 backup.bin`. If the device does not answer, hold G0 while you plug it in.

Some things can only be tested on a device:

- `python tests/device/trial/run.py <port>` installs five updates, four of them broken, and checks that the previous system comes back.
- `python tests/device/update/run.py <port>` installs updates from the microSD card: a good one, and ones with a wrong signature, a wrong hash, cut off, for another board, and one that crashes on trial and is then remembered. It works in `/sumios-test`, which it removes, and puts slot A back as it was. With `--network` it looks online instead, which needs a stored network.
- `python tests/device/window/run.py <port>` runs an app straight from flash, then replaces it, stops it and lets it crash.
- `python tests/device/radio/run.py <port>` measures what Wi-Fi and Bluetooth cost in memory and time.
- `python tests/device/apps/run.py <port>` installs test apps, opens and closes them 100 times, measures them, and checks broken packages, stuck apps and crashes.
- `python tests/device/services/run.py <port>` checks files, sound and the motion sensor. It needs a microSD card and works only in its folder `sumios-test`, which it removes.

## Code

- C17, formatted with the `.clang-format` in the repository.
- `components/audio`, `components/gfx` and `components/ui` never include Espressif headers, so they build on a computer.
- Nothing that draws, plays sound or handles input allocates memory while running.
- Every assembly routine has a C version that gives the same result, and a test that compares them. Say what it gained, measured on the device.
- A comment explains why, not what. The code already says what.
- A fact about the hardware needs a source: a datasheet page, a file with a line number or your own measurement.
- No new dependency without talking about it first.

## Changes people can see

The look is described in [design.md](docs/design.md). Screens are compared with approved pictures, so a changed pixel fails a test. If the change is intended, include the new picture.

## Pull requests

1. One change per pull request.
2. Explain the problem, then the solution. Add a picture if it changes the screen.
3. Say how you tested it, and on which device.
4. If someone using SumiOS would notice, add a line to the top of [CHANGELOG.md](CHANGELOG.md) in their words. "Songs no longer skip when Wi-Fi reconnects" is good, "fix ring buffer underrun" is not.

Write commit messages as a short instruction, such as `Draw the battery outline`.

## Being here

Be kind, assume good intent and argue about the code. People who make others feel unwelcome will be asked to leave.

By sending a change you agree that it is published under the [MIT licence](LICENSE) of this project.
