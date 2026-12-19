# Versions and updates

This is the plan. The rules below become a promise with version 1.0. Until then anything can change.

## Three numbers

| Number | Example | Says |
| --- | --- | --- |
| System version | `1.4.2` | Which SumiOS is running |
| App interface | `3` | Which functions an app may call |
| File format | `1` | How to read `sumios.json`, packages and the update file |

## System version

| Part | Goes up when | Installs |
| --- | --- | --- |
| Patch, `1.4.2` → `1.4.3` | Something is fixed | By itself |
| Minor, `1.4` → `1.5` | Something is added. Every app keeps working | By itself |
| Major, `1` → `2` | Support for old app interfaces ends | Only after asking |

A version that is still being tried out has a suffix: `0.1.0-alpha.1`, then `beta`, then `rc`. These are for people who ask for them. A device never installs one by itself.

Before a major version is installed, the device lists the installed apps that would stop working.

## App interface

The interface is one whole number. The system supports a range, from `api_min` to `api_max`, and an app states the one it was built for. The app runs when its number is in the range.

- All functions are in one table, in the order of [`sdk/exports.h`](../sdk/exports.h). New ones are added at its end, and the number goes up by one.
- A package also says how long a table it needs, counted by the tool that makes it. A forgotten number therefore cannot make an app jump to nowhere.
- A structure only grows at its end. The system knows from the number an app was built for how much of it the app has.
- An existing function never changes its meaning, arguments or place. A better version is a new function.
- A correction that could break an app applies only to apps built for the new number.
- The addresses in [`sdk/package.h`](../sdk/package.h) belong to the interface too.
- `api_min` goes up only with a major system version.
- An app outside the range stays installed and says what it needs: a newer SumiOS or a newer version of itself.

Every build compares `sdk/` with the last release, including the layout of structures and the values of constants, and fails if something was changed instead of added.

| Interface | Since | Added |
| --- | --- | --- |
| 1 | 0.1.0-alpha.1 | |
| 2 | 0.1.0-alpha.2 | Cities: `os_city_name`, `os_city_offset`, `os_city_find`. Sound that goes on: `os_play` to `os_stop` |
| 3 | 0.1.0-alpha.3 | `os_forget`, `os_zone_offset`, `gfx_surface_dirty` |
| 4 | 0.1.0-alpha.6 | `os_weather_request`, `os_weather_read`, `os_play_album`, `os_play_compact`, `os_chat_settings` through `os_chat_select`, `os_vpn_status` through `os_vpn_mode` |

## Settings

A new version may add settings. It never changes the meaning of an old one and never deletes one, because the previous version has to be able to start again at any moment.

## File formats

Every file starts with its format number. An unknown number is refused with a message that says so. Nothing is guessed.

A package header only grows at its end, and says how long it is, so the format number stays. Since 0.1.0-alpha.2 it ends with the app's group and the offset of its names in other languages. A package from before has a shorter header. It stays valid, and the system reads its group as none and finds no other names.

## System updates

**Only the system updates itself. Apps never do.** An app has full access to the device, so a new version of somebody else's code is installed only when you choose it. The store shows which apps have one.

1. Once a day, while it is online, the device downloads the signed list of the newest version from the project's repository. It is a plain download: no account and nothing sent about the device. Settings then show the version next to Update.
2. Nothing is installed by itself. On the update page, Enter installs what was found, with the battery at 20% or more and no app open. Esc stops it until the last byte is checked, and the old version stays.
3. The new version is written to the slot that is not running, read back and compared with the SHA-256 in the signed list. Only then is it chosen to start next, and the device restarts into it.
4. It runs on trial, as described in [architecture.md](architecture.md#system-updates). If it does not start, the previous version comes back and says so once.

A version that failed its trial is not offered again on its own, only when you look for updates. One that only lost power on its way may be tried once more. The device never installs an older version or the same one, from the network or from the card.

An update can also come from the microSD card: `sumios-<version>.update` in its root. It holds the same signed list and the image, so it is checked the same way.

Settings, Device, Test versions says whether versions with a suffix are offered. It starts on when the running version has a suffix itself.

## The update list

```json
{
  "format": 1,
  "version": "1.4.3",
  "board": "cardputer-adv",
  "api_min": 1,
  "api_max": 3,
  "size": 1468416,
  "sha256": "…",
  "url": "https://github.com/Arkazzae/SumiOS/releases/download/v1.4.3/sumios-1.4.3.bin",
  "notes": ["Faster launcher", "Longer battery life"],
  "expires": 1797000000
}
```

The device reads `updates/stable.json`, or `updates/test.json` with test versions on, from the repository through `https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/updates/`. "Not found" means that there is no update.

A second file, `<list>.json.sig`, holds the signature of the exact bytes of the list: a format byte, a byte that names the key, and 64 bytes of ECDSA P-256 over SHA-256. The checksum inside the list then vouches for the download.

`expires` is in UTC seconds. Without it anyone who can answer the device could serve an old list for ever and keep it from its updates. A list from the network is believed only before it expires, by a clock set from the network, and never if it expired before the running version was built. Without such a clock, or with an old list, the update page says that the list is out of date. It never says then that this is the newest version. With the automatic clock off, the network sets no clock, so a list can be checked only while the clock is not behind the last time it did. A file on the card has no clock to go by, so its list does not expire.

The update file on the card is `SUMIOSUP`, the format byte, three zero bytes, the lengths of the list, the signature and the image as 32-bit little-endian numbers, then those three.

The device trusts two keys, one for daily use and a spare that is kept somewhere else. A new key arrives in a release signed with an old one. Private keys are never in the repository or on GitHub, so someone who takes over the account still cannot update your device. A build without keys refuses every update.

How a release is made is in [releasing.md](releasing.md).
