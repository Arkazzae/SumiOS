# Apps and sources

How an app gets from its author to a device: packages, the card, sources and their index, and why an app has to be trusted.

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
sent can still be processed by the provider. Without [Wi-Fi](owner/wifi.md) a request
ends offline.

Cloud profiles use the system's HTTPS roots and hostname checks. Redirects are rejected.
Only Ollama accepts plain HTTP, with no key and a private IPv4 literal. Anyone able to observe
or change traffic on that network may read or alter messages. Prefer HTTPS.

## A window in the Portal

An app can bring its own window to the Portal, in a file next to its package: [Write a window](portal.md#write-a-window).

## Sources

A source is a GitHub repository with a file called `sumios.json` in its root. The official source is this repository, with the apps in [`apps/`](../apps/).

A store reads `https://raw.githubusercontent.com/owner/repository/HEAD/sumios.json`, the file on the default branch, and downloads packages from the addresses in it. Only the official source is read. The [Store on the device](owner/apps.md#the-store) and the one in the [Portal](portal.md#store) both use it, and install only what the [signed list](versioning.md#the-list-of-official-apps) names too.

```json
{
  "format": 1,
  "name": "Example apps",
  "featured": ["snake"],
  "new": {"version": "0.1.0-alpha.12", "apps": ["snake"]},
  "apps": [
    {
      "id": "snake",
      "name": "Snake",
      "names": {"pl": "Wąż"},
      "summary": "Eat, grow, do not bite yourself",
      "author": "Ola",
      "group": "games",
      "category": "games",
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
- `versions` come newest first. The Store selects the latest compatible version using `api` (the [app interface](versioning.md)) and `needs`.
- `needs` is the minimum number of SDK service slots required by the app. The publisher reads it from the package header. A device checks both `api` and `needs` before downloading and again before installation. If an older index omits `needs`, the package header still decides.
- `file` is relative to `sumios.json`, or a full `https` address for packages kept somewhere else. In the official source it is always `store/<id>/<version>.app`, and both Stores take nothing else.
- `group` is `none`, `games` or `emulators`. `names` may be empty, and `summary` has at most 127 bytes.
- `category` is the shelf of the Store the app is on: `games`, `emulators`, `sound`, `daily`, `knowledge`, `media`, `servers` or `tools`. `publish.py` copies it from [`app.json`](reference/app-json.md). An app without one that a store knows goes to its `group`, or else to the tools.
- `featured` lists the ids the Store shows first, in this order and at most eight. `new` lists the apps that came with a release. Both come from [`apps/shelves.json`](../apps/shelves.json) and may be missing.
- `author` says who made an app from outside the project, in 1 to 31 bytes. `publish.py` copies it from [`app.json`](reference/app-json.md). An app without it is the project's own, and the Store calls it official. A device does not offer an app whose `author` is empty, too long or not a text. Systems up to 0.1.0-alpha.9 ignore it.
- `icon` is the package's packed icon, in the format of [`gfx/path.h`](../components/gfx/include/gfx/path.h), so that one download shows the whole list. It is base64 in strings of at most 252 characters, each of which a device decodes on its own, and at most 512 bytes in all. It is an empty list for an app without an icon.
- `sources` is a hash of what the package was made from. Devices ignore it.
- `network`, for an app that [declares hosts](reference/app-json.md#network), gives its `hosts` and, if it has one, the field list of its `account`, so that a store can show them before an install. `publish.py` reads both from the package. A device asks the owner for what the package says, never for what the index says. A host with its port has at most 255 bytes here.
- `portal`, for an app with a [window in the Portal](#a-window-in-the-portal), gives the `file`, `size` and `sha256` of its extension, such as `store/github/1.0.0.portal`. A system that has no use for it leaves it alone.

### The official source

The packages of the official apps are in `store/`, one file for each version, and [`sumios.json`](../sumios.json) lists them. On `dev`, a push of app sources starts automatic publication. For a manual release, a maintainer increases `version` in the app’s `app.json` and runs `python tools/apps/publish.py`. It checks GCC and objdump against the [pinned toolchain](https://github.com/espressif/crosstool-NG/releases/tag/esp-15.2.0_20251204). Run `python tools/apps/publish.py --check-toolchain` to check the tools without writing files.

- A version is built once. Its package is never made again or replaced, even when the SDK or the compiler changes. A window in the Portal is made with it, as `store/<id>/<version>.portal`, and never made again either. An app that wants such a change gets it with a higher version. Publishing and `--check` refuse a file in `store/` whose checksum is not the one in the index.
- The C files and headers, the texts, `app.json` without its version and the icon are the app's sources. If they differ from what the newest published version was made from, the version has to be higher. Tests and pictures do not count.
- `category` in `app.json` and the lists in [`apps/shelves.json`](../apps/shelves.json) need no higher version. Change them and run `publish.py`: it writes them into the index and leaves the packages alone.
- An older version leaves the index and `store/` when a newer version with the same `api` runs with the same or fewer SDK services. A package that still serves older firmware stays available.
- `--list` shows what is published and what waits, and the table at the end of [`apps/README.md`](../apps/README.md) says the same.

For [dev builds](../apps/README.md#testing-the-store-on-dev), push the app sources to `dev`. GitHub Actions detects changed package inputs, advances unchanged version numbers, builds the affected packages and signs a separate list. The packages and signed index land together in a bot commit. Refresh the Store after the workflow finishes. A push that changes only tests or documentation leaves the app versions alone.

When `sumios.json` changes on `main`, GitHub signs the [list of official apps](versioning.md#where-it-is-published) again. A version that leaves the index [stays on the list](versioning.md#which-versions-it-names) for two more, so that devices with it keep opening the app. A device takes a package as official only from that list, so a new version counts a few minutes after the merge. Do not make or change the list in a pull request.

GitHub checks every push and pull request: the index is exactly what the tool writes, the packages match their sizes, checksums and headers, and changed sources have a higher version. A pull request does not have to publish.

## Packages

A package is one `.app` file with the code, the launcher icon, the name and its translations, the group and an optional cover. The header, the names and the icon take at most the first 4 KB, and the cover follows them. [`sdk/package.h`](../sdk/package.h) has the layout. The code is ready to run from flash as it is, see [architecture.md](architecture.md#running-installed-apps). Copy it to the `apps` folder on the microSD card, see below, or send it over [USB](../targets/s3/transfer.md). The store is never required.

The system checks the size and the checksum before it installs anything, and an interrupted download leaves the installed version alone.

## Apps on the card

Put `.app` files in the folder `apps` at the root of the microSD card. The launcher, search and the Games and Emulators tiles list them with the installed apps, in your language when the app has it. The first time one opens, the system copies it to flash and shows how far it is. After that it opens at once, like an installed app, also without the card.

- The partition has 44 pages of 64 KB for apps. When it is full, an app copied earlier makes room if its exact file is still on the card, the one opened longest ago first. An app installed only in flash, or one whose file is gone or changed, never goes this way. When nothing can make room, the app says so, and removing one in the [Store](owner/apps.md#remove-an-app) helps.
- A newer version on the card, or another build of the same version, replaces the copy the next time the app opens.
- Without the card, the apps copied earlier still open. The others say they need the card.
- Subfolders and files whose names do not end in `.app` are left alone.
- The launcher shows 200 apps at most: every app in flash, then those only on the card, by id. Further ones on the card are not listed until there is room.

**The shelf.** The last 64 KB page of the partition holds the index of up to 400 files in `/apps`. It keeps each package’s id, name, group and version. If the page would fill up, the index leaves out some icons first, then translations if necessary. The launcher can fall back to the English name. The package on the card stays whole, and once copied to flash it supplies its full icon and translations. The launcher reads it straight from flash, so it shows at once and the list stays when the card is out. The system reads the folder after it starts, and once the launcher or search has slid in: at most once a minute while a card is in, and every 10 s while there is none, so a card that goes in is noticed. Many new apps show up 16 at a time. Keys typed meanwhile wait until it is done.

## Trust

**An app has full access to the device.** It runs as native code, and SumiOS does not fence apps in yet, so it can read saved Wi-Fi passwords and everything on the card. Copy only packages from people you trust.

- A source lists a checksum for each package. It proves that the file is the one the source published. It does not prove that the app is safe.
- The device starts official packages without a question: those for interface 4 on the [list of official apps](versioning.md#the-list-of-official-apps) or built with the system.
- Any other package starts only after its owner turned on [apps from outside SumiOS](owner/apps.md#apps-from-outside-sumios) and allowed this exact build. The switch is off on a new device. It protects from accidents, not from a hostile app that the owner allows.
- An allowed app is still not an official one. It has to ask before it connects to any server, and the calls [reserved for official apps](reference/README.md) refuse it.
- The ids `passwords`, `chat`, `vpn`, `mail`, `github`, `nami`, `news`, `docker`, `ftp`, `ssh` and `keyboard` start only from official packages. By the id the system gives the first ten the owner's passwords and accounts, and lets `keyboard` type into a computer. Under any other id of an official app you can try your own version of it. It then uses what the official one saved, and the device says that this version is not on the Store's list, as it does for an old official version.
