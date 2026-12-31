# Contributing

SumiOS is young, so a good question or a measurement is worth as much as code.

## What helps now

- **A Cardputer ADV on your desk.** Much of the system has only run in an emulator. [What works](docs/owner/README.md#what-works) says what has not run on a board, and section 9 of [hardware.md](docs/hardware.md) what is still unmeasured.
- **Code for the next milestone.** They are in the [development plan](docs/roadmap.md), and open tasks are in the [issues](../../issues).
- **Corrections.** If a document is wrong, open an issue and say how you know.
- **Your language.** A translation is one file, and you can add it in the browser: [translating.md](docs/translating.md).

For anything larger than a fix, open an issue first. It is no fun to finish something and then hear that it does not fit.

**Your own app does not have to be here.** It belongs in your repository, and people copy the package to their card: [Your first app](docs/first-app.md). Official apps are a short list on purpose. If yours is going to join the Store, put your name or nickname in [`author`](docs/reference/app-json.md) in its `app.json`, and the shelf it belongs on in `category`. The Store shows the author on the app's page.

## Building

Drawing code, apps and their tests run on a computer. You need `make`, a C compiler, `python3`, OpenSSL 3 and Node 20. If OpenSSL is installed in an unusual place, set `OPENSSL_ROOT`.

```sh
make test
```

The system itself needs [Xtensa GCC 15.2](targets/s3/README.md#build-and-preview). No SDK is needed. The first build fetches Espressif's Wi-Fi libraries by their SHA-256 and keeps them in `.cache/vendor`. `S3_VENDOR_ON=0 make s3-apps` builds a system without Wi-Fi and without them.

```sh
make s3         # the desktop with the built-in tools
make s3-apps    # with microSD storage and six preinstalled apps
```

With Espressif QEMU, `make test-s3` checks the cold boot and `make test-s3-apps` the apps, updates and recovery. None of these targets touches a device, and once the libraries are there none needs the network. The emulator has no radio, so its images are built without the Wi-Fi driver. `make test-s3-product` starts the system with it, up to the first picture.

`make s3-factory` builds the [installer](targets/s3/install.md), which backs up the whole flash and replaces it. Check it without a device:

```sh
python3 -IBS build/s3/sumios-s3-install.pyz check
```

Some things can only be tested on a device. The tests below run from memory over USB, on a board that starts SumiOS from slot A, and write no flash: [services](tests/device/services/ram.py), [display](tests/device/display/README.md), [clock](tests/device/clock/README.md) and [USB drive](tests/device/drive/README.md). Read a test's page before you run it.

## Code

- C17, formatted with the `.clang-format` in the repository.
- Nothing includes SDK headers, and `components/audio`, `components/gfx` and `components/ui` also build on a computer.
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
4. If someone using SumiOS would notice, add a line to the top of [CHANGELOG.md](CHANGELOG.md) in their words. "Songs no longer skip when the card is slow" is good, "fix ring buffer underrun" is not.

Write commit messages as a short instruction, such as `Draw the battery outline`.

## Being here

Be kind, assume good intent and argue about the code. People who make others feel unwelcome will be asked to leave.

By sending a change you agree that it is published under the [MIT licence](LICENSE) of this project.
