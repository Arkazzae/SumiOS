# Making a release

For maintainers. What the numbers mean is in [versioning.md](versioning.md).

**A release of this system is not written yet.** Releases up to 0.1.0-alpha.6 were built with ESP-IDF: see the tag `last-esp-idf` for how. The Release workflow builds nothing to publish until then. Keep native images and test keys out of the release channels.

## One version, one place

`version.txt` holds the version. The tag is the same with a `v` in front, and the [changelog](../CHANGELOG.md) has a heading with the same number.

## The road to 0.1.0

| Version | Means |
| --- | --- |
| `0.1.0-alpha.1`, `alpha.2`, … | It runs on a device. For people who want to break it |
| `0.1.0-beta.1`, … | Everything planned for 0.1.0 is in. Only fixes from here |
| `0.1.0-rc.1` | Believed to be finished |
| `0.1.0` | The first version that devices find by themselves |

**0.1.0 is done when** the system starts, shows home, launcher, search and settings, remembers its settings, connects to Wi-Fi, keeps the time, sleeps, and can update itself and recover from a broken update. Apps from other sources come after it.

## The installer page

[arkazzae.github.io/SumiOS](https://arkazzae.github.io/SumiOS/) serves
the installer of the newest published release for Chrome and Edge. [The page builder](../tools/site/build.py)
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
python3 tools/site/build.py --tag v0.1.0-alpha.6    # or --release <folder with the files>
python3 -m http.server -d build/site
```

The installer expects `sumios-*` assets with the current 8 MiB release layout.

Before the first deploy, someone with admin rights sets Settings, Pages, Source to GitHub Actions. A release runs the workflow on its tag. If GitHub refuses that deploy because of the rules of the `github-pages` environment, allow tags `v*` there, or start the workflow from `main` by hand.

`make test-site` covers the page, its languages and [a simulated serial
port](../site/test_rom.mjs) with fragmented replies, protection checks,
disconnects and readback failures.

## Check the installed layout over USB

On a Cardputer ADV with 0.1.0-alpha.6 or older, close serial monitors,
install pyserial on Windows and replace PORT with its USB Serial/JTAG port.

```sh
python3 tools/s3_flash.py PORT --check
```

This command checks the chip and protection flags, the 8 MiB bootloader
header, the table against [partitions.csv](../partitions.csv) and the
ROM digest of that table. It then resets the board. It reads no settings
or app data.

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
