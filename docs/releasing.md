# Making a release

For maintainers. What the numbers mean is in [versioning.md](versioning.md).

This procedure still builds the ESP-IDF firmware. The experimental
[native A/B format](../targets/s3/update/README.md) requires its own loader.
The [native installer](../targets/s3/install.md) and its backup tool build
independently with `make s3-factory`. Keep native images and test keys out of
the release channels.

## What a release contains

| File | For |
| --- | --- |
| `sumios-0.1.0-full.bin` | Installing over USB, written from address 0: the system, the official apps and empty settings |
| `sumios-0.1.0.bin` | Updates: only the system, for one slot |
| `sumios-0.1.0.update` | Updating from the microSD card: the signed list and the system |
| `system.json` | The list before it is signed |
| `sumios-0.1.0.elf` | Turning a crash log into names and line numbers |
| `SHA256SUMS` | Checking a download by hand |

Everything stays on GitHub. The files and the tag of a published release are never replaced.

Every push to `main` makes the same files with [`tools/release/pack.py`](../tools/release/pack.py), as the artifact `release` of the Firmware run. A release can therefore be tried before it has a tag.

The [native job](../.github/workflows/native.yml) builds the apps twice with
standalone Xtensa tools, checks both native boot paths in QEMU and assembles
the release app partition from the store. It keeps the independent
[native development disk](../targets/s3/boot/README.md#development-archive)
in a separate `native-qemu` artifact. The current system firmware is
still compiled in an ESP-IDF container. [prepare.py](../tools/release/prepare.py)
checks for test keys and exports its component notices and binary hashes.
The packaging job needs only Python to run `python3 -BS tools/release/pack.py --prepared`
with those inputs under `build/` and the app partition at `build/apps/apps.bin`.
It verifies both ROM image trailers, the partition table and all input hashes.
The separate signature test uses the same `cryptography` package as signing.
The [native public verifier](../targets/s3/update/README.md) checks the
signed list independently. After signing, the release workflow runs it
over the entire update file before uploading that file to the draft.

## One version, one place

`version.txt` holds the version. The tag is the same with a `v` in front, and the [changelog](../CHANGELOG.md) has a heading with the same number. The build stops if they disagree.

## The road to 0.1.0

| Version | Means |
| --- | --- |
| `0.1.0-alpha.1`, `alpha.2`, … | It runs on a device. For people who want to break it |
| `0.1.0-beta.1`, … | Everything planned for 0.1.0 is in. Only fixes from here |
| `0.1.0-rc.1` | Believed to be finished |
| `0.1.0` | The first version that devices find by themselves |

**0.1.0 is done when** the system starts, shows home, launcher, search and settings, remembers its settings, connects to Wi-Fi, keeps the time, sleeps, and can update itself and recover from a broken update. Apps from other sources come after it.

## Steps

1. **Prepare.** Set `version.txt`, and turn `Unreleased` in the changelog into the version and the date. Commit it as `Release 0.1.0-alpha.1`, wait for the tests and try the files from that push on a device. A tag cannot be moved, so a mistake found later costs a number.
2. **Tag.** `git tag -a v0.1.0-alpha.1 -m "SumiOS 0.1.0-alpha.1"`, then push the tag.
3. **Build and sign.** GitHub checks that the tag, `version.txt` and the changelog agree, builds twice and compares the results, runs the tests, and puts the files into a draft. Then it signs `system.json` with the daily key and adds `sumios-0.1.0-alpha.1.update` to the draft.
4. **Try it.** If the draft has the same `SHA256SUMS` as the files from step 1, they are already tried. If not, flash its full image onto a real Cardputer ADV. Also update to it from the previous version with the update file on a card.
5. **Publish.** Versions with a suffix are marked as pre-releases. Publishing runs the Offer workflow, which signs the lists in `updates/` with a fresh expiry and commits them as `Offer 0.1.0-alpha.1`: devices find the version from that moment. Set `version.txt` to the next number, so that nobody takes a build of `main` for this release.

## Release checks

Complete these checks before publishing. Record the candidate commit, artifact checksums,
device revision and results. Repeat the affected checks if the draft differs.

- [ ] Run `make test` with sanitizers. `test_update` checks the format and image writer.
  `test_update_system` runs the OTA worker and trial timers with simulated storage,
  signatures, bootloader and power loss. The separate no-IDF/QEMU prototype does not
  exercise this release's OTA path.
- [ ] On a prepared Cardputer ADV with stable power, verify a fresh installation and an
  upgrade from the previous release using the signed `.update`. Check the expected
  version and slot, first frame, 20-second confirmation, next restart, settings and apps.
- [ ] Check the low-battery refusal below 20%. Interrupt a write on the test unit and
  verify the old system still starts. Confirm rollback on a crash before and after the
  first frame, and on a missed first-frame deadline.
- [ ] With internet radio playing, switch between the launcher, Store and Portal.
  Record minimum free heap and largest free block. Check for crashes, allocation
  failures and memory lost over repeated switches. For an experimental USB build,
  turn device Wi-Fi off, pair over USB, install through the browser, disconnect during
  an update of that app and verify its previous version still opens.

**Destructive device tests.** Use [update](../tests/device/update/run.py) and
[trial](../tests/device/trial/run.py) only on a backed-up test unit with SumiOS in
slot A and a disposable card without `/sumios-test`. They rewrite firmware slots
and OTA selection. The update suite also clears update records and normally restores
slot A at the end. Have a recovery image ready before interrupting power.

## Check the installed layout over USB

On a Cardputer ADV running the release firmware, close serial monitors,
install pyserial on Windows and replace PORT with its USB Serial/JTAG port.

```sh
python3 tools/s3_flash.py PORT --check
```

This command checks the chip and protection flags, the 8 MiB bootloader
header, the table against [partitions.csv](../partitions.csv) and the
ROM digest of that table. It then resets the board. It reads no settings
or app data. This check passed on an ADV. An actual erase, installation
and recovery still need a backed-up test device.

## The installer page

[arkazzae.github.io/SumiOS](https://arkazzae.github.io/SumiOS/) serves
the release installer for Chrome and Edge. [The page builder](../tools/site/build.py)
assembles the [source files](../site/) and a same-origin copy of the
full image in `build/site`. It checks the published digest, partition
table and both ROM image trailers. The page has no npm dependencies.

The [browser adapter](../site/rom.js) uses
[Web Serial](https://developer.chrome.com/docs/capabilities/serial)
to talk directly to the [ESP32-S3 ROM](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/serial-protocol.html).
It checks the downloaded bytes against the SHA-256 in `release.json`
before opening the selected port. It checks the chip ID, protection
flags, SPI flash density and digest support before erasing. The UI
requires the user to select the Cardputer ADV. The chip ID alone cannot
identify the board.

Each packet carries 1024 uncompressed bytes. The installer writes from
64 KiB to the end of flash, checks that range, then writes the first
64 KiB and checks the whole disk before resetting. The ROM's MD5 is
only a transfer check. Installing replaces all flash data, including
settings. Power loss during either write can leave the board unbootable.

Publishing a release runs the Pages workflow, which makes the page for the newest published release, pre-releases included, and deploys it. To make it again by hand, run Pages from the Actions tab. To look at it on a computer:

```sh
make test-site
python tools/site/build.py --tag v0.1.0-alpha.3    # or --release <folder with the files>
python -m http.server -d build/site
```

The installer expects `sumios-*` assets with the current 8 MiB release layout.

Before the first deploy, someone with admin rights sets Settings, Pages, Source to GitHub Actions. A release runs the workflow on its tag. If GitHub refuses that deploy because of the rules of the `github-pages` environment, allow tags `v*` there, or start the workflow from `main` by hand.

`make test-site` covers the page, its languages and [a simulated serial
port](../site/test_rom.mjs) with fragmented replies, protection checks,
disconnects and readback failures. The new installer still needs an
end-to-end test on a backed-up Cardputer ADV before deployment.

## Keys

`python tools/release/keys.py <file outside the repository>` makes a key with a passphrase and prints its public half as a row for `KEYS` in [`components/update/include/update/keys.h`](../components/update/include/update/keys.h). The first row is the daily key, the second the spare, kept somewhere else. A key reaches devices only in a release, so add both before the first one that should update.

GitHub signs with the daily key, from two secrets of the repository: `SUMIOS_SIGNING_KEY`, the key file as keys.py writes it, and `SUMIOS_SIGNING_PASSPHRASE`. The spare is never given to GitHub: if the daily key leaks, a release signed with the spare can carry a new daily key. To sign by hand, `python tools/release/sign.py` asks for the passphrase, or takes it from `SUMIOS_KEY_PASSPHRASE`. The Offer and Update lists workflows push to `main` with the workflow's own token, so if `main` is ever protected, they need a token that may push past the protection.

## Renewing the lists

A list in `updates/` expires 180 days after it was signed (`--days` changes that), and devices then say that it is out of date. Every Monday the Update lists workflow signs again each list that expires within 30 days and commits it. If that fails, GitHub sends the usual mail about a failed run. To do it by hand, with nothing else changed:

```sh
python tools/release/sign.py --renew --key <daily key>
```

Then commit `updates/`. GitHub stops scheduled workflows in a repository with no activity for 60 days, so keep a reminder of your own too.

## When it goes wrong

A published version is never replaced and devices never go back by themselves. Mark the bad one as a pre-release, so that no more devices find it, and publish the next number with the fix. There are no fixes for older lines: the newest one is the one that gets them.

## Writing the changelog

One line per change somebody would notice, in the words of the person holding the device. The newest is at the top, under `Added`, `Changed`, `Fixed` or `Removed`. Changes nobody can see stay in the commit history.
