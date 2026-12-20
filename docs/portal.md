# Portal

The portal shows the device in a browser on the same home network: its screen, live, with your computer's keyboard as its keys, and the memory card as files, notes and drawings. The `sumi` command does the same from a terminal.

It has not been tried on a device with Wi-Fi yet. Tell us what you find.

The optional [USB Portal](portal-usb.md) uses a direct cable connection. It is experimental and disabled in regular builds.

## Turning it on over Wi-Fi

Settings › Portal. The device joins a known Wi-Fi network and shows a 6-digit code and two addresses:

- `http://sumi.local` works on most computers and phones. If another device on the network already has that name, it takes `sumi-2.local` and shows that instead.
- `http://192.168.…` always works.

On the same trusted LAN, open the HTTP address shown on the Cardputer and type the code. The code changes after every pairing and each time the portal is turned on.

The portal stays on until it is turned off in Settings, Wi-Fi goes, or the device restarts. While it is off nothing listens, and the memory it took is given back.

## In the browser

- **Screen**: what the device shows, up to 15 times a second. "Control with keyboard" sends your keys to the device; Esc twice gives the keyboard back. At most two browsers watch at once.
- **Files**: the card's folders. Send files by dropping them on the window, download, rename, make folders and delete. Folders the system keeps, such as `/sumios`, cannot be changed.
- **Notes**: the text files in `/notes`, the same ones the Notes app opens.
- **Paint**: drawings in `/drawings`, 240 × 135 in the device's 16 colours, saved in the same format as the Paint app.

### Store

Open **Store** from the dock. **All** lists offers from the public SumiOS catalogue. **Mine** shows the offers that match IDs in the device launcher. Packages installed manually without a matching public offer are outside this view. The browser searches and sorts across the full catalogue and shows 16 results per page. On a phone, tap a row to see its details and **App list** to return.

Choose **Install…** or **Manage…** to ask the Cardputer to look up that offer independently. Check the version and destination before confirming the install, update or removal. With a microSD card the Store saves new packages in `/apps`. With no card it uses internal flash. Flash space is counted in 64 KiB pages. Opening a card app on the device creates a copy in flash. A card error stops the operation. After changing cards, cancel the pending offer and request a new one.

On **Wi-Fi**, the Cardputer downloads the selected package itself. Closing the window lets the device finish. In the [experimental USB Portal](portal-usb.md), only the computer needs internet access. Check the version offered for USB before confirming. The browser downloads the official package, then sends it over the cable. Keep Store open until the transfer finishes. Closing the window cancels an incomplete transfer. Once the device has all the bytes it can finish writing independently.

**Stop** cancels a download or a transfer before the final write. After a lost connection, refresh Store and check **Mine** before trying again. Only one session can act on an offer at a time. If the device is busy, close the local Store or active app and retry. The other desktop windows remain available.

### Device settings

Open **Settings** from the dock after pairing. Adjust brightness, volume, watch face, icons, screen timeout, Always On, clock format, automatic time, time zone by city, device language and Bluetooth. Choose a finite timeout before enabling Always On. **Save** applies the changes to the Cardputer. **Cancel** discards your edits. Reload the page after saving a language change to update the browser interface.

Wi-Fi and VPN are read-only here. Change networks on the device. Settings never requests network passwords, VPN keys or sign-in links. Turn off Portal before trying the [experimental Cardputer Tailscale client](../apps/vpn/README.md) on supported firmware. This ends the browser connection. Connectivity on hardware remains unverified.

The Portal hides the entire `/vpn` folder, including FAT short names. Even paired clients cannot
list, read, upload, delete or move profiles through the file API. Put `/vpn/wg0.conf` and
`/vpn/client.ovpn` directly on the card with a trusted reader. The SD card is **unencrypted**.
Native applications use a separate file API. Its public operations also hide the folder, including
from Files and Terminal under remote control. The system VPN reader retains direct access.
This does not sandbox arbitrary native code. Install only trusted apps and keep the card and
backups private.

The [standalone desktop](../tools/desktop/README.md) runs separately. Its [VPN panel](../tools/desktop/vpn.md) uses a local bridge to inspect the Mac's connections. It cannot change the Cardputer's route.

## From a terminal

```sh
sumi pair sumi.local        # asks for the code
sumi ls /notes
sumi put list.txt /notes/
sumi get /notes/list.txt
```

It needs only Python 3.9. Everything it can do is in [tools/sumi/README.md](../tools/sumi/README.md).

## Safety

- Only devices on the same network can reach the Portal. Opening Store fetches the [public index](https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/sumios.json) directly from GitHub without credentials or a referrer. Search terms, the installed list and Portal session credentials stay local. Over USB the browser also requests the confirmed package from the official repository. GitHub sees that package path. The browser omits credentials and the referrer and rejects redirects.
- A browser or computer needs the code from the screen once, then stays paired for 90 days from its last visit. At most 8 are remembered.
- After three wrong codes the device waits before it checks another, longer each time.
- The connection is plain HTTP, as on any home device without a certificate. Use it at home, not on a shared network you do not trust.
- "Disconnect from the Cardputer" in the browser ends that pairing. `sumi logout --all` ends every one, browsers too.

