# Versions and updates

This is the plan. The rules below become a promise with version 1.0. Until then anything can change.

## Three numbers

| Number | Example | Says |
| --- | --- | --- |
| System version | `1.4.2` | Which SumiOS is running |
| App interface | `3` | Which functions an app may call |
| File format | `1` | How to read `sumios.json`, packages and update files |

## System version

| Part | Goes up when |
| --- | --- |
| Patch, `1.4.2` → `1.4.3` | Something is fixed |
| Minor, `1.4` → `1.5` | Something is added. Every app keeps working |
| Major, `1` → `2` | Support for old app interfaces ends |

A version that is still being tried out has a suffix: `0.1.0-alpha.1`, then `beta`, then `rc`.

## App interface

The interface is one whole number. The system supports a range, from `api_min` to `api_max`, and an app states the one it was built for. The app runs when its number is in the range. Today the range is one number: this system runs only apps built for the interface it has itself, so an app for an older one has to be built again.

- All functions are in one table, in the order of [`sdk/exports.h`](../sdk/exports.h). New ones are added at its end, and the number goes up by one.
- A package also says how long a table it needs, counted by the tool that makes it. A forgotten number therefore cannot make an app jump to nowhere.
- A structure only grows at its end. The system knows from the number an app was built for how much of it the app has.
- An existing function never changes its meaning, arguments or place. A better version is a new function.
- A correction that could break an app applies only to apps built for the new number.
- The addresses in [`sdk/package.h`](../sdk/package.h) belong to the interface too.
- `api_min` goes up only with a major system version.
- An app outside the range stays installed and says what it needs: a newer SumiOS or a newer version of itself.

| Interface | Since | SDK slots | Added |
| --- | --- | --- | --- |
| 1 | 0.1.0-alpha.1 | 91 | |
| 2 | 0.1.0-alpha.2 | 100 | `os_city_name`, `os_city_offset`, `os_city_find` and `os_play` through `os_stop` |
| 3 | 0.1.0-alpha.3 | 103 | `os_forget`, `os_zone_offset`, `gfx_surface_dirty` |
| 4 | 0.1.0-alpha.7 | 140 | `os_weather_request`, `os_weather_read`, `os_play_album`, `os_play_compact`, `os_chat_settings` through `os_chat_select`, `os_vpn_status` through `os_vpn_mode`, and everything from `os_request` to `os_memory` |
| 4 | 0.1.0-alpha.9 | 142 | `os_steps`, `os_http_stream` |
| 4 | 0.1.0-alpha.10 | 150 | `os_notify`, `os_notify_cancel`, `os_opener`, `os_open_with`, `os_opened`, `os_frame_acquire`, `os_frame_bgr555`, `os_frame_ready` |
| 4 | 0.1.0-alpha.12 | 157 | `os_become`, `os_became`, `os_flash_room`, `os_flash_start`, `os_flash_add`, `os_become_with`, `os_kept` |

## Settings

A new version may add settings. It never changes the meaning of an old one and never deletes one, because the previous version has to be able to start again at any moment.

## File formats

Every file starts with its format number. An unknown number is refused with a message that says so. Nothing is guessed.

A package header only grows at its end, and says how long it is, so the format number stays. Since 0.1.0-alpha.2 it ends with the app's group and the offset of its names in other languages. A package from before has a shorter header. It stays valid, and the system reads its group as none and finds no other names.

## System updates

**Only the system updates itself. Apps never do.** An app has full access to the device, so a new version of somebody else's code is installed only when you choose it.

