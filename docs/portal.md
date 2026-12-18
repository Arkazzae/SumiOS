# Portal

The portal shows the device in a browser on the same home network: its screen, live, with your computer's keyboard as its keys, and the memory card as files, notes and drawings. The `sumi` command does the same from a terminal.

It has not been tried on a device with Wi-Fi yet. Tell us what you find.

## Turning it on

Settings › Portal. The device joins a known Wi-Fi network and shows a 6-digit code and two addresses:

- `http://sumi.local` works on most computers and phones. If another device on the network already has that name, it takes `sumi-2.local` and shows that instead.
- `http://192.168.…` always works.

Open one in a browser and type the code. The code changes after every pairing and each time the portal is turned on.

The portal stays on until it is turned off in Settings, Wi-Fi goes, or the device restarts. While it is off nothing listens, and the memory it took is given back.

## In the browser

- **Screen**: what the device shows, up to 15 times a second. "Control with keyboard" sends your keys to the device; Esc twice gives the keyboard back. At most two browsers watch at once.
- **Files**: the card's folders. Send files by dropping them on the window, download, rename, make folders and delete. Folders the system keeps, such as `/sumios`, cannot be changed.
- **Notes**: the text files in `/notes`, the same ones the Notes app opens.
- **Paint**: drawings in `/drawings`, 240 × 135 in the device's 16 colours, saved in the same format as the Paint app.

## From a terminal

```sh
sumi pair sumi.local        # asks for the code
sumi ls /notes
sumi put list.txt /notes/
sumi get /notes/list.txt
```

It needs only Python 3.9. Everything it can do is in [tools/sumi/README.md](../tools/sumi/README.md).

## Safety

- Only devices on the same network can reach it. Nothing goes through a server on the internet.
- A browser or computer needs the code from the screen once, then stays paired for 90 days from its last visit. At most 8 are remembered.
- After three wrong codes the device waits before it checks another, longer each time.
- The connection is plain HTTP, as on any home device without a certificate. Use it at home, not on a shared network you do not trust.
- "Disconnect from the Cardputer" in the browser ends that pairing. `sumi logout --all` ends every one, browsers too.

## For developers

The rules both sides follow, every address and answer, are in the portal's own code: the pure parts in [`components/portal/src`](../components/portal/src) with tests on the computer, the server in [`components/portal/device`](../components/portal/device), and the web pages in [`components/portal/web`](../components/portal/web).

To work on the web pages without a device:

```sh
node tools/portal/mock.mjs --app apps/snake
```

It prints an address and a code: open the address, as you would the device's, and type the code. The simulated device shows the app on its screen and keeps its card in `build/portal/card`. `make test-portal` and `make test-sumi` test the pages' code and the command line against it.
