# Changelog

What changed, for people who use SumiOS. Version numbers are explained in [docs/versioning.md](docs/versioning.md).

## Unreleased

- Apps can start when free memory is fragmented. The loader can now reserve several smaller blocks for an app.
- Fn + − and Fn + = adjust the volume across system screens and apps. Fn + M or Enter on Settings → Volume mutes and restores the previous level.
- Settings → Display → Icon style offers colour icons on a dark or light launcher. Classic keeps the original monochrome icons and remains the default.
- Settings → Display puts the home screen, brightness and idle timeout together. Always On shows a dim clock after the timeout if enabled. It starts off.
- Weather shows a six-hour forecast on home and in a separate app. Agenda shows the next Calendar reminder.
- Radio 1.1.0 can show album covers. Press C and confirm with Enter to enable searches. This sends the artist and song title to MusicBrainz. Covers start off.
- Terminal reads the microSD card and runs 19 commands with pipes, history and Tab completion.
- The player can start with smaller free blocks and releases its buffer between retries and during long radio pauses. Stop still works when the command queue is full.
- Opening an app recovers the temporary reservation if resizing it fails. Dimming the screen behind a dialog takes less time on the ESP32-S3.

## 0.1.0-alpha.5 (2026-12-18)

Two fixes for Level and Games. Install from Settings, Update on 0.1.0-alpha.3 or later to keep your apps and settings.

### Fixed

- Level now waits for the sensor so it shows a reading when it opens.
- Games scrolls smoothly while covers load from the microSD card.

## 0.1.0-alpha.4 (2026-12-18)

Apps from the microSD card, a Games screen with covers, and a portal to the device from a browser. Coming from 0.1.0-alpha.3, Settings, Update installs this version from the card or over Wi-Fi, and your settings and apps stay.

### Added

- Portal, in Settings: the device's screen, keys and memory card in a browser at [sumi.local](http://sumi.local) or its address on the home network, after pairing with a code shown on the device. It stays off until it is turned on. The `sumi` command does the same from a terminal. See [docs/portal.md](docs/portal.md).
- Apps on the microSD card: put `.app` files in the folder `apps` on the card, and they appear in the launcher, search and Games. The first open copies an app to flash, with its progress on the screen. Then it opens at once, also without the card. [How](docs/apps.md#apps-on-the-card)
- The Games tile opens a screen with the covers of the games: the chosen one large with Play and the time you played it, the others in a row with Store at the end. Fishing and Snake have covers, and any game can bring one. [How](docs/apps.md#writing-an-app)

### Changed

- The screen dims 10 seconds before it goes dark. A key or G0 then brings it back and works as usual.
- The key that wakes a dark screen does nothing else, also while you hold it.
- The screen stays on while the app in front plays or counts down a timer. Games wait twice as long before the screen dims.
- Every question that deletes or forgets something starts on the answer that keeps it, so Enter right away changes nothing: removing an app or a city in the world clock, forgetting a network or a device, and deleting a note, a file or folder, a drawing, a code or a calendar event. Erase everything also wants Erase pressed twice within 3 seconds.
- The radio's decoder takes about 40 % less of the processor, with the same sound to the sample.
- Dialogs, the strip and the volume bar over an app draw up to seven times faster.
- Opening an app from the card writes it to flash, and flash that is full makes room with an app whose exact file is still on the card. Apps from the store are never removed this way.

## 0.1.0-alpha.3 (2026-12-18)

Radio, a calendar, a reader, a store, a home screen that shows what runs, and updates without a cable. Coming from 0.1.0-alpha.2, install the full image over USB once more, for example from the installer page, because the system needs more room: settings start over, and the microSD card is left alone. From this version on, updates come from the card or over Wi-Fi.

### Added

- Radio: stations from the internet on a dial of covers. The list is `radio/stations.m3u` on the card, made once when it is missing, and yours to change. The sound goes on after the app closes.
- Calendar: an event typed in one line, in Polish or English, such as "jutro 9 dentysta" or "every tuesday 18:30 swim". It keeps them in `calendar/calendar.ics` on the card, which other calendars open.
- Reader: books in EPUB and TXT from the card, with their covers and contents, each opening where you stopped.
- Home shows what plays and the cards that apps leave there, such as a running timer. A short press of G0 shows the same over an app, and the volume keys work on home and over an app.
- Seven clock faces, chosen in Settings.
- Settings, Update: looks for a newer version online or on the card, and installs it only when you say so. A version that does not start well is replaced by the one before.
- Store, before Settings: installs, updates and removes the official apps over Wi-Fi, with Update all when there are several updates.
- An installer page, [arkazzae.github.io/SumiOS](https://arkazzae.github.io/SumiOS/): plug in the Cardputer and press one button in Chrome or Edge.

### Changed

- The system is now called SumiOS. Apps include `sumios.h` and use `SUMIOS_API`, and the repository is [github.com/Arkazzae/SumiOS](https://github.com/Arkazzae/SumiOS).
- The radio takes half as much of the processor, and loud stereo songs distort less.
- Dialogs, the strip and the volume bar take less time to draw over an app.

## 0.1.0-alpha.2 (2026-12-17)

Polish, a first start, Wi-Fi and Bluetooth, and four more apps. Wi-Fi and Bluetooth are new and not yet tried with many networks and phones, so tell us what does not work.

### Added

- A first start in five steps: language, Wi-Fi, time, time zone and keys.
- Polish, next to English. Settings change it at any time.
- Wi-Fi: up to eight networks, entered on the device. It turns on only when something needs it, and sets the clock once a day.
- Pairing with a computer or a phone over Bluetooth, for apps that will type on it.
- Settings for volume, when the screen goes dark, the time zone and the 12-hour clock, and a way to erase everything.
- Three new apps: Metronome, Paint, and QR codes for links, Wi-Fi networks and contacts.
- Fishing, a game you play by swinging and leaning the device.
- The calculator converts units.

### Changed

- The launcher is sorted by name, with the games together in one tile, and apps have Polish names too.
- The clock keeps the time of the whole world and shows yours. On a device that already had CardOS, choose the time zone and set the time once more.

### Fixed

- Notes keeps the only whole copy of a note when the card fails in the middle of a save.

## 0.1.0-alpha.1 (2026-12-17)

The first version to install, for people who want to break it. It speaks English, and the time is set by hand. Wi-Fi, Bluetooth and updates come in the next ones.

### Added

- Home with a large clock, a launcher, search and settings.
- Six apps: Calculator, Clock, Files, Level, Notes and Snake. Files and Notes work with a microSD card.
- An app that stops answering for 3 seconds can be closed, and after an app crashes the device starts again and offers to reopen it.
- `make sim APP=<name>` shows an app in the browser and runs the new version a moment after every save.
- The system screens are ready for other languages, with Polish first. Another language is one file, see [translating](https://github.com/Arkazzae/SumiOS/blob/main/docs/translating.md).