An update is the file `SUMIOS.S3U` on the microSD card: a header of 256 bytes that ends with its signature, then the system image. Nothing installs by itself. The device checks the whole file, you choose **Install now**, and it needs at least 20% of battery. The new version goes into the slot that is not running and gets one try, as [architecture.md](architecture.md#system-updates) describes. The device never installs an older version or the same one. [The update page](../targets/s3/update/README.md) has the format.

There is no update over the network yet. The [lists](#the-lists-of-updates) for it have their format and their tools, but the system does not look at them.

The device trusts two keys, one for daily use and a spare that is kept somewhere else. A new key arrives in a release signed with an old one. Private keys are never in the repository. A build without keys refuses every update.

## The lists of updates

A list in `updates/` names the newest version. The system will read them once it looks for updates over the network:

| List | Names | `board` | `url` points at |
| --- | --- | --- | --- |
| `s3-stable.json` | The newest version without a suffix | `cardputer-adv-s3` | `sumios-V.s3u` |
| `s3-test.json` | The newest version, trial ones included | `cardputer-adv-s3` | `sumios-V.s3u` |

A test version is only in the test list. A list expires 180 days after it was signed and is [signed again](releasing.md#renewing-the-lists) by a workflow.

```json
{
  "format": 1,
  "version": "1.4.3",
  "board": "cardputer-adv-s3",
  "api_min": 4,
  "api_max": 4,
  "size": 1468416,
  "sha256": "…",
  "url": "https://github.com/Arkazzae/SumiOS/releases/download/v1.4.3/sumios-1.4.3.s3u",
  "notes": ["Faster launcher", "Longer battery life"],
  "expires": 1797000000
}
```

`size` and `sha256` are those of the whole file at `url`, the signed header of an `.s3u` included. A device reads at most 2048 bytes, up to four notes of 79 bytes each and an address of 255 bytes that starts with `https://`.

`<list>.json.sig` holds the signature of the exact bytes of the list: a format byte, a byte that names the key, and 64 bytes of ECDSA P-256 over SHA-256. `expires` is in UTC seconds.

## The list of official apps

Official packages start without a question, and [any other](apps.md#trust) only when the owner allowed it. The system knows the official ones from one signed list, not from a hash of each app in the firmware. A new app or app version then needs a new list, not a new system.

```text
sumios-apps 1 7
app calculator 1.1.0 22564 9b67125e168105ac3974926316f484e0f46d643020b56efd94533411a3b39536
app clock 1.0.2 12068 4bd8a719…
portal radio 1.1.0 4096 ab12…
```

The first line is the format tag `sumios-apps`, the format `1` and the number of the list. Every other line is one package version: its kind, id, version, size in bytes and SHA-256.

- The kind is `app`, a package, or `portal`, the [window an app brings to the Portal](portal.md#windows-that-apps-bring). A `portal` line comes from the version's `portal` in `sumios.json`. The device serves no windows yet. When it does, it serves only one whose size and SHA-256 a `portal` line names.
- The id is 1 to 15 of `a-z`, `0-9` and `-`. The version is 1 to 15 of `0-9`, `A-Z`, `a-z`, `.` and `-`.
- The number of the list and the size are decimal, from 1 to 4294967295, without a leading zero. The SHA-256 is 64 lower-case hex digits.
- Fields are separated by one space. Every line ends with LF, the last one too. There is no CR, no empty line and no space at the end of a line.
- The lines rise strictly by kind, then id, then version, compared byte by byte. So no package version is named twice.
- The whole list has at most 7680 bytes.

A device refuses a list that breaks any of these rules. A list never parses as an update list, nor an update list as a list of apps, because each starts in its own way.

`<list>.sig` signs the exact bytes the same way as the update lists: the format byte `1`, the number of the key, and 64 bytes of ECDSA P-256 over SHA-256. The same two keys sign both.

The list has no expiry. A device never takes a list with a lower number, and takes one with the same number only if its bytes are the same.

`tools/release/apps_list.py` makes the list. On the card, the list is `/apps/sumios-apps.list` with `/apps/sumios-apps.list.sig`.

The system keeps the newest valid list in two copies of 8 KB at 0xb000 and 0xd000, between the start choice and the settings. Each copy has a header with the signature, a commit word and the list. A new list goes into the older copy and is read back before its commit word is written, so a lost battery leaves either list valid.

### Which versions it names

- Every version in `sumios.json` for interface 4 or higher. No system that reads the list runs an app for an older interface.
- Superseded versions, those that `sumios.json` has no more, so that a new list does not stop an app that is not updated yet. The newest two of each app stay, in the order that the device compares versions in. A version's `portal` line stays and goes with it.

An installed official app opens offline as long as the list on the device or the system's own table names its version. The table includes the packages built with the system and the public list at build time. It also keeps the newest app per id from the previous release's signed public list in `updates/previous/`. Refreshing the Store can then drop a superseded version from the list without preventing an offline start after a system update. The snapshot adds no Portal windows or Store offers.

Superseded versions come from the list before, after its signature was checked, and need no file in `store/`. If the list would have more than 7680 bytes, some of them go: the second one of each app first, by id, then the only one left. If it still does not fit, it is not signed.

**Withdrawing a version.** Take it out of `sumios.json` if it is there, and add a line to `updates/withdrawn.txt`. The file need not exist until then:

```text
# <id> <version>
radio 1.0.0  # why
```

The next list leaves the version out, and it stays out while the line is there. New builds exclude it from both public lists when constructing their table. A system that already has the version in its own table still opens it. A line for a version that is still in `sumios.json`, or that no list ever named, is a mistake, and nothing is signed. Being absent from `sumios.json` does not withdraw a version.

### Where it is published

The list belongs in `updates/sumios-apps.list` on `main`, with `updates/sumios-apps.list.sig` next to it. The Apps list workflow makes both on GitHub, first for 0.1.0-alpha.8. It runs when `sumios.json` or `updates/withdrawn.txt` changes on `main`, and by hand from the Actions tab.

- The number is that of the list before plus 1, or 1 for the first. When the lines stay the same, nothing is signed or committed.
- Nothing is signed if a package or window of `sumios.json` is missing from `store/` or differs, or if the list before does not parse or has a wrong signature.
- The first list has no list before it. It takes the superseded versions from `sumios.json` at the tag of the newest release with other packages than today, and checks their files in `store/` at that tag.
- The list is checked against `sumios.json` and with the public keys in the source before it goes to `main`.

For a few minutes after a change to `sumios.json`, `main` still has the list before. A new version is not official until the new list is there. If the run fails, the old list stays until someone runs it again.

The [Dev Store workflow](../.github/workflows/dev-apps.yml) publishes its own numbered list and signature in `updates/dev/` on `dev`. It uses the repository secret `SUMIOS_DEV_APPS_KEY`. Only dev builds accept that key for app lists. Run `python3 tools/release/dev_apps.py` with the Python package `cryptography` and a full checkout to verify the dev list against the packages and history.

The release workflow signs the public list on `main` after merging a change to `sumios.json`. The tests check a list that is in the repository by itself: it parses, a key in the source signed it, and its number is not lower than that of any list committed before. `apps_list.py --published` does the same and also checks `updates/withdrawn.txt`. `--check` compares a list with `sumios.json`, and `--update` without a key says whether a new list is needed.
