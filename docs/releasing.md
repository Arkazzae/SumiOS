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
3. **Build.** GitHub checks that the tag, `version.txt` and the changelog agree, builds twice and compares the results, runs the tests, and puts the files into a draft.
4. **Sign.** Download `system.json` and `sumios-0.1.0-alpha.1.bin` from the draft into a folder, then on your own computer `python tools/release/sign.py <folder> --key <daily key>`. It checks them against each other, shows the list, asks for the passphrase and writes `sumios-0.1.0-alpha.1.update` and `updates/`. Add the update file to the draft.
5. **Try it.** If the draft has the same `SHA256SUMS` as the files from step 1, they are already tried. If not, flash its full image onto a real Cardputer ADV. Also update to it from the previous version with the update file on a card.
6. **Publish.** Versions with a suffix are marked as pre-releases. Then commit `updates/` as `Offer 0.1.0-alpha.1`: devices find the version from that moment. Set `version.txt` to the next number, so that nobody takes a build of `main` for this release.

## Keys

`python tools/release/keys.py <file outside the repository>` makes a key with a passphrase and prints its public half as a row for `KEYS` in [`components/system/src/update.c`](../components/system/src/update.c). The first row is the daily key, the second the spare, kept somewhere else. A key reaches devices only in a release, so add both before the first one that should update.

## Renewing the lists

A list in `updates/` expires 180 days after it was signed (`--days` changes that), and devices then say that it is out of date. Every Monday the Update lists workflow fails when one expires within 30 days, which sends the usual mail. To sign them again with nothing else changed:

```sh
python tools/release/sign.py --renew --key <daily key>
```

Then commit `updates/`. GitHub stops scheduled workflows in a repository with no activity for 60 days, which is exactly when a list is forgotten, so keep a reminder of your own too.

## When it goes wrong

A published version is never replaced and devices never go back by themselves. Mark the bad one as a pre-release, so that no more devices find it, and publish the next number with the fix. There are no fixes for older lines: the newest one is the one that gets them.

## Writing the changelog

One line per change somebody would notice, in the words of the person holding the device. The newest is at the top, under `Added`, `Changed`, `Fixed` or `Removed`. Changes nobody can see stay in the commit history.
