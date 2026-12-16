# Design

## Two spaces

**The system is black and white.** Boot, home, launcher, search, settings, dialogs, notifications and the status bar use the greys below and nothing else.

**Apps are free.** An app owns the whole 240 × 135 screen and picks its own colours, type and layout. It can use the system components, but it does not have to.

Where the two meet, the system wins:

- A system dialog or notification over an app is drawn in system greys.
- An app's icon in the launcher is a single-colour glyph, because the launcher is part of the system.

## Wordmark

The logo is the name, **CardOS**, set in Inter SemiBold with −3% tracking. There is no symbol. Use the files in [`brand/`](../brand/) instead of typing it, and only in white on black or black on white.

## Colour

Sixteen greys, `#000000` to `#FFFFFF` in steps of `#111111`. These have names:

| Name | Value | Use |
| --- | --- | --- |
| background | `#000000` | Every system screen |
| card | `#222222` | Rows, unselected icons, search field |
| sheet | `#333333` | Dialogs, empty part of a progress bar |
| on-focus-secondary | `#666666` | Secondary text on a white card |
| secondary | `#999999` | Values, captions, times |
| status | `#AAAAAA` | Status bar, date |
| focus | `#FFFFFF` | The selected item, primary text |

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
| Clock | 62 px | 600 |
| Screen title | 19 px | 700 |
| Selected app name | 17 px | 600 |
| Row | 15 px | 500, 600 when selected |
| Value, caption | 14 px | 500 |
| Status bar, times | 12 px | 500 or 600 |

The screen is 25 mm wide, so 12 px is the smallest size allowed.

## Measurements

| Element | Value |
| --- | --- |
| Screen margin | 12 px for text, 8 px for cards, 4 px for the selected card |
| List row | 24 px high, 2 px apart, 9 px radius; the selected row is 26 px high |
| Launcher icons | 72 px selected, then 50 px and 38 px, 8 px apart; radius is 24% of the size |
| Dialog | 184 × 101 px, 18 px radius |

Corners are continuous curves, not circular arcs.

## Motion

- Movement follows a spring with a response of 0.38 s and a damping ratio of 0.86. It settles in under half a second.
- A new key press redirects the running animation from its current position and speed. Nothing waits for an animation to finish.
- An app opens by growing out of its launcher icon and closes back into it.
- The target is 60 frames per second.

## Icons

[Phosphor](https://phosphoricons.com), MIT licence: the fill style, and bold for symbols made of lines such as Wi-Fi and Bluetooth.
