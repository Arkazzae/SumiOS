# Apps and sources

How an app gets from its author to a device: packages, the card, the store and its index, and why an app has to be trusted.

## Writing an app

Start with [Your first app](first-app.md), look up functions in the [reference](reference/README.md), and find single tasks in the [guides](README.md#write-an-app). To give the result to someone, raise the `version` in `app.json`, build the package, and let them [copy it to the card](#apps-on-the-card).

### Chat

The [Chat service](../sdk/include/sumios/chat.h) checks the running app's ID and task. Only
`chat` can select a profile, inspect the endpoint, model and presence of a key, or send messages.
The system reads [the profile file](../examples/chat.txt) from `/chat.txt` on the microSD card.
The file is reserved in the device file API and Portal. Keys are plaintext on removable media.
Use a trusted card and trusted native packages, which share the firmware's address space.

Copy only the sections you use. Each starts with `[ollama]`, `[google]`, `[openai]`,
`[anthropic]` or `[custom]`. For Ollama and custom, put the full Chat Completions `url=`
first. Other providers have fixed URLs. Next comes `model=`, then `key=` for the three cloud
providers and optionally for custom. Keep the ASCII file within 4096 bytes and each section
body below 768 bytes. Both LF and CRLF work. The sample names are editable examples.

`os_chat_send` copies up to 11 messages and 2048 bytes of UTF-8. Poll `os_chat_read` for the
answer, up to 2047 bytes. Switching profiles, cancelling and closing discard the answer.
A new send may return `OS_CHAT_BUSY` while the old connection closes. A request already
sent can still be processed by the provider. The stage uses offline fixtures only.

Cloud profiles use the system HTTPS trust bundle and hostname checks. As elsewhere in the
firmware, the current TLS configuration omits certificate date checks. Redirects are rejected.
Only Ollama accepts plain HTTP, with no key and a private IPv4 literal. Anyone able to observe
or change traffic on that network may read or alter messages. Prefer HTTPS.

## A window in the Portal

An app can bring its own window to the Portal, in a file next to its package: [Write a window](portal.md#write-a-window).

## Sources

A source is a GitHub repository with a file called `sumios.json` in its root. The official source is this repository, with the apps in [`apps/`](../apps/).

On Wi-Fi the device reads `https://raw.githubusercontent.com/owner/repository/HEAD/sumios.json`, the file on the default branch, and downloads packages from the addresses in it. The store reads only the official source.

```json
{
  "format": 1,
  "name": "Example apps",
  "apps": [
    {
      "id": "snake",
      "name": "Snake",
      "names": {"pl": "Wąż"},
      "summary": "Eat, grow, do not bite yourself",
      "group": "games",
      "versions": [
        {
          "version": "1.3.0",
          "api": 3,
          "size": 48212,
          "sha256": "…",
          "file": "store/snake/1.3.0.app",
          "icon": ["QQoUggABAgMA"],
          "sources": "…"
        },
        {
          "version": "1.2.0",
          "api": 2,
          "size": 47904,
          "sha256": "…",
          "file": "https://example.com/snake-1.2.0.app"
        }
      ]
    }
  ]
}
```

- It is a plain file, not the GitHub API, whose limits are low for devices without an account.
- `versions` come newest first, at most one for each `api`, the number of the app interface it was built for, explained in [versioning.md](versioning.md). A device takes the first one whose `api` it has.
- `file` is relative to `sumios.json`, or a full `https` address for packages kept somewhere else.
- `group` is `none` or `games`. `names` may be empty, and `summary` has at most 127 bytes.
- `icon` is the package's packed icon, in the format of [`gfx/path.h`](../components/gfx/include/gfx/path.h), so that one download shows the whole list. It is base64 in strings of at most 252 characters, each of which a device decodes on its own, and at most 512 bytes in all. It is an empty list for an app without an icon.
- `sources` is a hash of what the package was made from. Devices ignore it.
- `network`, for an app that [declares hosts](reference/app-json.md#network), gives its `hosts` and, if it has one, the field list of its `account`, so that a store can show them before an install. `publish.py` reads both from the package. A device asks the owner for what the package says, never for what the index says. A host with its port has at most 255 bytes here.
- `portal`, for an app with a [window in the Portal](#a-window-in-the-portal), gives the `file`, `size` and `sha256` of its extension, such as `store/github/1.0.0.portal`. A system that has no use for it leaves it alone.

### The official source

The packages of the official apps are in `store/`, one file for each version, and [`sumios.json`](../sumios.json) lists them. Only the `version` in an app's `app.json` is written by hand. To publish new versions, a maintainer runs `python tools/apps/publish.py`. It checks GCC and objdump against the [pinned toolchain](https://github.com/espressif/crosstool-NG/releases/tag/esp-15.2.0_20251204). Run `python tools/apps/publish.py --check-toolchain` to check the tools without writing files.

- A version is built once. Its package is never made again or replaced, even when the SDK or the compiler changes. A window in the Portal is made with it, as `store/<id>/<version>.portal`, and never made again either. An app that wants such a change gets it with a higher version. Publishing and `--check` refuse a file in `store/` whose checksum is not the one in the index.
- The C files and headers, the texts, `app.json` without its version and the icon are the app's sources. If they differ from what the newest published version was made from, the version has to be higher. Tests and pictures do not count.
- When a new version is built for the same interface, the older one leaves `store/` and the index. One built for an older interface stays, for devices that do not have the new one.
- `--list` shows what is published and what waits, and the table at the end of [`apps/README.md`](../apps/README.md) says the same.

GitHub checks every push and pull request without ESP-IDF: the index is exactly what the tool writes, the packages match their sizes, checksums and headers, and changed sources have a higher version. A pull request does not have to publish. A tag does: every app needs its current version published. The full image of a release takes the apps from `store/`, so one version of an app is one file everywhere. A build of `main` takes a fresh package for an app that is not published yet.

### The store

On the device, Store is the tile before Settings. It needs Wi-Fi and offers a shortcut to Settings when Wi-Fi is off. Each page shows up to 16 valid offers from the official index, in source order before sorting. On that page updates come first, then new apps, then installed apps, each group by name. The launcher can show 200 installed apps across flash and the card.

- Use Left and Right on the list, or choose Previous page or Next page. The title shows the page number and page count. Each page change reads the index again. Esc from an app returns to its row.
- The store chooses the newest version this system can run. When two or more updates are available, the batch action updates just the current page.
- An app opens to a page with Install, Update and Remove, or Open and Remove. An app whose every version needs a newer system offers to update the system instead.
- With a microSD card in place, the store puts new packages in `/apps`. It reads the temporary file back, checks its header, CRC and SHA-256 against the offer, then publishes it as `sumi-<id>-<crc>.app`. The store waits for the launcher to list it before offering Open. Removing the card during the download stops the operation.
- Without a card, open the store again to install a new package in flash. A card entry that has never been copied to flash does not prevent this. Downloads to flash use free pages and keep the first word until the whole file and its hash have been checked. If there is no room in a row the store says how many KB it needs and how many are free.
- Updates stay on the original medium. Remove asks first and leaves saved values and personal files alone. Updating or removing a managed card package also retires its matching copy in flash. The store leaves manually named card files alone. Resolve conflicting packages on the card and reopen the store before trying again.
- The store downloads only while it is open. Esc stops a download, and so does leaving the store.

## Packages

A package is one `.app` file with the code, the launcher icon, the name and its translations, the group and a game's cover. The header, the names and the icon take at most the first 4 KB, and the cover follows them. [`sdk/package.h`](../sdk/package.h) has the layout. The code is ready to run from flash as it is, see [architecture.md](architecture.md#running-installed-apps). The store installs it over Wi-Fi or through the experimental [USB Portal](portal-usb.md#install-apps-without-cardputer-wi-fi). Copying it to the `apps` folder on the microSD card works too, see below, so the store is never required.

The system checks the size and the checksum before it installs anything, and an interrupted download leaves the installed version alone.

## Apps on the card

Put `.app` files in the folder `apps` at the root of the microSD card. The launcher, search and the Games tile list them with the installed apps, in your language when the app has it. The first time one opens, the system copies it to flash and shows how far it is. After that it opens at once, like an installed app, also without the card.

- The partition has 44 pages of 64 KB for apps. When it is full, an app copied earlier makes room if its exact file is still on the card, the one opened longest ago first. An app installed only in flash, or one whose file is gone or changed, never goes this way. When nothing can make room, the app says so, and removing one in the store helps.
- A newer version on the card, or another build of the same version, replaces the copy the next time the app opens.
- Without the card, the apps copied earlier still open. The others say they need the card.
- Subfolders and files whose names do not end in `.app` are left alone.
- The launcher shows 200 apps at most: every app in flash, then those only on the card, by id. Further ones on the card are not listed until there is room.
- Apps on the card do not open while the store installs an app or the system looks for or installs an update: wait a moment.

**The shelf.** The last 64 KB page of the partition holds the index of up to 400 files in `/apps`. It keeps each package’s id, name, group and version. If the page would fill up, the index leaves out some icons first, then translations if necessary. The launcher can fall back to the English name. The package on the card stays whole, and once copied to flash it supplies its full icon and translations. The launcher reads it straight from flash, so it shows at once and the list stays when the card is out. The system reads the folder after it starts, and once the launcher or search has slid in: at most once a minute while a card is in, and every 10 s while there is none, so a card that goes in is noticed. Many new apps show up 16 at a time. Keys typed meanwhile wait until it is done.

## Trust

**An app has full access to the device.** It runs as native code, and SumiOS does not fence apps in yet, so it can read saved Wi-Fi passwords and everything on the card. Copy only packages from people you trust.

- The store offers only apps of the official source. The checksum proves that the file is the one the source published. It does not prove that the app is safe.
- The release system starts any valid package from the card that was built for interface 1 to 4. The native build starts only those for interface 4 on the [list of official apps](versioning.md#the-list-of-official-apps).
