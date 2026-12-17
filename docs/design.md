# Design

## Where colour comes from

**The system has no colour of its own.** Boot, launcher, search, settings, dialogs, notifications and the status bar are black, white and the greys below.

**Colour comes from content.** An album cover, a running timer or a picture of an app keeps its colours wherever the system shows it.

**Apps are free.** An app owns the whole 240 × 135 screen and picks its own colours, type and layout. It can use the system components, but it does not have to.

Where the two meet, the system wins:

- A system dialog or notification over an app is drawn in system greys. It comes from the top edge or sits in the middle, and the app around it stays visible.
- An app's icon in the launcher is a single-colour glyph, because the launcher is part of the system.

## Home

Home shows the time and whatever is going on right now.

| State | Screen |
| --- | --- |
| Nothing is running | Black, date and a 62 px clock in the middle |
| Something is running | The clock shrinks to 44 px and moves left, a live card takes the right side |
| Several things are running | The next card shows at the right edge, left and right arrows switch |
| Battery below 15% | One line under the clock says so |

**A live card** is a 96 × 96 picture, two lines of text, an optional progress bar and up to two hues for the background. Music, timers and weather warnings use it. Apps do not run while home is visible, so a card is only data that an app or a service leaves behind, and the system draws it. If it has an end time, the system counts down by itself and removes the card when the time is up.

**The background comes from the picture.** The main hue of the picture and a related one, at most 42° apart, fill a 5 × 3 grid that is blended into a smooth surface. Brightness is fixed so that white text always has a contrast of at least 7:1. A black and white picture gives a grey background. Text on it is never dimmer than `#BBBBBB`, which keeps 4.5:1.

Home changes only when something happens: a track, a minute, a card. Nothing on it moves by itself.

## First start

Five short steps: language, Wi-Fi, the time when there is no network, time zone, and the keys. Esc goes back one step. Until the last step is done, the next start begins again with the first.

- The first screen greets in large type over the list of languages.
- A network is optional. With one, the time is set from it and the time step is skipped.
- The zone is guessed from the language and found by typing a city.
- Every screen is translated, and the same choices are in Settings later.

## Wordmark

The logo is the name, **CardOS**, set in Inter SemiBold with −3% tracking. There is no symbol. Use the files in [`brand/`](../brand/) instead of typing it, and only in white on black or black on white.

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

Inter for the interface, Atkinson Hyperlegible Mono for the terminal. Both are under the SIL Open Font License.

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

The icons are our own, drawn for this screen. They are in [`brand/icons/`](../brand/icons/).

- Solid shapes. A line is used only where the thing itself is a line, such as Wi-Fi.
- Corners use the same curve as the launcher tiles.
- Lines end flat, like the letters of the wordmark.
- Cuts and gaps are never narrower than 3 units of the 32-unit square. That is still a pixel and a half in a 17 px icon.
- An icon shows the thing itself: Snake is a snake, not a game controller.

The set is drawn by [`tools/icons/draw.py`](../tools/icons/draw.py), where a handful of numbers shape every icon. The device stores outlines, not pictures, so one icon serves every size.
