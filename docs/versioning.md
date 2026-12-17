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

## Settings

A new version may add settings. It never changes the meaning of an old one and never deletes one, because the previous version has to be able to start again at any moment.

## File formats

Every file starts with its format number. An unknown number is refused with a message that says so. Nothing is guessed.

A package header only grows at its end, and says how long it is, so the format number stays. Since 0.1.0-alpha.2 it ends with the app's group and the offset of its names in other languages. A package from before has a shorter header. It stays valid, and the system reads its group as none and finds no other names.

## Automatic updates

**Only the system updates itself. Apps never do.** An app has full access to the device, so a new version of somebody else's code is installed only when you choose it. The store shows which apps have one.

1. Once a day, while it is in use and knows a Wi-Fi network, the device connects and downloads `system.json` and its signature from the project's latest GitHub release. It is a plain download: no account and nothing sent about the device.
2. If there is a newer version, it is downloaded and written to the slot that is not running. Writing to flash stops the rest of the system for moments at a time, so this happens only while the screen is off or the update screen is open, and only with enough battery.
3. The checksum is verified against the signed file. A download that fails is deleted.
4. The new version starts the next time the device is turned on or restarted. It never interrupts what you are doing.
5. It runs on trial, as described in [architecture.md](architecture.md#system-updates). If it does not start, the previous version comes back.

A version that failed its trial is not tried again on its own. One that was only interrupted by a lost battery gets another chance. The device never installs an older version by itself, but you can do it from a file on the microSD card.

Automatic updates can be turned off in Settings. The device then only says that a version is available.

## The update file

```json
{
  "format": 1,
  "version": "1.4.3",
  "board": "cardputer-adv",
  "api_min": 1,
  "api_max": 3,
  "size": 1468416,
  "sha256": "…",
  "url": "https://github.com/Arkazzae/sumios/releases/download/v1.4.3/sumios-1.4.3.bin",
  "notes": ["Faster launcher", "Longer battery life"]
}
```

The device reads it from `https://github.com/Arkazzae/sumios/releases/latest/download/system.json`. GitHub leaves out trial versions there, and answers "not found" until the first full release exists. Both mean that there is no update.

A second file, `system.json.sig`, holds the signature of the exact bytes of the first one: a format byte, a byte that names the key, and 64 bytes of ECDSA P-256 over SHA-256. The checksum inside `system.json` then vouches for the download.

The device trusts two keys, one for daily use and a spare that is kept somewhere else. A new key arrives in a release signed with an old one. Private keys are never in the repository or on GitHub, so someone who takes over the account still cannot update your device.

How a release is made is in [releasing.md](releasing.md).
