# Apps and the card

[Po polsku](../pl/apps.md)

## Prepare the card

SumiOS works without a card. Notes, drawings, books, calendars, music and some apps’ data files need one.

1. Format a microSD card as FAT32 on a computer. This erases the card. Cards over 32 GB usually come as exFAT, which SumiOS does not read.
2. Put it in. Open **Settings → This device**. The row **Memory card** shows the free space.

If the row says **No card** with a card in, the format is the usual reason.

## The apps you get

A fresh install gives you Clock, Calculator, QR codes, Level, Keyboard and mouse, and Snake. The Store installs the rest on microSD, or in flash without a card. System updates keep your installed apps.

- [Night Sky](../../apps/nightsky) works offline. Check the clock and press `P` to choose your location. Press `C` and set the Cardputer down for two seconds. Aim the top edge at the Moon, or use the arrows to choose another visible object and aim at it. When the marks line up, press `Enter`. Turn the device to explore, or use `F` for directions to an object. If the view drifts, press `C` again to realign it. Press an arrow to pan by hand.
- Pedometer works without a card. `B` toggles background counting, including when the display goes dark. This starts off. Keeping the sensor on uses more power. Space pauses or resumes both modes. `R` then `Enter` clears the count. The count resets daily when the date is known. Distance assumes 75 cm per step. Power loss may cost the last minute of steps.
- [Torch](../../apps/torch) opens with white light at full brightness. Use `←` and `→` to choose white, warm white or red, and `↑` and `↓` for ten brightness levels. The hints disappear after two seconds. Press `Enter` to turn the light off or on. `Esc` restores your usual brightness. With a PIN set, the screen still follows your timeout.
- In Files, press `Enter` on an EPUB to open it in Reader. A TXT opens in the editor. To read it in Reader, press `Tab` and choose **Open with Reader**. Press `Esc` in the book to return to the same file. If Reader needs installing or updating, `Enter` takes you to its Store page.
- In Files, press `Enter` on an MP3 for Music, an SVI for Video or a cartridge for its emulator. You can keep these files outside the folders the apps normally list. In a game, press `Esc` to pause and choose the option to return. Save files stay beside the cartridge.
- For a BMP picture or a TSV deck, press `Tab` and choose Paint or Flashcards. `Enter` still shows the picture or text in Files. If a drawing is outside `/drawings`, Paint saves a copy there and keeps the original intact.
- Files opens JPEG, PNG, BMP and the first picture of a GIF. `←` and `→` go to the next one in the folder, `+` and `-` zoom, and the arrows move a zoomed picture. `Enter` shows its size, `Esc` goes back to the list. PNG files open up to about 2,200 pixels wide with transparency and 2,900 without. WebP and HEIC do not open.
- Flashcards includes an example deck. Add UTF-8 files in `/flashcards/*.tsv` with a question and answer separated by a tab on each line. Each deck can have up to 256 cards in 30 KiB. `Enter` reveals the answer. Use `←` to review it later or `→` to mark it learned.
- Insert a microSD card, connect to Wi-Fi and open Map 1.5. Press `D`. Type a city and press `Enter`. Pick a result with the arrows, press `Enter` and choose the center or the whole city. Press `Enter`. For a whole city the app first checks the boundaries. Use the arrows to compare Overview, Detailed (default) and Maximum. Each level shows the estimated file size on microSD. Check coverage and free space, then press `Enter` to download or `Esc` to go back. The app shows Wi-Fi transfer size during download and file size after saving. For large downloads, press `Enter` when prompted to start the next part. If boundaries are missing, `Esc` returns to the center option. On whole-city maps, `WASD` moves one tile at a time. Open the saved `.smap` in `/maps/` offline. Downloads require firmware with streaming HTTPS. [BMP maps](../../apps/map/README.md) still work. Move with arrows and zoom with `+` and `-`. `Enter` saves a pin, `P` returns to it and `C` centers the map. `I` shows cursor coordinates on georeferenced maps. Map does not use GPS.
- Video 2.0 reads `/video/*.svi`. With FFmpeg and ffprobe installed, run `python3 tools/video.py film.mp4 film.svi` on your computer. Copy the file to `/video` on the card. The default is 240×135 at 24 fps. Add `--fps 30` for 30 fps or `--srt film.srt` for UTF-8 subtitles. Old SVI1 files still play. Enter resumes the last clip, `0` restarts it, Space pauses or resumes and arrows skip five seconds. `M` toggles sound, `S` subtitles and `F` the frame counter. From the list, press `B` to play the selected file as fast as possible without sound. Press `B` again or wait until the end for the average frame rate.
- Wikipedia opens on its search field and needs [Wi-Fi](wifi.md) to search. Type a topic, choose an article with `Fn` and the arrows and press `Enter`. `Enter` in an empty field opens a random article, `Tab` changes the language of Wikipedia. In an article the arrows turn pages and `Enter` shows the contents. With a card in, each article stays in `/wiki` for reading without a network. Without one you can read the beginning of a long article, about 24 KB. Your own `.swk` files in `/wiki` are searched as well. The [app's page](../../apps/wikipedia/README.md) says how to make them.
- [Sumi Browser](../../apps/browser/README.md) needs a microSD card and permission to open any HTTPS site and to send forms and cookies. Type a domain or a search query and press `Enter`. Queries go to Mwmbl. `↑` and `↓` move from link to link and scroll the text, `←` and `→` turn the screen. `Tab` jumps to the next link. The bar at the top shows where the selected link leads before `Enter` opens it. `Esc` goes back. Press `B` to add or remove a bookmark, `L` to change the address and `C` to switch between the colours of the site and a plain look. `Enter` on a field fills it in, and on a button it sends the form. Cookies last until you close the browser. Press `K` on a page to keep those of its site, or to forget them. A page that is empty without JavaScript runs its scripts by itself, and `J` runs those of any other page. Large sites can be too much for the device.
- Sushi takes encoded text apart: Base64, gzip, JSON, tokens, shifted alphabets. Type or choose the data and press `Enter` for the step it suggests, or `Tab` for every operation. **Make something** gives passwords, PINs, keys and UUIDs. A result goes to a QR code, to the card or into a computer that Sushi types on as a USB or Bluetooth keyboard, set to the US layout or to Polish (Programmer). Nothing is typed before you press `Enter` on the screen that shows the computer. The history lies on the card as plain text, generated passwords too, so whoever has the card can read it. The [app's page](../../apps/sushi/README.md) has the keys.
- To send Sushi a text from your computer, open **From a computer** in the app. Then use the window **Sushi** in the [Portal](../portal.md#in-the-browser), or `sumi put notes.txt /sushi/inbox.txt` with [sumi](../../tools/sumi/README.md). The command replaces a text that still waits. Up to 8 KB goes in whole.

The file lists of Flashcards, Map and Video show up to 32 files each. Press `R` to refresh after changing cards.

Weather, Sumi Browser, News, Nami, Chat, Mail, FTP, GitHub, Docker, SSH, VPN and the radio's streams need [Wi-Fi](wifi.md). Map needs Wi-Fi only for search and downloads, Wikipedia for everything that is not on the card yet.

For Reader, put EPUB and TXT files in `/books`. Reader tries UTF-8 first. For older TXT files it estimates whether the text uses Windows-1250 or Windows-1251. Very short passages can be ambiguous. If the letters look wrong, save the file as UTF-8 and copy it to the card again.

## Emulators

Insert a microSD card and choose **Install on microSD** in the Store. For a [manual installation](#add-an-app-from-the-card), put the emulator `.app` files in `/apps`. Put your games in the separate folders listed below.

Native games stay in **Games**. In **Emulators**, choose a console cover and press `Enter`.

<img src="../../tests/screens/emulators-gameboy-en.png" width="240" alt="Game Boy in Emulators">

Start the [built-in game](../../games/README.md) with `Enter` on the first row. If a title screen appears, press `Enter` again.

- In Orbit Rush on NES, use the arrows to fly and hold `X` to shield the ship. Collect gold crystals to recharge.
- In Flux Flip on Game Boy, press `X` to reverse gravity. Avoid the spikes and collect diamonds.
- In Glow Tide on PICO-8, steer with the arrows and collect pearls. When the blue bar fills, press `Z` or `X` to clear nearby jellyfish.
- In Sun Run on GBA, fly up or down to catch nine crystals in a row.
- In Sky Post on SNES, use the arrows to fly the plane. Collect letters and avoid storm clouds.
- In Star Tide on Master System and Firefly on PC Engine, move left or right to catch the falling stars.

| Emulator | Folder on the microSD card | File |
| --- | --- | --- |
| [Game Boy / Color](../../apps/gameboy/README.md) | `/gb` | `.gb`, `.gbc` |
| [NES](../../apps/nes/README.md) | `/nes` | `.nes` |
| [PICO-8](../../apps/p8/README.md) | `/p8` | `.p8`, `.p8.png` |
| [GBA](../../apps/gba/README.md) | `/gba` | `.gba` |
| [SNES](../../apps/snes/README.md) | `/snes` | `.sfc`, `.smc` |
| [Sega 8-bit (Master System / Game Gear)](../../apps/sms/README.md) | `/sms` | `.sms`, `.gg` |
| [PC Engine / TurboGrafx-16](../../apps/pce/README.md) | `/pce` | `.pce` (HuCard) |

Copy your own uncompressed files to the folder for each console. Use the arrows to select a game and `Enter` to start it. Leave the card inserted until you exit.

The arrows act as the D-pad. On Game Boy, NES and SNES, `X` is A, `Z` is B, `Enter` is Start and `Tab` is Select. On SNES, `A` and `S` are Y and X, and `Q` and `W` are L and R. On PICO-8, `Z` is O and both `X` and `Enter` are X. Press `Esc` to pause. For games that support saving, save in the game first and then choose **Save and return**. The save goes next to the game as a `.sav` file on Game Boy and NES or `.srm` on SNES.

On Sega, `Z` and `X` are buttons 1 and 2. `Enter` sends Pause on Master System or Start on Game Gear. On PC Engine, `X` is I, `Z` is II, `Enter` is Run and `Tab` is Select. Both apps append `.sav` to the full cartridge name, as in `Moon.gg.sav`. PC Engine supports HuCards without CD or SuperGrafx extensions.

PICO-8 plays small, self-contained cartridges up to 160 KiB using a subset of PICO-8 Lua. The [compatibility notes](../../components/p8/README.md) list the limits.

NES also reads NES 2.0 files and supports MMC3 cartridges (mapper 4). Games larger than 160 KiB read data from the card during play.

Game Boy selects Color mode from the cartridge header. If two games have the same name, see [how to keep their saves separate](../../apps/gameboy/README.md#saving).

GBA is an early prototype without audio. Use `X` and `Z` for A and B, `Q` and `W` for L and R, `Enter` for Start and `Tab` for Select. It keeps saves in `.gba.sav`. The first start of a large game takes a few seconds longer. Games that access the card frequently slow down.

SNES is an early prototype for LoROM and HiROM cartridges without extra chips. It runs silently. Games that wait for the sound processor may stall.

Background music and networking stop during emulation.

## The Store

On `dev`, the Store and USB Portal download new apps and updates from GitHub. Refresh the Store, select an app and choose **Update**. Each compatible app updates independently of the system. If the latest version needs a newer SumiOS, the app's page tells you. You can still open the installed version and download other apps.

Connect to [Wi-Fi](wifi.md) and open **Store**. It has a shelf for **Featured** apps, one for **Updates**, one for **New** apps and one for each category: Games, Emulators, Music & sound, Every day, Web & info, Books & pictures, Servers and Tools. A shelf without an app is left out.

- `←` and `→` choose an app. What it does, and its size or its update, show above the shelf.
- `↑` and `↓` go to the shelf before or after. The line at the bottom names the next one.
- `←` on the first app opens the list of all shelves. Choose one with `↑` and `↓`, then `Enter`.
- Type a name or a package ID such as `mail` to search all apps. `Backspace` deletes a character and `Esc` clears the search.

<img src="../../tests/screens/store-featured-en.png" width="240" alt="Featured apps in the Store">
<img src="../../tests/screens/store-shelves-en.png" width="240" alt="The list of shelves">
<img src="../../tests/screens/store-search-en.png" width="240" alt="Search results in the Store">

The Store loads the whole list when you open it, so shelves and search need no further download. Close and open the Store to check for updates again.

### Install an app

1. Pick an app and press `Enter` to see its details. **Official** under the name means an app of the project. Any other app shows its author there.
2. Choose **Install on microSD**, **Update**, **Open** or **Remove**. Without a card the first is **Install to flash**.
3. Wait on that screen. `Esc` stops the download, and the version you had stays.

With a card in, the app goes to the card and is copied to flash. Without one it goes straight to flash. Nothing is updated until you ask for it.

### Update all apps

The first tile of **Updates** shows how many there are. Choose **Update all** and the Store downloads them one after another. `Esc` stops it, and the apps updated by then stay updated.

<img src="../../tests/screens/store-updates-en.png" width="240" alt="The Updates shelf">
<img src="../../tests/screens/store-update-all-en.png" width="240" alt="Updating all apps">

If one app cannot be updated, the others still are, and the last screen says which one and why. When it lacks space, **Free up space** lists apps you can remove, and then the Store goes on with what is left.

While the [USB Portal](usb.md#files-from-a-browser) runs, use the Store on its page instead.

## Add an app from the card

The project's own packages open at once. Any other asks first, see [apps from outside SumiOS](#apps-from-outside-sumios).

1. Take the package from [`store`](../../store) in the repository, with the version in the [table](../../apps/README.md#published-versions). For a system you built yourself, `make s3-apps` puts them in `build/s3/boot/apps`.
2. Make a folder `apps` in the root of the card and copy the `.app` file straight into it. Subfolders are not read.
3. Put the card in and open the launcher. The app can take a minute to appear.

The first time, the device copies the app to flash. After that it opens at once, also without the card.

## Apps from outside SumiOS

You can also run apps that are not from the project: a friend's, or [one you wrote](../first-app.md). They are off until you turn them on.

Such an app gets full access to the device. It can read your saved Wi-Fi passwords and everything on the card, and SumiOS does not check what it does. Allow only apps from people you trust.

<img src="../../tests/screens/outside-app-en.png" width="240" alt="The question before an app from outside SumiOS opens">

1. Open **Settings → This device → Apps from outside SumiOS** and press `Enter` on **Allow these apps**. After the warning choose **Turn on**.
2. [Copy the package to the card](#add-an-app-from-the-card) and open the app in the launcher.
3. Press `Enter` to allow it or `Esc` to leave it. Nothing is copied to flash before you allow it.

- Your answer counts for this exact build. A new version asks again, and so does the same version built anew. If you have an older one that may open, `Esc` opens that.
- An app that uses the internet then asks about its servers.
- An old version of an app from the **Store** can ask as well. Look for an update there first.
- Mail, Passwords and other apps that work with your accounts open only in versions that the Store lists. Any other says **This version is not on the Store's list. Update it there.**
- The apps you allowed are listed under the switches. To take one off the device, press `Enter` on it and `Enter` again. Its file on the card and what it saved stay.
- To open new apps without the question, press `Enter` on **Ask about new ones** and choose **Turn off**. Any app you open from the card then gets full access at once and joins the list. A new build takes over what the one before it saved, whoever made it. Only a build that would replace an official app still asks. Press `Enter` there again to bring the question back.
- The list holds 31 builds. One more pushes out the oldest, and that app asks again the next time you open it.
- With the switch off, none of these apps opens. They stay on the device and on the list, so they open without a question when you turn it on again.

## Remove an app

Pick it in the **Store** and choose **Remove**. It leaves the card and flash, and its saved account goes too. What the app saved stays. The Store of the [USB Portal](usb.md#files-from-a-browser) does the same without Wi-Fi.

If you only delete the file from `apps` on the card, the copy in flash stays and still opens.

## When flash is full

There is room for 2.75 MB of apps. When it runs out, the app opened longest ago makes room, if its file is still on the card. It is copied again when you next open it. Apps that are only in flash are never removed for you.

## Screenshots

Press `Fn` + `P` anywhere, also in an app. The picture goes to the folder `screenshots` on the card as a PNG file of 240 × 135 pixels, named after the date and time. Before the clock is set the files are numbered. The screen stands still until **Screenshot saved** and the name of the file show at the top. Music plays on.

**No screenshot** comes with the reason, such as no card, a full one or a computer that uses it as a drive. There is no picture of a screen with a password or a code: the password of a network, pairing, the page of the Portal, the fields of an account, the sign-in code of the VPN, a PIN being set, and the whole app Passwords and 2FA. The recorder has to finish recording first. While the device is [locked](lock.md), `Fn` + `P` does nothing.

Everything else on the screen is in the picture, so look at it before you send it to somebody.

## Take the card out

Leave an app that is saving to the card first.

- Apps you opened before still open. The others say **Needs the microSD card**.
- Notes, drawings and books come back with the card.
- Settings are in the device, not on the card.
