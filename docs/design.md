# Design

## Where colour comes from

**The system starts in greyscale.** Boot, search, settings, dialogs, notifications and the status bar use black, white and the greys below.

**Content keeps its colour.** An album cover, a running timer or a picture of an app keeps its colours wherever the system shows it.

**Apps are free.** An app owns the whole 240 × 135 screen and picks its own colours, type and layout. It can use the system components, but it does not have to.

Where the two meet, the system wins:

- A system dialog or notification over an app is drawn in system greys. It comes from the top edge or sits in the middle, and the app around it stays visible.
- Launcher icons are monochrome by default. Search always uses monochrome glyphs.

## Home

Home shows the time and whatever is going on right now.

| State | Screen |
| --- | --- |
| Nothing is running | A clock face, Weather or Agenda |
| Something is running | The clock shrinks to 44 px and moves left, a live card takes the right side |
| Several things are running | The card moves to x 128 and the next one shows 105 px further, at the right edge. Left and right switch |
| A card has keys | The keys and its two lines take the place of the clock, which moves to the status bar |
| Battery below 15%, an alarm | One notice, placed by the look |
| Notifications nobody has seen | How many there are, in the place of the notice. On the other screens a small bell beside the battery, which goes once the list was open |

**A live card** is a 96 × 96 picture, two lines of text, an optional progress bar and up to two hues for the background. Music, timers and weather warnings use it. Apps do not run while home is visible, so a card is only data that an app or a service leaves behind, and the system draws it. If it has an end time, the system counts down by itself and removes the card when the time is up.

**The background comes from the picture.** The main hue of the picture and a related one, at most 42° apart, fill a 5 × 3 grid that is blended into a smooth surface. Brightness is fixed so that white text always has a contrast of at least 7:1. A black and white picture gives a grey background. Text on it is never dimmer than `#BBBBBB`, which keeps 4.5:1.

**Settings → Display → Home screen** lets you preview each look with left and right. Enter keeps the choice. The same picker is available from Time. The seven clock faces leave room for a notice. Cities shows three places in other time zones.

**Weather** shows the last forecast saved by the [Weather app](../apps/weather), even when offline. Six columns show local time on the device, temperature in Celsius and precipitation probability. The current hour is highlighted. Once the six hours pass, home prompts you to open Weather. Only Enter in the app starts a download. **Agenda** shows the next reminder posted by Calendar. Other live activities and alerts keep their controls. On an empty home screen, Down opens the corresponding app.

**Always On** is off by default. Display groups the switch with brightness and the idle timeout. With Always On enabled, a device that knows the time shows the time and date at the lowest backlight level after the timeout. The clock redraws once per minute. The first key wakes the previous screen. The backlight uses power even on a black screen. Choosing Never turns Always On off. Enabling it with Never selected sets a one-minute timeout.

| Look | Clock | Notice |
| --- | --- | --- |
| Classic | 62 px in the middle, date above | Under the clock, which moves up 8 px |
| Big | Hours and minutes on two lines of 84 px, at the left | Above the name of the day, at the right |
| Day | 62 px, with 24 bars for the hours of the day under it | In place of the hour labels |
| Week | 62 px, with the days of the week under it | In place of the date in the status bar |
| Cities | 62 px under the name of this place, three cities below | In place of the date in the status bar |
| Hands | A dial at the left, day and date at the right | Under the date, up to two lines |
| Words | The time in words, up to three lines of 29 px | Under the words, or in the status bar with three lines |

**A paused card** keeps 45% of the brightness of its background and 42% of its picture, with a sign on the picture: play when stopped, Wi-Fi while it connects.

**Keys beside the card.** A card can bring what its keys do: three keys under left, Enter and right, one wide button, or a short list to tick. The key just pressed shows a grey disc for a moment. Under the keys there is a bar or a short caption.

**Keys.** On home, down opens the keys of the card, Space pauses or resumes what plays, and left and right switch cards when there are several. In the keys, left and right act, Enter is the white button, down opens the app and Esc goes back. In an app, G0 goes home.

**Volume.** Press Fn + − or Fn + = to lower or raise the volume in steps of 10% on system screens. On home, minus and plus also work alone. The volume bar at the top stays visible for 1.4 seconds after the last shortcut. Fn + M mutes or restores the previous level. If the device starts muted, the first restore sets it to 50%. In Settings → Volume, use Left and Right to adjust the level or Enter to mute and restore it.

**Switching cards** takes 260 ms. The card that comes slides in from the right over the one that goes, and the background blends from one set of colours to the other. Going back, the card that goes slides away to the right.

**The system draws its own pictures** for a timer, a recording, a list and a timer that is done. Each has one main colour, from which the background is computed like any other.

Home changes only when something happens: a track, a minute, a card, a key. Nothing on it moves by itself.

## Launcher

