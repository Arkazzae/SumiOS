# Making a release

For maintainers. What the numbers mean is in [versioning.md](versioning.md).

The system is installed on one Cardputer ADV: [what works](owner/README.md#what-works) says what has run there.

## One version, one place

`version.txt` holds the version. The tag is the same with a `v` in front, and the [changelog](../CHANGELOG.md) has a heading with the same number.

## Keep installed apps working offline

Before each release, copy the public list and signature from the previous release into
`updates/previous/`. For alpha.11 the previous tag is `v0.1.0-alpha.10`.

```sh
previous=v0.1.0-alpha.10
git show "$previous:updates/sumios-apps.list" > updates/previous/sumios-apps.list
git show "$previous:updates/sumios-apps.list.sig" > updates/previous/sumios-apps.list.sig
python3 -B tools/release/apps_list.py --published
```

Commit both files. The check verifies the signatures and confirms that the snapshot came from the public history. After merging the catalogue into main, wait for the Apps list workflow to finish and check the commit to tag with `python3 tools/release/apps_list.py --check updates/sumios-apps.list`. This also gives the next release a snapshot that includes all of today's apps.

## The files

| File | For |
| --- | --- |
| `sumios-V-full.bin` | The whole flash. The [installer page](#the-installer-page) writes it |
| `sumios-V-install.pyz` | The same image with an [installer](../targets/s3/install.md) that saves a backup first |
| `sumios-V.s3u` | The signed [update file](../targets/s3/update/README.md) for a device that runs this system |
| `system.json` | The version, size and SHA-256 of the update file, for the [lists](versioning.md#the-lists-of-updates) |
| `sumios-V.elf` | Symbols for reading crash reports |
| `sumios-V-licences.txt` | The licences of everything in the files |
| `SHA256SUMS` | The SHA-256 of all the files above |
| `notes.md` | The text of the release: its section of the changelog and [how to install](../tools/release/install.md) |

## Make a release on GitHub

1. Write the number in `version.txt` and its section in the changelog, publish the apps as in step 1 [below](#make-a-release-by-hand), and commit.
2. Push the tag `vV`. The Release workflow runs the tests, fetches Espressif's Wi-Fi libraries by their SHA-256, builds, packs, signs with the daily key and makes a draft with all the files. It stops before the draft if anything fails.
3. Try the files of the draft on a device: install, restore the backup, install again and update from the version before. Nothing here replaces this step.
4. Publish the draft. The Offer workflow then signs the `s3-` lists and commits them to `main`, and the Pages workflow makes the installer page again.

The system does not look for updates over the network yet, so no device reads the `s3-` lists today.

## Make a release by hand

You need the [tools for the build](../targets/s3/README.md#build-and-preview), the daily key and, in a Python environment, `pip install cryptography`. `V` is the version, such as `0.2.0-alpha.1`.

1. Write the number in `version.txt` and its section in the changelog. Publish the apps: `python3 tools/apps/publish.py` builds each one whose version is new. An app that changed only because the SDK did needs a higher version too, or the next step stops at it. Commit, and tag that commit `vV`.
2. Build and pack. This makes every file that needs no key, in `build/release`:

   ```sh
   make s3-release TAG=vV
   ```

3. Sign. This adds the update file, then `system.json`, then `SHA256SUMS` over all of them:

   ```sh
   python tools/release/sign.py build/release --key <daily key>
   ```

   A file is signed once. Another signature makes another file, so the command refuses a folder that is signed already.
4. Try the files on a device: install, restore the backup, install again and update from the version before. Nothing here replaces this step.
5. Make a draft, look at it and publish it. Leave out `--prerelease` for a version without a suffix:

   ```sh
   cd build/release
   gh release create vV --draft --prerelease --verify-tag --title "SumiOS V" \
     --notes-file notes.md sumios-V* system.json SHA256SUMS
   ```

6. Offer it to devices, only after it is published:

   ```sh
   python tools/release/sign.py --offer build/release --key <daily key>
   ```

   This writes `updates/s3-test.json`, and `updates/s3-stable.json` for a version without a suffix. Commit `updates/` to `main`. The system does not look for updates over the network yet, so no device reads these lists today.

### What stops a bad release

- `pack.py` compares the tag, `version.txt`, the changelog, the loader and the version the system shows. It takes the files of one build only: it makes the system's image from its symbols again and compares every part of the full image.
- `pack.py` refuses a system or a loader that trusts any key but the ones in [`keys.h`](../components/update/include/update/keys.h). `sign.py` refuses a key that is not there. A key added to `keys.h` itself is only caught by whoever reads the change.
- `pack.py` refuses a system without Wi-Fi, such as the one that `make test-s3-apps` leaves in `build/s3`, and one with a library in it whose licence is not in `licences.txt`. [`libs.json`](../targets/s3/vendor/libs.json) says whose each fetched file is.
- With a tag, every app in the image has to be the package published under its version.
- `sign.py` runs the device's own update code and loader over the files before it writes them ([`check_release.c`](../tools/release/check_release.c)), and reads `SHA256SUMS` before it signs or offers.

`make test-s3-release` tries all this on the current build with a key made for the run, and `python3 tests/test_release.py` with broken files and lists.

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
full image in `build/site`. It checks the published digest, then the
image as the [installer](../tools/s3_factory.py) does: partition table,
loader, system, rescue image, apps and the erased rest. It refuses an
image of another layout. The
workflow then fails and the published page stays. The page has no npm
dependencies.

The [browser adapter](../site/rom.js) uses
[Web Serial](https://developer.chrome.com/docs/capabilities/serial)
to talk directly to the [ESP32-S3 ROM](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/serial-protocol.html).
It checks the downloaded bytes against the SHA-256 in `release.json`
before opening the selected port, and that the image has the layout
that `release.json` gives. It checks the chip ID, protection
flags, SPI flash density and digest support before erasing. The UI
requires the user to select the Cardputer ADV. The chip ID alone cannot
identify the board.

Each packet carries 1024 uncompressed bytes. The installer writes from
64 KiB to the end of flash, checks that range, then writes the first
64 KiB and checks the whole disk before resetting. The ROM's MD5 is
only a transfer check. Installing replaces all flash data, including
settings, and the page makes no backup. Power loss during either write
can leave the board unbootable.

Publishing a release runs the Pages workflow, which makes the page for the newest published release, pre-releases included, and deploys it. To make it again by hand, run Pages from the Actions tab. With no published release, the page says that there is no version to install yet. To look at it on a computer:

```sh
make test-site
python3 tools/site/build.py --release build/release    # or --tag vV for a published one
python3 -m http.server -d build/site
```

Before the first deploy, someone with admin rights sets Settings, Pages, Source to GitHub Actions. A release runs the workflow on its tag. If GitHub refuses that deploy because of the rules of the `github-pages` environment, allow tags `v*` there, or start the workflow from `main` by hand.

`make test-site` covers the page, its languages and [a simulated serial
port](../site/test_rom.mjs) with fragmented replies, protection checks,
disconnects and readback failures.

## Check the installed layout over USB

On a Cardputer ADV, close serial monitors,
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

GitHub signs with the daily key, from two secrets of the repository: `SUMIOS_SIGNING_KEY`, the key file as keys.py writes it, and `SUMIOS_SIGNING_PASSPHRASE`. The spare is never given to GitHub: if the daily key leaks, a release signed with the spare can carry a new daily key. To sign by hand, `python tools/release/sign.py` asks for the passphrase, or takes it from `SUMIOS_KEY_PASSPHRASE`. The Offer, Update lists and Apps list workflows push to `main` with the workflow's own token, so if `main` is ever protected, they need a token that may push past the protection.

The [list of official apps](versioning.md#where-it-is-published) does not expire, but its signature has to be by a key in the source. Take a key out of `KEYS` only when the list on `main` is signed by another one. With a new key in the secrets, the next change of the packages does that.

## Renewing the lists

A list in `updates/` expires 180 days after it was signed (`--days` changes that), and devices then say that it is out of date. Every Monday the Update lists workflow looks for a list that expires within 30 days. If there is one, it signs all of them again and commits them. If that fails, GitHub sends the usual mail about a failed run. To do it by hand:

```sh
python tools/release/sign.py --renew --key <daily key>
```

Then commit `updates/`. GitHub stops scheduled workflows in a repository with no activity for 60 days, so keep a reminder of your own too.

## When it goes wrong

A published version is never replaced and devices never go back by themselves. Revert the commit that offered the bad one in `updates/`, so that no more devices find it, and publish the next number with the fix. The installer page serves the newest published release until then. There are no fixes for older lines: the newest one is the one that gets them.

## Writing the changelog

One line per change somebody would notice, in the words of the person holding the device. The newest is at the top, under `Added`, `Changed`, `Fixed` or `Removed`. Changes nobody can see stay in the commit history.
