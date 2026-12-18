# Making a release

For maintainers. What the numbers mean is in [versioning.md](versioning.md).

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

## The installer page

[arkazzae.github.io/SumiOS](https://arkazzae.github.io/SumiOS/) installs the newest release from Chrome or Edge, over Web Serial. Its sources are in [`site/`](../site/), and [`tools/site/build.py`](../tools/site/build.py) puts them together with the release's full image in `build/site`. The image is served from the page's own address, because a page cannot read GitHub's release downloads, and the page checks its SHA-256 before writing anything. esptool-js comes from npm at the version in `site/package-lock.json`, and its licence goes with the page as `licences.txt`.

Publishing a release runs the Pages workflow, which makes the page for the newest published release, pre-releases included, and deploys it. To make it again by hand, run Pages from the Actions tab. To look at it on a computer:

```sh
npm ci --prefix site
python tools/site/build.py --tag v0.1.0-alpha.3    # or --release <folder with the files>
python -m http.server -d build/site
```

The page only knows releases whose files are named `sumios-*`, so from 0.1.0-alpha.3 on.

Before the first deploy, someone with admin rights sets Settings, Pages, Source to GitHub Actions. A release runs the workflow on its tag. If GitHub refuses that deploy because of the rules of the `github-pages` environment, allow tags `v*` there, or start the workflow from `main` by hand.

Installing from the page has only been tried in a browser without a device: the page, its languages, the checks of the image and a browser without Web Serial. Writing to a Cardputer has not been tried yet.

## Keys

`python tools/release/keys.py <file outside the repository>` makes a key with a passphrase and prints its public half as a row for `KEYS` in [`components/system/src/update.c`](../components/system/src/update.c). The first row is the daily key, the second the spare, kept somewhere else. A key reaches devices only in a release, so add both before the first one that should update.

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