**Settings → Display → Icon style** starts on **Classic** for new and updated devices. This keeps the original monochrome launcher. **Color (dark)** and **Color (light)** show the same colour icons on dark and light backgrounds. Apps without colour artwork keep their original glyphs. The choice affects only the launcher and survives a restart.

Press Left or Right to change the style. Enter cycles through all three.

| Color (dark) | Color (light) |
| --- | --- |
| ![Dark launcher](../tests/screens/launcher-color.png) | ![Light launcher](../tests/screens/launcher-light.png) |

The selected tile sits in the middle. In both colour styles, tiles grow smoothly towards the centre and shrink as they leave it. Left and Right move the row, Enter opens the selection and typing starts a search.

- Apps are in the order of their names in the language of the device, without regard to case and accents. Settings is always last.
- From the second game on, the games share one tile, Games, which stands among the apps by its name. A single game is an ordinary app. Enter opens the Games screen:
  - The chosen game's cover fills the top 100 rows, darker towards the bottom left and a little at the top, black from the row down. Over it are Games and the time, the name in 19 px, a white Play button and the time played, such as "Played 2 h 10 min", which shows from the first game on. It counts from opening to closing, without the time the screen was dark: the game runs on then, but nobody plays. The time is stored when the game closes, so a crash or a restart with a game open loses that session's time.
  - Below is a row of small covers, 57 × 32 every 68 px, with a white ring around the chosen one. The row moves only to keep the chosen one whole, and does not wrap.
  - Left and Right move the ring with the spring, Enter plays, Esc goes back to the tile and typing searches. A new cover shows at once.
  - A game without a cover shows its icon large on grey, and in the row on the same grey. So does a game still on the memory card, until it is chosen: only the chosen one is read from the card.
  - The covers are the only colour, and they come from the games.
- Emulators has a separate tile as soon as one emulator is installed. It uses the same cover layout and navigation as Games. **Open** starts the selected emulator. Each emulator handles its own files.
- Search finds each game or emulator by its name and the group by its own name. When an app closes, the launcher keeps it selected in its group.
- A row of five tiles or more wraps. A shorter one would show a tile twice, so it ends at both sides.
- When apps come or go, the selected one stays selected, or else its place.

## Store

| Featured | Category | Shelves |
| --- | --- | --- |
| ![Featured](../tests/screens/store-featured-en.png) | ![Web & info](../tests/screens/store-knowledge-en.png) | ![Shelves](../tests/screens/store-shelves-en.png) |

| Updates | All updates | App |
| --- | --- | --- |
| ![Updates](../tests/screens/store-updates-en.png) | ![All updates](../tests/screens/store-update-all-en.png) | ![Radio](../tests/screens/store-radio-en.png) |

The Store is a stack of shelves: featured apps, updates, new apps, then one for each category. Left and Right move along a shelf, and Up and Down go to the shelf before or after, which the bottom line names. Left on the first app opens the list of shelves over the one that shows. An empty shelf is left out.

The app chosen fills the top: its name, a caption of at most two lines, a button and its size or update. Behind them is a backdrop in the colours of its icon, and the icon itself in large. Featured apps, games and emulators have wide tiles, and their artwork covers the whole width. The backdrop goes from one to the next with the selection, and nothing waits for it.

The first tile of the updates shelf stands for all of them and says how many there are. While they download, the row shows what is done, what is on and what waits. A failure does not stop the rest, so the last screen counts the updates made and offers what helps with the others.

Typing searches every shelf. Results use a vertical list with three names at a time. Enter opens an app's details and Esc returns to the results. Press Esc again to clear the search. Downloads show the amount transferred and a percentage.

## First start

Four short steps: language, the time, time zone, and the keys. Esc goes back one step. Until the last step is done, the next start begins again with the first.

- The first screen greets in large type over the list of languages.
- The time is typed, and the step can be skipped.
- The zone is guessed from the language and found by typing a city.
- Every screen is translated, and the same choices are in Settings later.

## Wordmark

The logo is the name, **SumiOS**, set in Inter SemiBold with −3% tracking. There is no symbol. Use the files in [`brand/`](../brand/) instead of typing it, and only in white on black or black on white.

## Colour

Sixteen greys, `#000000` to `#FFFFFF` in steps of `#111111`. These have names:

| Name | Value | Use |
| --- | --- | --- |
| background | `#000000` | Every system screen without a live card |
| card | `#222222` | Rows, unselected icons, search field |
| sheet | `#333333` | Dialogs, empty part of a progress bar |
| on-focus-secondary | `#666666` | Secondary text on a white card |
| secondary | `#999999` | Values, captions, times |
| status | `#BBBBBB` | Status bar, date |
| focus | `#FFFFFF` | The selected item, primary text |

Every grey is stored as an amount of white. Over a coloured background the same screen therefore turns into translucent white without a second version.

