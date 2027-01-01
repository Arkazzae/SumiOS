# Changelog

What changed, for people who use SumiOS. Version numbers are explained in [docs/versioning.md](docs/versioning.md).

## Unreleased

- The [Portal](docs/portal.md#using-the-desktop) has a new desktop. Windows arrange themselves side by side or as tabs, there are workspaces, and every app has its menus in the top bar. Press `Alt+Space` to search apps, notes and files. Choose the dark or light mode, a wallpaper and an accent colour under Settings → Appearance.
- See the screen of the Cardputer live in the [Portal](docs/portal.md#live-screen) and control it from the computer's keyboard over the USB cable. Over Wi-Fi you see the picture only. Codes and passwords stay hidden.
- The [Store](docs/owner/apps.md#the-store) has shelves: featured apps, updates, new apps and eight categories. Move between them with `↑` and `↓`, or press `←` on the first app for the list of all shelves.
- Update all apps at once in the Store. If one fails, the others still update. If space runs out, the Store shows which apps to remove and then goes on.
- The [Store in the USB Portal](docs/portal.md#store) has the same categories, featured apps, pictures of each app and **Update all**. In a large window it shows four apps in a row and a larger featured picture.
- [Sumi Browser](apps/browser), a new app in the Store. Type an address or a question, read the page and follow its links, all on the Cardputer. Save up to six bookmarks and open JPEG and PNG pictures. Simple sites appear in their own colours, and `C` turns them off and on. Pages arrive compressed where the site allows it, so a long article is a much smaller download. It needs a microSD card and Wi-Fi, and asks once before it may open any HTTPS site. A page that is built by its scripts [runs them](apps/browser/README.md#scripts) on the device, and `J` runs those of any other page. Large sites can be too much for it.
- Fill in forms and sign in to sites with [Sumi Browser](apps/browser/README.md#forms). Passwords are never saved, and the browser asks before a form goes to another site. Cookies last until you close the app, unless you press `K` to keep them for a site. Sending needs its own permission, so an app that may only read sites still cannot send anything.
- Apps can [take turns between the network and a large block of memory](docs/reference/app.md#os_become) while they stay open. A page can come from the web with Wi-Fi on and then be worked on with up to 200 KB.
- Apps can [keep large data in free flash](docs/reference/flash.md) while they are open: hundreds of KB that they only read, such as a long book or a big script. It takes no space from your apps, and the room is free again when the app closes.
- Web Search is no longer in the Store. A copy you already have still opens, and you can remove it like any other app.
- A newer version of an app that you copy to `/apps` on the card now opens when an older one is installed. Before, the old version opened, or the device said that it is not on the Store's list.

## 0.1.0-alpha.11 (2026-12-31)

- See flash, RAM and microSD space in [Settings → Memory](docs/owner/keys.md#memory).
- Quick-format a microSD card as FAT16 or FAT32. Back up the entire card first. Select Format and press `Enter` twice to confirm.
- The logo and progress bar appear earlier after a full USB installation. Press `Esc` when the [boot menu](docs/owner/firmware.md#at-every-start) shortcut appears, even on the first start after adding a file to `/firmware`. An `.s3u` update keeps the existing loader.
- Close an app with `Esc` to return to its tile in the launcher, Games or Emulators. `G0` still takes you straight home.

## 0.1.0-alpha.10 (2026-12-31)

Choose from 49 apps, including nine new ones. Six come preinstalled. This update adds notifications, a screen lock and four new emulators.

### Added

- [Torch](apps/torch) lights the screen in white, warm white or red. Use the arrows for colour and brightness, and `Enter` to turn the light off or on.
- Open a book anywhere on the card from [Files](docs/owner/apps.md). Press `Enter` on an EPUB or choose Reader with `Tab` on a TXT. `Esc` takes you back to the file.
- From Files, press `Enter` to play an MP3, an SVI video or a game from any folder on the card. Use `Tab` to open a BMP in Paint or a TSV in Flashcards.
- French, German and Spanish in the system, every app, the Store and the Portal. Choose them at the first start or under Settings → Language. Calendar and Calculator read them too: `demain 10h dentiste`, `morgen 10 Uhr Zahnarzt`, `10 km en millas`.
- Try [GBA](apps/gba) from microSD. Fly through nine crystals in Sun Run or open a `.gba` file from `/gba`. This prototype runs without audio.
- Apps can use [temporary files](docs/reference/files.md#os_open) on microSD for working data. SumiOS frees the space when the file or app closes.
- [Sega 8-bit](apps/sms) plays Master System and Game Gear cartridges from `/sms`. Try Star Tide or add `.sms` and `.gg` files.
- [PC Engine](apps/pce) comes with Firefly and reads `.pce` HuCards from `/pce`. Install both new emulators on microSD.
- [Game Boy](apps/gameboy) now plays Game Boy Color games. Put `.gb` and `.gbc` files in `/gb`.
- Try [SNES](apps/snes) with the built-in Sky Post or open `.sfc` and `.smc` files from `/snes`. This prototype runs without audio and supports cartridges without extra chips.
- [Wikipedia](apps/wikipedia) now searches the real Wikipedia over Wi-Fi, in eight languages. Type a topic and pick an article, or press `Enter` for a random one. Long articles have contents and sections. With a card in, what you read stays there for reading without a network.
- [Web Search](https://github.com/Arkazzae/SumiOS/tree/v0.1.0-alpha.10/apps/search), a new app. Type a question and get up to ten results from [Mwmbl](https://mwmbl.org), with the beginning of a Wikipedia article on top when one fits. Each result has a QR code that opens the page on your phone.
- [Sushi](apps/sushi), a new app that takes unreadable text apart one bite at a time. Paste or type Base64, gzip, JSON, a token or a shifted alphabet, and it suggests the next step. There are 44 operations, and it also makes passwords, PINs, keys and UUIDs. Scan the result as a QR code, save it on the card, or let Sushi type it into a computer over USB or Bluetooth. It works the other way too: send a text from the computer in the new Sushi window of the [Portal](docs/portal.md#in-the-browser).
- Notifications. Calendar reminds you of an event, also from inside another app, and every reminder, finished timer and low battery is listed under `Fn` + `N`. Mute single apps or turn on **Do not disturb** in Settings → Notifications. Apps from others can [use them too](docs/reference/system.md#os_notify).
- [Lock the screen with a PIN](docs/owner/lock.md) under Settings → Screen lock. It locks at every start, when the screen goes dark if you like, and at once with `Fn` + `L`. Music plays on, timers still ring, and the lock says only how many notifications wait.
- `Fn` + `P` saves [a picture of the screen](docs/owner/apps.md#screenshots) to `/screenshots` on the card, in any app. Screens with a password or a code are left out.
- Run apps from outside SumiOS, your own too. Turn on [Apps from outside SumiOS](docs/owner/apps.md#apps-from-outside-sumios) under Settings → This device, then open the app from the card and allow it once. Such an app gets full access to the device, so the switch is off at first and every new build asks again. You can turn that question off too.
- Send your app over the USB cable: `transfer.py PORT app` takes its folder, builds it and installs it. See [your first app](docs/first-app.md#7-put-it-on-the-cardputer).
- Keep [another firmware](docs/owner/firmware.md) for the ESP32-S3 beside SumiOS. Put its `.bin` file in `/firmware` on the card and install it under **Settings → Boot menu**. Press `Enter` while the bar runs at the start to choose which one opens. Reset always brings SumiOS back.
- The page of an app in the Store says who made it. Apps of the project show **Official**.
- [Wi-Fi Toolkit](apps/toolkit) grew into a drawer of tools: the Wi-Fi channels and a live signal graph, a ping that names what it reaches, a check of a single port or a typed range, Wake-on-LAN, and a sweep that lists who is on your own network.
- [Files](apps/files) opens JPEG, PNG, BMP and GIF pictures from the memory card. `+` and `-` zoom, the arrows move a zoomed picture, and `←` and `→` go to the next one in the folder.
- [SSH](apps/ssh) can log in with a key instead of a password. Make one on the Cardputer, or bring an Ed25519 key file in the Portal, and add the line it shows to `~/.ssh/authorized_keys` on the server.
- [2048](apps/slide2048), a new game. Slide with the arrows or WASD, and come back later to the game you left. Thanks to [KikyTokamuro](https://github.com/KikyTokamuro).
- Set up app accounts in the [Portal](docs/portal.md#settings-and-accounts) over the USB cable, inside Settings. Choose Docker's certificates and key in the browser, and the Portal saves them on the card.
- See, add and forget saved Wi-Fi networks in the Portal under Settings → Connections.
- The Portal also works over [Wi-Fi](docs/owner/wifi.md), in the browser of a computer or a phone in the same network. Turn it on in **Settings → Portal → Wi-Fi Portal** and scan the QR code. Passwords and keys still need the cable.
- New windows in the Portal: Calendar, Flashcards, Reader, Radio, Music and Recorder. Plan events, type or paste whole decks, add books, arrange stations, send albums and listen to recordings, all on the computer. Open them from Applications, and the dock shows their icons while they are open. Drag the bar to move within a track or a recording.

### Changed

- When there is nothing to show, each app now draws a screen in its own style and says what to do next. Music shows an empty record sleeve, Reader an empty book, Paint its gallery and the emulators a cartridge.
- Music notices the card and the first album by itself.
- Recorder and Passwords tell apart a missing card, a card that fails and a damaged file. Recorder also says when the card is full.
- Keyboard says whether `Ctrl` + `U` goes to USB or Bluetooth.
- Wikipedia, GitHub and other services with long certificate chains connect faster. SumiOS does the heavy part of checking such a chain once and remembers it until the restart.

### Fixed

- Apps installed from the previous release keep opening offline after the Store refreshes its list.
- Notes keeps the hint on an empty list after Tab and waits for a pause in typing before retrying a failed save.
- Backspace at the start of a note keeps the text out of the filename. If the file changed on the card, Notes saves edits in a numbered copy.
- When a move fails while replacing a file, Files keeps the previous contents. If the card is removed during the move, look for a backup named `SUMI0.BAK` through `SUMI9.BAK` in the destination folder.
- Calendar keeps the last week of the month visible when it asks for a memory card.

- Recorder no longer stops with a sound error right after `Enter`. It gets the file ready before it turns the microphone on, and short waits for the memory card no longer end a recording. The last words before you stop or pause are kept, and so is a recording that fills up the card.
- Tuner and Analyser keep listening after a longer pause instead of closing with a sound error.
- The clock in the Portal follows the city you set on the Cardputer. It showed UTC before.
- Level, Pedometer and Fishing no longer flash a sensor error while the motion sensor starts. If the sensor stops answering, SumiOS keeps trying to reach it.
- Keyboard waits for a paired computer before it asks you to pair one.
- Loading messages no longer flash for a moment in network apps, Files, Music, Video and the emulators.
- Games and videos run on without sound when the volume is 0. Before, the emulators and Video closed with "Sound muted".
- Long texts keep clear of what is around them. In Fishing the rod steps aside for the hint, Passwords shows only the message after a wrong passphrase, Files keeps its hint above the strip of a file on its way, and Clock says in Polish and Russian when a Pomodoro block ends.
- A cancelled request in a network app says that it was cancelled, not that the list is empty.
- Emulators open at the first try after an update. With Wi-Fi on, the first start could end with "Memory is still in use".
- SNES games that move or stop a picture interrupt within a line no longer get the old one.
- Sega 8-bit starts a Master System BIOS with a built-in game when its file name contains `[BIOS]`.
- Master System games marked `(Europe, Brazil)` and the like run at the European speed.

## 0.1.0-alpha.9 (2026-12-27)

Start with six apps and choose the rest from a catalogue of 40. This release adds eight apps, a new Store layout and Russian across SumiOS.

### Added

- A clean installation includes Calculator, Clock, Keyboard and Mouse, Level, QR Codes and Snake. Install more apps from the Store on microSD or in flash. A system update keeps your existing apps and settings.
- Pedometer can keep counting with the screen off. Flashcards, Map, Video and Wikipedia work offline. See [apps and the card](docs/owner/apps.md) for file formats.
- [Map 1.5](apps/map) downloads a city center or a whole city over Wi-Fi. Pick one of three detail levels and check the estimated size on microSD before downloading.
- Emulators has its own tile and cover browser. Open [Game Boy](apps/gameboy), [NES](apps/nes) or [PICO-8](apps/p8) to play your own cartridges from a microSD card. Use `/gb` for `.gb`, `/nes` for `.nes` and `/p8` for `.p8` and `.p8.png`. Native games stay in Games.
- NES reads NES 2.0 files and plays larger MMC3 games from microSD.
- PICO-8 plays small cartridges up to 160 KiB that use a [subset of PICO-8 Lua](components/p8).
- Three [original games](games) work without a card. Collect pearls in Glow Tide on PICO-8, dodge asteroids in Orbit Rush on NES or reverse gravity in Flux Flip on Game Boy.
- Russian in the system, the apps and the USB Portal under Settings → Language. Thanks to [silentst0rm](https://github.com/silentst0rm) for the first Russian translation.
- A second keyboard layout for it, ЙЦУКЕН. `Alt` + `Shift` changes between the two, and `Fn` with the key in the top left corner types ё. Shortcuts stay where they were.
- Search, Files, Calendar, Weather and Terminal understand Cyrillic: small and capital letters are the same, and so are е and ё.
- Reader recognises Russian TXT books in Windows-1251 as well as UTF-8 and Windows-1250.
- In the simulator, choose Russian and press `Alt` + `Shift` in a text field to switch keyboards.

### Changed

- The Store shows five icons and a preview of the selected app. Use Left and Right to browse, Up and Down to change pages, or start typing to search the whole catalogue. A microSD card lets the Store turn pages without downloading the index again.
- Radio includes 20 presets, including BBC World Service. The station list lives in [stations.m3u](apps/radio/stations.m3u).
- Updated colour icons for 16 apps, including Mail, GitHub, Docker, Synth and SSH.
- Mail, RSS News, GitHub and VPN use dark backgrounds and highlight the selected item in white.
- Mail marks unread messages with a dot. GitHub fits four entries on screen. RSS News expands the selected headline and keeps neighbouring stories in view.

### Fixed

- Game Boy, NES and Recorder keep audio running when a frame takes longer than usual.
- The classic Mail icon shows the flap of the envelope again.

## 0.1.0-alpha.8 (2026-12-25)

The Store is on the Cardputer. To come from alpha.7 with your settings, put the update file on the card.

### Added

- Store: the project's apps over Wi-Fi, those with an update first. Install, update or remove one, or take all updates of a page at once.
- With a card in, an app from the Store goes to the card and is copied to flash. Without one it goes straight to flash.
- `Esc` stops a download, and the version you had stays.
- The Store of the USB Portal installs and updates apps too, through the computer's internet.

### Fixed

- Memory cards that need a slow start, or that leave a checksum field empty, are read. Thanks to [silentst0rm](https://github.com/silentst0rm).
- The USB Portal opens on a computer with Linux. Thanks to [silentst0rm](https://github.com/silentst0rm).
- The computer finds the USB drive, the Portal and the USB keyboard also when the Cardputer was busy while it connected.

## 0.1.0-alpha.7 (2026-12-24)

SumiOS for the M5Stack Cardputer ADV, in English and Polish, with 32 apps that open from the device's own memory. Installing replaces everything on the device, so save a backup first with the installer. The microSD card is left alone. Wi-Fi and Bluetooth use Espressif's closed drivers, everything else is open source.

### Added

- Wi-Fi: 2.4 GHz networks, open or with a WPA2 or WPA3 password. It remembers eight.
- Wi-Fi turns on when something needs it and off 30 seconds later.
- Bluetooth: the Cardputer as a keyboard and mouse for a computer, phone or tablet. It remembers four. Bluetooth and Wi-Fi take turns.
- Weather, News, Mail, AI Chat, Nami, FTP, GitHub, Docker, SSH, VPN and the stations of Radio, all over Wi-Fi.
- Accounts for Mail, Nami, News, GitHub, Docker, FTP and SSH, typed on the Cardputer itself or in the USB Portal: an app without an account offers the form, `Fn` + `A` changes it, and Settings → App accounts lists them all. A saved password is never shown again. Accounts are kept on the microSD card without encryption.
- The time comes from the internet, for the city you pick.
- Home with seven clock faces, a launcher, search, games and settings.
- USB Portal: your files, notes and settings in a browser over the cable.
- USB drive: the memory card shows up as a disk on the computer.
- Updates from the card: a new version that does not start gives way to the old.
- Files, with an editor for text files of up to 32 KB. Notes and lists, saved as plain text on the card.
- Clock: the time in other cities, a timer, a stopwatch and Pomodoro.
- Calendar: an event typed in one line, such as "every tuesday 18:30 swim". Reader: books in EPUB and TXT.
- Music: albums and MP3 files from the folder `music` on the card. Recorder: voice notes on the card, to listen to later.
- Synth: two octaves on the keyboard, up to eight notes at once, with the names of chords. Metronome and Tuner go with it.
- Analyser: the sound around you as bars, a wave or a waterfall.
- Passwords and 2FA: an encrypted vault on the card with one-time codes.
- IR Remote for a television, and Keyboard and mouse, which types and points on a computer over Bluetooth or USB.
- Calculator, Paint, QR codes, Level, and two games: Snake and Fishing.
- Terminal: look through the card with commands, pipes, history and Tab completion.
- The clock goes on over a restart, and a computer that opens the USB Portal sets it. After the power was off it shows no time until Wi-Fi, such a computer or you set it.
- Apps are added from the folder `apps` on the card and removed in the Store of the USB Portal. Only the project's own apps open.
- Settings, Display: a dim clock that stays on after the screen turns off, and dark or light colour icons. Every app has one.
- Press Fn + − or Fn + = for volume and Fn + M for silence, on the home screen, in the launcher and in Settings.
- Settings, This device, Last error: what stopped and where, to copy into a bug report. After three stops in a row a small rescue system starts.