## For developers

The rules both sides follow, every address and answer, are in the portal's own code: the pure parts in [`components/portal/src`](../components/portal/src) with tests on the computer, the server in [`components/portal/device`](../components/portal/device), and the web pages in [`components/portal/web`](../components/portal/web).

A paired `GET /api/settings` returns the settings, a `version` and localized `cities`. Send only changed writable fields and that version in a JSON `POST /api/settings`, for example `{"version":3,"volume":6}`. The response contains the updated snapshot. A stale version returns HTTP 409 (`conflict`). The browser keeps the draft until you choose **Refresh** to discard it and load the current values. Reapply the changes you still want. A busy device returns HTTP 503. Retry once it is ready.

The paired launcher's `GET /api/apps?offset=0` returns up to five entries in `apps`, including each ID, localized name and optional base64 icon. Follow `next` until it is zero. `POST /api/apps` takes the installed ID alone as its text body. A successful response means the screen task accepted the request. The device handles opening the package and displays any errors. A missing ID returns HTTP 409, a busy device HTTP 503. The loopback simulator can launch only installed apps whose sources are included in the checkout.

To work on the web pages without a device:

```sh
node tools/portal/mock.mjs --app apps/snake
```

It prints an address and a code: open the address, as you would the device's, and type the code. The simulated device shows the app on its screen and keeps its card in `build/portal/card`. `make test-portal` and `make test-sumi` test the pages' code and the command line against it.

### Updating Terminal

The browser runs the parser, shell and translations from [apps/terminal](../apps/terminal) in a worker. After changing them, run `sh tools/portal/terminal/build.sh` and include the updated `components/portal/web/terminal.wasm`. The script needs Python 3, Clang with a wasm32 target and `wasm-ld` (it also looks in the Rust toolchain). Regular firmware builds use the bundled module.

### Translating the Portal

Edit [pl.json](../components/portal/text/pl.json) and [en.json](../components/portal/text/en.json) together. Keep the same keys, named placeholders such as `{version}` and array order. Plurals use `one` and `other` in English and `one`, `few`, `many` and `other` in Polish. The Portal and Cardputer share the Polish `shopSummary_` translations. They apply only to matching app IDs with unchanged English summaries and no localized catalogue description. Keep each Polish summary within the two lines checked by `test_listing`.

The firmware packer and the local mock embed both dictionaries in `/i18n.js`. Switching language needs no extra request. Run `make test-portal` to check the translations and compare the two generated modules.

### Testing the Store

The mock serves a local 200-offer catalogue to loopback clients only. Run `node tools/portal/mock.mjs --app none --lang en` and pair at the printed 127.0.0.1 address. Use `--store-flash` to simulate a missing card. The mock adds numbered examples to the repository index and simulates an available Calculator update and an installed Notes app. The Store writes to an in-memory list, never to the card fixture. Restart the mock to reset that list.

For the USB flow, use `node tools/portal/mock.mjs --app none --store-usb`, optionally with `--store-flash`. This mode is loopback-only. The browser fetches the real public index and packages. The mock trusts the checkout's `sumios.json` and verifies the uploaded bytes against it. It only changes the in-memory installed list after accepting the entire package and matching its digest.

The authenticated device API returns status at `GET /api/store` and launcher IDs at `GET /api/store/installed?offset=0`. Follow `next` until zero. Send plain text `select <id>` to `POST /api/store`, then poll status until ready. The selection token binds `install <id> <token>`, `remove <id> <token>`, `stop <token>` and `close <token>` to the offer. A stale token returns HTTP 409. Never repeat a write automatically on a lost response.

With `usb: true`, the device looks up a trusted offer locally. Its `file`, `size`, `version` and `sha256` determine the download. After the user confirms and the browser has checked the file, `install` starts the receiver. Send raw chunks of up to 2048 bytes with `PUT /api/store/package?id=<id>&token=<token>&offset=<offset>`. Begin at zero and require `next` to equal the offset plus the chunk length. Retry a chunk only on explicit HTTP 503. Poll the Store for the final outcome. The last acknowledgement alone does not establish a successful installation.

Run `node --test tools/portal/test_mock.mjs` for the HTTP tests. With Playwright and Chromium available, run `node tools/portal/browser.test.cjs` for paired desktop and mobile checks in Polish and English. `NODE_PATH` may point to a separate Playwright installation. Set `PORTAL_SHOTS` to an output folder to save screenshots and optionally set `PORTAL_TEST_APP=apps/calculator` to start the live app simulator.

By default the Chromium tests intercept GitHub requests and serve the index and packages from the checkout. Set `PORTAL_PUBLIC=1` for a live public index and QR package download in the Polish USB test. Uploads still go only to the loopback mock. Set `PORTAL_USB_SHOTS` to a folder for USB confirmation and transfer screenshots.