The panel takes RGB565, where green has one more bit than red and blue. Round a grey to 5 bits first and derive the 6-bit green from that result, otherwise the greys pick up a green or purple tint.

## Focus

There is no touch screen, so the selected item has to be obvious at a glance.

- The selected item is white with black content, and slightly larger than its neighbours.
- No other row, icon or button is white.
- Exactly one item is selected at a time.

## Type

Inter for the interface, Atkinson Hyperlegible Mono for the terminal, with the Cyrillic of JetBrains Mono. All are under the SIL Open Font License.

| Role | Size | Weight |
| --- | --- | --- |
| Clock | 62 px, 44 px next to a live card | 600 |
| Greeting on the first start | 52 px | 600 |
| Screen title | 19 px | 700 |
| Selected app name | 17 px | 600 |
| Row | 15 px | 500, 600 when selected |
| Value, caption | 14 px | 500 or 600 |
| Status bar, times | 12 px | 500 or 600 |

The screen is 25 mm wide, so 12 px is the smallest size allowed.

## Measurements

| Element | Value |
| --- | --- |
| Screen margin | 12 px for text, 8 px for cards, 4 px for the selected card |
| List row | 24 px high, 2 px apart, 9 px radius; the selected row is 26 px high |
| Launcher icons | 72 px selected, then 50 px and 38 px, 8 px apart; radius is 24% of the size |
| Dialog | 184 × 101 px, 18 px radius, wider for a long title |
| Cover | 96 px, also 48, 32 and 24 px. They are whole fractions, so one decoded picture serves them all |
| Live card | 96 × 96 px at the right margin, 13 px radius |

Corners are continuous curves, not circular arcs.

## Motion

- Movement follows a spring with a response of 0.38 s and a damping ratio of 0.86. It settles in under half a second.
- A new key press redirects the running animation from its current position and speed. Nothing waits for an animation to finish.
- An app opens by growing out of its launcher icon and closes back into it. The white tile fills with the app's colour on the way.
- A cover that exists on both screens travels from one place to the other.
- The target is 60 frames per second.

## Icons

The Classic icons are our own, drawn for this screen. They are in [`brand/icons/`](../brand/icons/).

- Solid shapes. A line is used only where the thing itself is a line, such as Wi-Fi.
- Corners use the same curve as the launcher tiles.
- Lines end flat, like the letters of the wordmark.
- Cuts and gaps are never narrower than 3 units of the 32-unit square. That is still a pixel and a half in a 17 px icon.
- An icon shows the thing itself: Snake is a snake, not a game controller. The controller stands for all games, on their tile.

The set is drawn by [`tools/icons/draw.py`](../tools/icons/draw.py), where a handful of numbers shape every icon. The device scales each outline to every size.

Both colour styles use [separate artwork](../components/ui/icons/) for launcher tiles. The system matches it by app ID so changing the language keeps the same icon. Apps still provide their usual outline.

The Portal shows the same colour artwork for its windows. Apps of the Cardputer have it on a tile there, in the Store, in Applications and in the search. Only the live screen has an icon of its own, [`screen.svg`](../components/portal/web/icons/screen.svg), in that style.

To rebuild the colour artwork after editing an SVG, run `python3 components/ui/icons/pack.py` with Pillow 11.3.0 and resvg-py 0.3.2. The generated images are in the repository, so regular builds need neither package. Then run `python3 components/ui/icons/skies.py`, which takes the backdrops of the Store from the colours of the icons.

`make build/host/test_launcher && build/host/test_launcher` compares the three styles with the [approved tiles](../tests/screens/launcher-icons.png). The test packs the classic SVG from each app's manifest. When the images differ, inspect `build/pictures/tests/screens/launcher-icons.png` before updating the approved picture. Check small gaps and holes, especially in the classic artwork.

## The desktop of the Portal

The Portal is a desktop in the browser, with a top bar, tiles and a dock. Its tokens are at the top of [`style.css`](../components/portal/web/style.css), once for the dark mode and once for the light one.

- Windows, their side columns and their frames are neutral greys of one family. A frame is a shade lighter than its window, and the active window has the lightest.
- The accent fills: the main button of the active window, a switch that is on, the chosen day, the mark of the active app in the dock. It is never an outline. The focus ring and the frame of a chosen item are grey.
- By default the accent takes its hue from the wallpaper. The mode sets its lightness, so that text on it has a contrast of at least 4.5 to 1 with every hue.
- An inactive window has a grey main button and quieter titles, so one window at a time asks for attention.
- The top row of an app is its title bar. The buttons of the window stand at the end of that row, and a side column goes up to the top edge.
- The wallpapers are drawn by [`walls.js`](../components/portal/web/walls.js) in the browser, so they are sharp on every screen and take no space on the device.
- Terminal and the windows that apps bring are dark in both modes.
