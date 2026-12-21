# Portal

The portal shows the device in a browser on the same home network: its screen, live, with your computer's keyboard as its keys, and the memory card as files, notes and drawings. The `sumi` command does the same from a terminal.

It has not been tried on a device with Wi-Fi yet. Tell us what you find.

The optional [USB Portal](portal-usb.md) uses a direct cable connection. It is experimental and disabled in regular builds.

## Turning it on over Wi-Fi

Choose **Settings → Portal**. The device joins a known Wi-Fi network and shows a six-digit code, its local name and its IP address. Open the displayed address on a trusted LAN. If the name is already in use the device tries the next one, such as `sumi-2.local`. The code changes on each pairing and each time you turn on Portal.

For the application windows, create a unique certificate with `sh tools/portal/portal-tls.sh ./SD` and keep the displayed SHA-256 fingerprint. The script requires OpenSSL. It accepts an optional second argument with a fixed IPv4 address if you need to connect by IP. With Portal off, copy the new pair to `/accounts/portal.crt` and `/accounts/portal.key` on the microSD. Open [https://sumi.local](https://sumi.local) or the matching HTTPS name shown on the device. Verify the self-signed certificate fingerprint before entering the pairing code. Protect the private key and replace the pair before its one-year expiry.

The [HTTPS server](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/protocols/esp_https_server.html) runs on the Cardputer. With no certificate, the standard Portal starts on HTTP and the service API is blocked. Check the displayed scheme before pairing. HTTP and HTTPS keep separate sessions.

The portal stays on until it is turned off in Settings, Wi-Fi goes, or the device restarts. While it is off nothing listens, and the memory it took is given back.

## Application windows

Open **Applications → Web desktop** for Mail, GitHub, Nami, News, Docker, FTP and SSH. Select **Settings → App accounts** or the account icon in an application to manage profiles. The Cardputer connects to the configured servers. Each application has a separate browser window and a native view that works with Portal off. Nami plays on the device. The native and browser interfaces share the profiles and one network worker. If it is busy, wait for the active operation to finish.

The windows of Docker, GitHub, Mail, Nami, News and SSH come with their apps, as the next section describes. The account form is always the Portal's own. These windows come after the others on the Web desktop and in App accounts. While one of them has the focus, the desktop's keyboard shortcuts do not work: click outside it first.

The [Polish guide](aplikacje.md) covers setup, supported protocols and controls. You can also edit the [sample profiles](../examples/accounts/) and copy the ones you need to `/accounts` on the card. Ordinary file access hides that directory. The account editor never returns stored secrets. Passwords, tokens and keys on the microSD are readable to anyone with the card or native code execution. Paired browsers can act as the configured users. Grant limited access and pair only trusted clients.

## Windows that apps bring

The Portal itself has the desktop, Files, Notes, Paint, Terminal, Live screen, Store, Settings, the Applications list, the App accounts editor, pairing and HTTPS. An app can bring a window of its own for the Portal. Docker, GitHub, Mail, Nami, News and SSH do. FTP still has its window in the Portal itself, because it works with files on the card.

**The file.** An app's window is one file next to its package, `<id>.portal`. It holds the window's page, scripts, styles, icon and `portal.json`, each one gzipped, in at most 64 KiB. The package stays byte for byte the same. [docs/apps.md](apps.md#a-window-in-the-portal) says how an app makes one.

**Where the device finds it.** The firmware carries the windows of its own services, listed in [`extensions.json`](../components/portal/extensions.json). Any other comes from `/apps/<id>.portal` on the card, and the Portal lists it after pairing. The device serves a window from the card only when an app with that id is installed, in flash or on the card. It never serves one under the id of a window the firmware carries, of one of the Portal's own windows, or of Mail, Nami, News, Docker, FTP or SSH. So a stray file cannot borrow a system service's calls. `/x/` never decodes a path. It opens only `/apps/<id>.portal`, and a path of any other shape is not found. With the card out, a window from the card is not listed, and one already open says it could not connect. Insert the card and reload the page. Copying a window to flash with its app comes later.

**What a window may do.** It runs in a frame with its own sandbox. It has no address of its own, no cookie, no storage and no network. It cannot read the Portal's page. It can only send messages to the Portal, and the Portal checks each one against the app's `portal.json`:

- It may call its own app's service, and only the calls the app declared. The Portal adds the app's id itself.
- A call declared as binary answers in bytes, at most 32 KiB. A larger answer is refused, and every other call answers in text.
- It may ask the Portal to open the app's account form. The form is the Portal's own, so the window never sees a stored password or token.
- It may tell the Portal that it holds unsaved text. The Portal then asks before it closes the window.
- Its questions are drawn inside the window. The sandbox blocks the browser's own dialogs. A question only stops a hasty click. What an account allows, such as sending mail or stopping containers, is set in the account form and checked by the device.
- It never reaches Files, Notes, settings, pairing, the Store, another app or another app's account.
- If it goes to another page, the Portal stops answering it and shows an error. A page outside the Portal does not load at all, and a Portal address opens without the session cookie.
- A message from anywhere else, an argument longer than 6000 bytes, a second call while one is still running, and a call outside the declaration are refused.

Official windows and windows from other sources follow the same rules. The device sends each file with a policy that keeps the sandbox even when the file is opened on its own.

The native build's [USB Portal](../targets/s3/net/README.md) has no app windows yet. When it gets them, it will serve only a window whose size and SHA-256 a `portal` line of the [signed list of official apps](versioning.md#the-list-of-official-apps) names.

## In the browser

Open **Applications** from the dock or the desktop context menu. **On Cardputer** lists the installed apps from flash and the card. Search by name or app ID and press Enter to open the first match. Opening an app here switches the device to it and brings up **Live screen**. Choose **Control with keyboard** to interact with it. **Web desktop** opens tools in the browser. Press Esc to leave Applications.

Open **Widgets** from the top bar or by right-clicking the desktop. Choose which of the clock, latest note and latest drawing to display. The browser remembers these choices for this address. Right-click a widget and choose **Hide widget** to hide it without changing the card. The top bar stays visible in full screen.

- **Live screen** streams up to 15 frames per second. Minimizing the window, hiding the browser tab or pressing **Pause** releases the viewer slot. You can save the paused frame as a PNG. **Controls** shows the arrow keys, Esc and Enter for touch or mouse input. **Control with keyboard** sends your keys to the device. Press Esc twice to take the keyboard back. At most two browsers can watch at once.
- **Files** lets you browse the card, preview or download files, upload, create folders, rename and delete items. The system protects folders such as `/sumios` from changes.
- **Notes**: the text files in `/notes`, the same ones the Notes app opens.
- **Paint**: drawings in `/drawings`, 240 × 135 in the device's 16 colours, saved in the same format as the Paint app.
- **Terminal** runs the SumiOS shell against the same card as Files. It has read-only access. Click the path in the toolbar to open that folder in Files. Type `help` for commands, Tab for completion or Ctrl+C to cancel. **History** puts a previous command back at the prompt for editing. Reading a file transfers it to the browser, even for `head` and `tail`. Closing the window clears command history.

Right-click the desktop, a widget, a dock icon, a window title bar, a note in the list or an item in Files for actions. In Files, right-click a folder and choose **Open in Terminal** to start there. Shift+F10 opens the menu for a focused item. Use the arrow keys to navigate, Enter to select or Esc to dismiss.

### Using the desktop

Click **SumiOS** for system actions, the current app name for commands and open windows, or the clock in the top bar for device details. With a menu open, move the pointer between the titles or press the left and right arrow keys. You can also hold the mouse button on a title and release over a command.

On a desktop, click the wallpaper to reveal your widgets. Click it again or press Esc to bring back just the windows you were using. Drag a window by its title bar to the left or right edge to use half the screen, or to the top to maximize. Press Esc during a drag to cancel. Double-click the title bar to restore the window.

Click an active app in the dock to minimize it and click again to bring it back. Hold an icon to open its menu. Drag icons with the mouse or focus one and press **Shift+Left** or **Shift+Right** to reorder. The browser remembers the order locally. Shortcuts stay with their apps. Right-click any icon and choose **Restore dock layout** to undo a rearrangement.

The dock magnifies near the mouse. Minimizing and restoring a window moves it toward or away from its icon. The desktop skips these effects on narrow screens and when the system's reduced motion preference is on.

### Browsing Files

Use the back and forward buttons or **Alt+Left** and **Alt+Right** to revisit folders. Click a folder in the path to jump to it. Switch between a list and icons with **Ctrl+Shift+L** and **Ctrl+Shift+G**. The browser remembers the view. Sort by name, size or modification time. Folders always come first. Search filters the current folder and ignores case and accents.

Select a file to preview it. The browser reads common text formats up to 256 KiB and BMP, PNG, JPEG or WebP images up to 4 MiB. On a wide screen you can expand the preview. The arrows beside the date step through the filtered files. Press Esc to return to the list. Use **Download** to save the file to your computer. Text files in `/notes` and BMP files in `/drawings` also open in the matching web editor.

Drop files on the window or choose **Send files**. Confirm each existing name you want to replace. Declining skips that file and continues the upload.

### Writing in Notes

The list button hides or shows the sidebar. On a phone it switches between the list and the open note. Sort by date or title. **Ctrl+F** searches titles and text, ignoring case and accents. The browser reads up to twelve previews first, then reads other notes one at a time during a search. Files over 32 KB are searched by title until you open them. The Cardputer can only read the first 32 KB of such files.

Notes with tasks open in **Preview**. Tick a box to update the count, then **Save** to write the changes to the card. **Edit** shows the plain text, including the Cardputer's `- [ ] ` and `- [x] ` markers. **Ctrl+Shift+E** switches views.

In the editor, select one or more lines and choose **Checklist** (**Ctrl+Shift+9**) or **Bulleted list** (**Ctrl+Shift+8**). Press Enter to continue a list and Enter on an empty item to end it. **Ctrl+Shift+Enter** checks or unchecks the selected tasks.

The title sets the filename in `/notes`. The **…** menu lets you download the current text as a TXT file, save a separate copy or refresh from the card. If the device has a newer version, you can save your changes as a copy or load the device version.

### Drawing in Paint

Choose a colour with a click. Right-click a swatch to choose a second colour, then draw with the right mouse button to use it. **X** swaps the colours. Alt-click the canvas to sample a colour.

Drag a line (**L**), rectangle (**R**) or ellipse (**O**). Hold Shift to snap a line to 45° steps or draw a square or circle. **F** toggles solid fill for rectangles and ellipses. Press Esc during a stroke to cancel it. Each finished stroke takes one undo step.

Zoom with the mouse wheel or the **−** and **+** controls. Move around with the hand tool (**H**), middle mouse button or the overview on larger screens. **D** toggles the pixel grid and **0** fits the canvas to the window.

**Save** writes a 240 × 135, 16-colour BMP to the Cardputer. The arrow beside **Save** lets you save a copy, download a PNG or BMP to your computer or clear the canvas. You can undo a clear. On narrow screens the same menu includes **New** and **Insert photo**.

### Keyboard shortcuts

Press **?** outside a text field, **Ctrl+/** or **⌘+/** to open the searchable shortcut guide for the current app. The keyboard button in the top bar and the desktop context menu also open it. **Esc** closes the guide. On a Mac, **⌥** means Option (Alt) and **⌘** means Command.

Open **Settings → Shortcuts** or click the pencil in the guide. Search by action or key, click the combination you want to change, press the new keys and choose **Save**. If the combination is taken, the editor shows which action uses it. Separate apps can use the same combination. You can disable one shortcut, return it to its default or use **Restore defaults** for all apps.

The browser saves changes locally for this Portal address. The guide, tooltips and menus update immediately. Text fields keep normal typing and editing keys. Standard controls such as Tab, Enter and Esc and the double Esc to release the Cardputer keyboard stay fixed.

The default shortcuts include the following.

- **Alt+1** opens Applications. **Alt+2** through **Alt+8** open the other dock apps in their original order. **Ctrl+K** or **⌘+K** also opens Applications. In Terminal, Ctrl+K cuts text after the cursor.
- **Ctrl+Alt+Left** and **Ctrl+Alt+Right** tile the current window when there is enough room. On Mac, use Control and Option with the arrow keys.
- **Alt+0** hides or restores visible windows. **Alt+M** minimizes the current window, **Alt+Enter** toggles its size and **Alt+W** closes it. Use **Alt+G** for Widgets and **Alt+Shift+F** for full screen.
- Use **Ctrl+F** to search Files, Notes, Settings or Store, **Ctrl+Enter** to create a folder, note or drawing and **Ctrl+S** to save. On Mac these also work with Command. In Files, focus a row with the arrow keys, then use **F2** to rename, **Delete** to request deletion or **Alt+T** to open the folder in Terminal.
- In Live screen, **Alt+P** pauses or resumes the preview, **Alt+J** toggles the on-screen controls and **Alt+K** sends keyboard input to the Cardputer. Press **Esc** twice to return to desktop shortcuts. Browser and system shortcuts may take priority.

### Store

Open **Store** from the dock. **All** lists offers from the public SumiOS catalogue. **Mine** shows the offers that match IDs in the device launcher. **Discover** shows the remaining offers. Select an installed app and choose **Launch on Cardputer** to start it and open Live screen. Packages installed manually without a matching public offer are outside this view. The browser searches and sorts across the full catalogue and shows 16 results per page. On a phone, tap a row to see its details and **App list** to return.

Choose **Install…** or **Manage…** to ask the Cardputer to look up that offer independently. Check the version and destination before confirming the install, update or removal. With a microSD card the Store saves new packages in `/apps`. With no card it uses internal flash. Flash space is counted in 64 KiB pages. Opening a card app on the device creates a copy in flash. A card error stops the operation. After changing cards, cancel the pending offer and request a new one.

On **Wi-Fi**, the Cardputer downloads the selected package itself. Closing the window lets the device finish. In the [experimental USB Portal](portal-usb.md), only the computer needs internet access. Check the version offered for USB before confirming. The browser downloads the official package, then sends it over the cable. Keep Store open until the transfer finishes. Closing the window cancels an incomplete transfer. Once the device has all the bytes it can finish writing independently.

**Stop** cancels a download or a transfer before the final write. After a lost connection, refresh Store and check **Mine** before trying again. Only one session can act on an offer at a time. If the device is busy, close the local Store or active app and retry. The other desktop windows remain available.

### Device settings

Open **Settings** from the dock after pairing. Adjust brightness, volume, watch face, icons, screen timeout, Always On, clock format, automatic time, time zone by city, device language and Bluetooth. Choose a finite timeout before enabling Always On. **Save** applies the changes to the Cardputer. **Cancel** discards your edits. Reload the page after saving a language change to update the browser interface.

Use **Search settings** to find a control or keyboard shortcut. Press Enter to open the first result. Switching sections preserves unsaved changes.

Open **Settings → Developer mode** for the device log and firmware upload. You can also right-click **Settings** in the dock to go there directly. The log keeps up to 2,000 lines. Filter entries by text and use the download button to save matching lines as a text file. Firmware upload requires developer mode on the device.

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

The current `sumi` CLI uses plain HTTP. Use the browser for the HTTPS Portal and application windows.

```sh
sumi pair sumi.local        # asks for the code
sumi ls /notes
sumi put list.txt /notes/
sumi get /notes/list.txt
```

It needs only Python 3.9. Everything it can do is in [tools/sumi/README.md](../tools/sumi/README.md).

## Safety

- The files of app windows, under `/x/`, are public code and need no pairing. They hold no data from the device. A window gets data only through the Portal's checks.
- Only devices on the same network can reach the Portal. Opening Store fetches the [public index](https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/sumios.json) directly from GitHub without credentials or a referrer. Search terms, the installed list and Portal session credentials stay local. Over USB the browser also requests the confirmed package from the official repository. GitHub sees that package path. The browser omits credentials and the referrer and rejects redirects.
- A browser or computer needs the code from the screen once, then stays paired for 90 days from its last visit. At most 8 are remembered.
- After three wrong codes the device waits before it checks another, longer each time.
- Only pair over a trusted network. Without a certificate HTTP carries screen, file and session data in clear text. HTTPS uses secure cookies and WSS.
- "Disconnect from the Cardputer" in the browser ends that pairing. `sumi logout --all` ends every one, browsers too.

## For developers

The rules both sides follow, every address and answer, are in the portal's own code: the pure parts in [`components/portal/src`](../components/portal/src) with tests on the computer, the server in [`components/portal/device`](../components/portal/device), and the web pages in [`components/portal/web`](../components/portal/web).

A paired `POST /api/service` accepts a plain text body with the application ID, action and arguments separated by newlines. It requires HTTPS over Wi-Fi or the experimental USB transport. A 202 response provides a ticket for that session. Send `poll` or `cancel` followed by a newline and the ticket to the same endpoint. Keep polling while the result is 202. Completed responses expire after 15 seconds. Cancellation cannot undo an operation already executed on the server. Check the outcome before repeating a write.

A paired `GET /api/settings` returns the settings, a `version` and localized `cities`. Send only changed writable fields and that version in a JSON `POST /api/settings`, for example `{"version":3,"volume":6}`. The response contains the updated snapshot. A stale version returns HTTP 409 (`conflict`). The browser keeps the draft until you choose **Refresh** to discard it and load the current values. Reapply the changes you still want. A busy device returns HTTP 503. Retry once it is ready.

The paired launcher's `GET /api/apps?offset=0` returns up to five entries in `apps`, including each ID, localized name and optional base64 icon. Follow `next` until it is zero. `POST /api/apps` takes the installed ID alone as its text body. A successful response means the screen task accepted the request. The device handles opening the package and displays any errors. A missing ID returns HTTP 409, a busy device HTTP 503. The loopback simulator can launch only installed apps whose sources are included in the checkout.

A paired `GET /api/extensions` lists the app windows there are, as `{"extensions":["github"]}`: those the firmware carries, then those on the card, at most 16. `GET /x/<id>/<name>` gives one file of a window, gzipped. `/x/<id>/portal.json` is what the app declared. The bridge's checks are in [`ext-bridge.js`](../components/portal/web/ext-bridge.js), and the device's reader of the file in [`extension.c`](../components/portal/src/extension.c).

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

The mock makes the windows the firmware carries from `apps/<id>/portal` on each visit, and serves the others from `apps/<id>.portal` in its card folder. Run `node --test tools/portal/test_extensions.mjs` for the checks of the bridge and the serving of the files.

Run `node tools/portal/services.test.cjs` with Playwright and Chromium for the seven application windows on a simulated device. It also checks that GitHub's window cannot read cookies or storage, fetch from the device or make a call it did not declare. Set `SUMI_SHOTS` for screenshots and optionally `CHROME_BIN` for a local Chromium executable. Run `node --test tools/portal/test_mock.mjs` for the HTTP tests. With Playwright and Chromium available, run `node tools/portal/browser.test.cjs` for paired desktop and mobile checks in Polish and English. `NODE_PATH` may point to a separate Playwright installation. Set `PORTAL_SHOTS` to an output folder to save screenshots and optionally set `PORTAL_TEST_APP=apps/calculator` to start the live app simulator.

By default the Chromium tests intercept GitHub requests and serve the index and packages from the checkout. Set `PORTAL_PUBLIC=1` for a live public index and QR package download in the Polish USB test. Uploads still go only to the loopback mock. Set `PORTAL_USB_SHOTS` to a folder for USB confirmation and transfer screenshots.
