# Portal

The Portal shows the memory card of the device in a browser, as files, notes and drawings, and changes its settings. It runs over a USB data cable to one computer, or over Wi-Fi to the devices in your network. The `sumi` command does part of the same from a terminal.

It has run over a real cable on a Mac and on Debian Linux, not on Windows yet. The Portal over Wi-Fi has run in a home network from a Mac. [The native Portal](../targets/s3/net/README.md) has the protocol, the limits and the steps.

## Turning it on

1. On the Cardputer open **Settings → Portal → USB Portal**. The serial port gives way to USB Ethernet, so close serial tools first.
2. On the computer open `http://192.168.77.1`, or the local name on the screen. The computer needs a driver for USB CDC-NCM. Enter the six digits from the Cardputer.
3. **G0** leaves the Portal running while you use the Cardputer. The same row shows its page and the code again.
4. **Esc** on that page ends every session and gives the serial port back.

While the Portal runs, small apps open as always. Large apps, music, the USB drive, the USB keyboard and updates from the card have to wait until you end it. While an app is open, the page cannot install or remove apps or change accounts.

The link is plain HTTP on a private network of two addresses, without a gateway or DNS. It does not share the computer's internet connection. Use a trusted computer.

## Over Wi-Fi

1. Join a network with a password under **Settings → Wi-Fi**.
2. Open **Settings → Portal → Wi-Fi Portal** and press `Enter`.
3. In the same network open the address on the screen, or read the QR code with a phone. Enter the six digits.

The switch is off after every start. A sign beside the Wi-Fi icon shows that the Portal runs. It ends when you turn it off, when Wi-Fi goes, after ten minutes without use and after ten wrong codes. It does not start in a network without a password. Only one Portal runs, by cable or over Wi-Fi.

The connection is not encrypted, so others in the network could read it. They could also take over your session and change or delete files and settings until the Portal ends. These need the cable, and the page says so: adding a network, passwords and keys of app accounts, and the files in `/passwords`.

## Windows that apps bring

An app can bring a window of its own for the Portal. Docker, FTP, GitHub, Mail, Nami, News and SSH do. **The Portal of the device serves no app windows yet.** The [mock](#for-developers) on your computer does.

**The file.** An app's window is one file next to its package, `<id>.portal`. It holds the window's page, scripts, styles, icon and `portal.json`, each one gzipped, in at most 64 KiB. The package stays byte for byte the same. [Write a window](#write-a-window) says how an app makes one. A device that serves windows takes only a window whose size and SHA-256 a `portal` line of the [signed list of official apps](versioning.md#the-list-of-official-apps) names.

**What a window may do.** It runs in a frame with its own sandbox. It can only send messages to the Portal, and the Portal checks each one against the app's `portal.json`. A window may call its own app's service, ask for the app's account form and say that it holds unsaved text. It never reaches Files, Notes, settings, pairing, the Store, another app or another app's account, and it never sees a stored password or token.

**Moving files.** FTP's window may also ask about files, and only about `/ftp` on the card. It cannot choose a file there or learn a name:

- For a download the Portal shows the file's name and size, the server and the folder, and asks each time.
- For an upload the Portal lists the files in `/ftp`. You pick up to 16, then confirm them all by name and size. They go one after another and stop at the first error.
- After two refusals in a row the window cannot ask again until you close and reopen it.
- A name that is already in `/ftp`, a file over 16 MB and any upload that the account does not allow are refused.

### Write a window

You need a page, an icon and a `portal` key in the app's `app.json`. The build turns them into `<id>.portal`.

> The services that a window calls belong to the seven system apps: Mail, GitHub, Nami, News, Docker, FTP and SSH. An app from elsewhere can show a window, but its service calls fail with code `-4` for now.

**1. Declare it.** Add the key to `apps/<id>/app.json`:

```json
"portal": {
  "service": ["hosts", "list", "cover", "remove"],
  "binary": ["cover"],
  "account": "host port? token? remove!",
  "help": {"en": "Enter the server's address.", "pl": "Podaj adres serwera."},
  "examples": {"port": "8080"},
  "window": [896, 556]
}
```

| Key | What it says |
|---|---|
| `service` | The calls the window may make to its app's service, up to 16 names of 1 to 15 letters `a-z`. `settings`, `save`, `poll`, `cancel`, `get` and `put` belong to the Portal and are refused |
| `binary` | Which of those answer in bytes instead of text, such as a picture |
| `account` | The fields of the account form, up to 8. `?` marks an optional field, `!` a yes/no field, `*` a secret. `password` and `token` are always secret. None is named `name`, `keep` or `stored`. Without this key there is no account |
| `help` | The hint above the form by language, at most 240 bytes each |
| `examples` | A sample for an empty field, at most 64 bytes each |
| `window` | First width and height, from 320 × 240 to 1600 × 1200. The default is 896 × 556 |
| `folder` | Only `/ftp`, and only for the app `ftp` |

An unknown key or a wrong value stops the build. The Portal checks the same rules again and does not list a window that breaks them.

**2. Write the page.** Put `index.html` and `icon.svg` in `apps/<id>/portal/`, next to your scripts and styles:

```html
<!doctype html>
<html lang="en">
<meta charset="utf-8">
<title>Hello</title>
<link rel="stylesheet" href="style.css">
<body>
<ul id="list"></ul>
<script src="sumi.js"></script>
<script src="app.js"></script>
</body>
</html>
```

```js
// app.js
(async () => {
  const { language } = await sumi.ready()
  document.documentElement.lang = language
  const text = await sumi.service('list', '0')
  for (const row of text.split('\n').filter(Boolean)) {
    const item = document.createElement('li')
    item.textContent = row.split('\t')[0]
    document.getElementById('list').append(item)
  }
})()
```

The build adds [`sumi.js`](../sdk/portal/sumi.js). Leave it out of your folder. Build elements with `textContent`, never with `innerHTML`: names from a server are not yours to trust.

**3. Talk to the Portal.** Everything goes through `window.sumi`:

| Call | What it does |
|---|---|
| `await sumi.ready()` | Gives `{ id, version, language }`. The language is `en`, `pl` or `ru`. Fall back to English for one that you do not have |
| `await sumi.service(call, argument)` | Makes a declared call. The argument is text, at most 6000 bytes. The answer is text, or a `Uint8Array` for a call in `binary` |
| `await sumi.confirm(question, { ok, cancel })` | Asks inside your window. True for yes, false for the other button and Esc. Both labels are optional |
| `sumi.unsaved(true)` | The Portal asks before it closes the window or opens the account form. Send `false` once the text is saved |
| `sumi.account()` | Opens the Portal's form for the app's account in place of your page. Your page loads again when the person is done |

`sumi.confirm` stops a hasty click and is not a permission. What an account allows, such as sending mail or stopping containers, is a yes/no field of the form and is checked by the device. The page never gets the values of the form.

Service calls run one at a time and wait for each other in `sumi.js`. A failed call rejects with an `Error` that has a `word`:

| `word` | Meaning |
|---|---|
| `denied` | The call is not declared, or the message is malformed |
| `too-large` | The argument or a binary answer is over the limit |
| `busy` | Another call or a question is still open |
| `closed` | The window closed while the call ran |
| `failed` | The device could not do it. `code` says why: `-2` no complete account, `-3` no network, `-4` not allowed, `-5` the request failed, `-6` too much data, `-7` busy, `-8` the data changed |
| `blocked` | FTP's window only: two questions about files were declined in a row |

**4. Use the shared parts, if you like.** [`ui.js`](../sdk/portal/ui.js) and [`ui.css`](../sdk/portal/ui.css) give the bar with the profile menu, one task at a time, errors in every language of the system, and a list with search and a reader. The build adds them when `index.html` names them. [`apps/news/portal`](../apps/news/portal) is the shortest example and [`apps/docker/portal`](../apps/docker/portal) has questions before its controls.

**What the sandbox forbids.** Each file is sent with a policy that holds even when the file is opened on its own:

- no network: no `fetch`, WebSocket, outside image, font or script. Pictures come from your folder, from `data:` addresses or from drawing on a canvas
- no cookies, `localStorage` or other storage, and no view of the Portal's page
- no inline scripts, `onclick` attributes, `<style>` elements or `style` attributes in the HTML. Setting `element.style.width` from a script works
- no form submission. Use a button and check the fields with `form.reportValidity()`, or `ui.form`
- no `alert`, `confirm` or `prompt`, no new windows and no downloads
- no other page: if the window goes elsewhere, the Portal stops answering it and shows an error

**Limits.** The whole file has at most 64 KiB and 16 files, each one gzipped. That includes `portal.json`, `sumi.js` and the shared parts. Names have `a-z`, `0-9`, `_` and `-`, up to 18 characters before `.html`, `.js`, `.css`, `.svg`, `.json` or `.png`. A binary answer has at most 32 KiB. A window cannot take the id of a Portal window or a system service.

**5. Try it on your computer.** The mock stands in for the device. It needs Node.js and Python 3, and a C compiler to run the app on the simulated screen. Save the answers your service would give as `build/answers.json`:

```json
{"hello": {"list": "First\nSecond\n"}}
```

Then make the window and start the mock:

```sh
mkdir -p build/portal/card/apps
python3 tools/apps/portal.py apps/hello build/portal/card/apps/hello.portal
node tools/portal/mock.mjs --app apps/hello --lang en --answers build/answers.json
```

Open the printed address, type the printed code and choose **Applications → Web desktop**. `--app` makes the app count as installed. A window on the card shows only then. `--answers` gives the text your service would return, by app and call. A call that is not in the file fails with code `-4`. Docker, FTP, GitHub, Mail, Nami, News and SSH have sample answers of their own, and the accounts you save for them last until the mock stops. After a change, make the `.portal` file again and reload the page. `python3 tools/apps/portal.py --show <file>` lists what is inside.

**6. Make the package.** `python3 tools/apps/build.py apps/hello` makes the package and `hello.portal` in `build/apps/`. The files in `portal/` are part of the app's sources, so a change to them needs a higher `version`.

## In the browser

The desktop has **Files**, **Notes**, **Paint**, **Terminal**, **Store**, **Settings** and windows of single apps, and the [live screen](#live-screen) of the Cardputer. Opening an app on the device from **Applications** is not available. Start it in the live screen with the keyboard.

Open **Widgets** from the **View** menu or by right-clicking the desktop. Choose which of the clock, latest note and latest drawing to display. The browser remembers these choices for this address.

- **Files** lets you browse the card, preview or download files, upload, create folders, rename and delete items. The system protects folders such as `/sumios` from changes.
- **Notes**: the text files in `/notes`, the same ones the Notes app opens.
- **Paint**: drawings in `/drawings`, 240 × 135 in the device's 16 colours, saved in the same format as the Paint app.
- **Terminal** runs the SumiOS shell against the same card as Files. It has read-only access. Click the path in the toolbar to open that folder in Files. Type `help` for commands, Tab for completion or Ctrl+C to cancel. **History** puts a previous command back at the prompt for editing. Reading a file transfers it to the browser, even for `head` and `tail`. Closing the window clears command history.

The windows of single apps open from **Applications**, the first button of the dock. Music and Calendar stay in the dock, the others have an icon there while they are open. They work on the files of the app of the same name, which need not be installed:

- **Calendar** shows a month, the chosen day and what comes next from the `.ics` files in `/calendar`. You add, change and delete events in `calendar.ics`, as on the device. The other files are only shown. A change replaces the lines of what you changed and leaves the rest of the file as another program wrote it. When a repeat rule or moved days would stop agreeing with a new date, the date cannot be changed.
- **Flashcards** edits the decks in `/flashcards`. A deck is a `.tsv` file with a question, a tab and an answer on every line. Tab goes to the answer and Enter to the next card, and you can paste rows from a spreadsheet. The window shows how much of the app's limits a deck takes, which are 256 cards and 30 KB, and does not save a deck that the app would refuse.
- **Reader** is the shelf of `/books`, with the books read lately first. Covers, titles and progress come from what the app keeps in `/books/.reader`. For a book the app has not opened yet they come from the book itself, if it is an EPUB of up to 2 MB. Drop EPUB and TXT files on the window to add them. The window says when the app could not open a file and asks before it sends one. A deleted book leaves its place in `/books/.reader`, so it opens there again when you put it back.
- **Radio** edits the stations of `/radio/stations.m3u`: add, rename, delete, and drag them into the order of the dial (**Alt+Up**, **Alt+Down**). It keeps the lines of other programs as they are and marks the stations past the limit of the Radio app. It does not play them.
- **Music** shows the albums in `/music` with their sleeves, and titles, artists and lengths read from the start of each MP3. You can create an album, drop MP3 files on it, delete, download and listen in the browser. Drag the bar to move within a track. Tracks past the limits of the Music app are dimmed.
- **Sushi** sends one text to the Sushi app, up to 8,192 bytes. Paste it, type it or drop a text file on the window, and choose **Send to Sushi**. Then open Sushi on the Cardputer and choose **From a computer**. The window says when the app has the text, asks before it replaces one that still waits, and empties the field once it is sent. The browser keeps none of it. Over Wi-Fi it warns you not to send passwords, since the connection is not encrypted.
- **Recorder** groups the recordings in `/recordings` by day, with the numbers the Recorder app gives them and their lengths. You can listen, move within a recording, download and delete. Recording itself happens on the Cardputer.

Right-click the desktop, a widget, a dock icon, a window title bar, a note in the list or an item in Files for actions. In Files, right-click a folder and choose **Open in Terminal** to start there. Shift+F10 opens the menu for a focused item. Use the arrow keys to navigate, Enter to select or Esc to dismiss.

### Using the desktop

**The top bar** starts with **SumiOS**, for Applications, Settings, the shortcuts and disconnecting. Then come the name of the active app and its menus, with the shortcut beside each command. **Cardputer** opens the device's settings. With a menu open, move the pointer between the titles or press the left and right arrow keys. You can also hold the mouse button on a title and release over a command.

On the right are the workspaces, the switch for tiles, the battery and connection, the search and the clock. Click the battery for the brightness and the volume of the Cardputer, the dark mode and full screen. Click the clock for the month and your next three events.

**Search** opens with **Alt+Space** or **Ctrl+K**. It finds apps, notes and their text, drawings, books, decks and albums. Choose with the arrow keys and press Enter. When your system keeps Alt+Space for itself, as Windows and KDE do, use Ctrl+K.

**Tiles.** Windows share the space without overlapping. The first one fills it and each new one takes half of the active one. When a tile would become too small, the window opens as a tab instead.

- Drag a window by its top row to the side of another to put it there, or to the middle to join them as tabs. Press Esc during a drag to cancel.
- Drag the space between two windows to resize both. Double-click it to make them equal.
- **Alt+Shift** with an arrow key goes to the next window in that direction. Add **Ctrl** to swap the two.
- Double-click the top row of a window to give it the whole space, and again to put it back.
- **Take out of the tiles** in the **Window** menu lets one window lie above the others. **Alt+Y** turns the tiles off for all of them. Then you move and resize windows freely, and the edges of the screen take a half, a corner or everything.

**Workspaces.** Each number in the top bar is a desktop of its own, and **+** opens an empty one. **Alt+[** and **Alt+]** go to the previous and the next. Add **Shift** to take the active window along. **Alt+O** or a click on the current number shows all windows and workspaces at once, where you can drag a window to another workspace.

**Alt+0** clears the desktop, down to the wallpaper with your widgets, and brings the windows back. With the tiles off a click on the wallpaper does the same.

**The dock.** The black tile is the Cardputer. Click an active app to minimize it and click again to bring it back. Hold an icon to open its menu. Drag icons with the mouse or focus one and press **Shift+Left** or **Shift+Right** to reorder. The browser remembers the order locally. Shortcuts stay with their apps. Right-click any icon and choose **Restore dock layout** to undo a rearrangement.

**Appearance.** **Settings → Appearance** has the dark and the light mode, the accent colour, the wallpapers and a dock that hides itself. **From the wallpaper** takes the accent from the picture. Your drawings from Paint can be the wallpaper too. The browser keeps these choices for this address, and the Cardputer keeps its own look. Terminal and the windows that apps bring stay dark.

On a phone one window has the whole screen, without tiles and workspaces. The desktop skips its animations there and when the system's reduced motion preference is on.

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

Press **?** outside a text field, **Ctrl+/** or **⌘+/** to open the searchable shortcut guide for the current app. The **SumiOS** menu also opens it. **Esc** closes the guide. On a Mac, **⌥** means Option (Alt) and **⌘** means Command.

Open **Settings → Shortcuts** or click the pencil in the guide. Search by action or key, click the combination you want to change, press the new keys and choose **Save**. If the combination is taken, the editor shows which action uses it. Separate apps can use the same combination. You can disable one shortcut, return it to its default or use **Restore defaults** for all apps.

The browser saves changes locally for this Portal address. The guide, tooltips and menus update immediately. Text fields keep normal typing and editing keys. Standard controls such as Tab, Enter and Esc and the double Esc to release the Cardputer keyboard stay fixed.

The default shortcuts include the following.

- **Alt+Space**, **Ctrl+K** or **⌘+K** opens the search. In Terminal, Ctrl+K cuts text after the cursor.
- **Alt+1** opens Applications. **Alt+3** to **Alt+8** open Files, Notes, Paint, Store, Settings and Terminal, and **Alt+2** the live screen.
- **Ctrl+Alt+Left** and **Ctrl+Alt+Right** put the current window in one half of the screen when there is enough room. On Mac, use Control and Option with the arrow keys.
- **Alt+Y** turns the tiles on or off, and **Alt+O** shows all windows. [Using the desktop](#using-the-desktop) has the keys for tiles and workspaces.
- **Alt+0** hides or restores visible windows. **Alt+M** minimizes the current window, **Alt+Enter** toggles its size and **Alt+W** closes it. Use **Alt+G** for Widgets and **Alt+Shift+F** for full screen.
- Use **Ctrl+F** to search Files, Notes, Settings or Store, **Ctrl+Enter** to create a folder, note or drawing and **Ctrl+S** to save. On Mac these also work with Command. In Files, focus a row with the arrow keys, then use **F2** to rename, **Delete** to request deletion or **Alt+T** to open the folder in Terminal.
- Browser and system shortcuts may take priority.

### Live screen

Click the black tile in the dock or press **Alt+2** to see the screen of the Cardputer as it changes. **Control with keyboard** sends your keys to it. Press **Esc** twice to stop. **Controls** has the arrows, Enter and Esc for a mouse, and **Screenshot** saves a PNG.

- Codes and passwords stay on the Cardputer. While one is on its screen, the window shows a note in its place and sends no keys. This is also so right after you pair a browser, as the code is still there: press `G0` on the Cardputer to go home.
- One window at a time can watch.
- Over Wi-Fi you see the picture and cannot send keys, because others in the network could send them too. Use the cable for that.

### Store

**Store** shows the public catalogue and what is installed. **Discover** has the featured apps, the emulators and what the latest release brought. The categories are those of the Store on the Cardputer, **All** lists every app and **Installed** what the Cardputer has. Search finds an app by its name, its ID, a word of its description or its category. An app's page has pictures of its screens and says who made it, or **Official** for the project's own. For an app that is only on the Cardputer it says neither.

The computer needs the internet for it, the Cardputer does not: the browser downloads the package and sends it over the cable. **Install** and **Update** begin at once, and more apps wait for their turn. Keep the window open meanwhile. With a card in, the app is saved in `/apps` and copied to flash. Without one it goes straight to flash. If you stop it or pull the cable, the version you had stays.

**Updates** lists the apps with a newer version. **Update all** installs them one after another. If one fails, the others go on, and its row says why and offers to try again. When an app lacks space, the row leads to the installed apps, the largest first.

Without the internet the window shows what is installed, and you can still remove apps.

The Cardputer installs only what its [signed list](versioning.md#the-list-of-official-apps) names, whatever the browser sends.

It removes an app together with its account. To add or update one from a `.app` file on the card, choose **Install…** in the menu of the file in Files. Only official packages are added. Apps open only with the keys of the Cardputer.

### Settings and accounts

When you open the page it offers the Cardputer the computer's time. The Cardputer takes it if its clock is not set, or if it is wrong by more than two seconds and **Set automatically** in its Settings is on. The time zone stays that of the city on the Cardputer.

**Settings** has the brightness, the volume, when the screen turns off, the time zone and the language. With the home screen it also has the clock's look and format, the always-on clock and the icons.

**Settings → Connections** lists the saved Wi-Fi networks, up to eight. Add one with its name and password, or type a new password for a name that is there. **Forget** removes it. The page never shows a saved password.

**Settings → App accounts** holds the accounts of Mail, Nami, News, GitHub, Docker, FTP and SSH and of apps that [declare their hosts](reference/app-json.md#network). A profile keeps its password while you change its name. After you change the server or the login, type the password again. Saved passwords and keys are never sent back to the browser. The Cardputer has the same accounts under **Settings → App accounts**, and `Fn` + `A` opens the one of the app you are in.

SSH logs in with a password or with an Ed25519 key. **Create key** makes one on the Cardputer, and **Choose file** brings a private key of OpenSSH without a password. RSA and ECDSA keys do not work. Then add the line that the form shows to `~/.ssh/authorized_keys` on the server. **Copy** takes it as it is:

```text
ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI… cardputer
```

On the Cardputer, the row **SSH key** of the account makes a key and shows the same line. The private half stays on the card and is never shown or sent. Each server has its own key. It stays when the server gets a new address or port, as the fingerprint says that it is the same one, and it stays when only the fingerprint changes. When you change both at once, it is another server and needs a new key. With a key the password is not needed, and it is never sent instead. Removing the profile or the app removes the key from the card, but not the line from the server.

Docker needs three PEM files: the CA certificate, the client certificate and the client key without a password, each at most 3071 bytes. Choose them in the account of Docker and the Portal saves them on the card. **Remove profile** takes a profile away together with its files.

You can also edit the [sample profiles](../examples/accounts/) and copy the ones you need to `/accounts` on the card. Passwords, tokens and keys on the microSD are readable to anyone with the card. Pair only trusted clients.

Files and Terminal neither show nor change `/accounts`, `/vpn`, `/chat.txt` or `/link.txt`.

## From a terminal

```sh
python3 tools/sumi/sumi.py pair 192.168.77.1    # asks for the code
python3 tools/sumi/sumi.py ls /
```

The device's Portal answers `pair`, `status`, `ls`, `get`, `put` to a new name and `logout`. It needs only Python 3.9. [tools/sumi/README.md](../tools/sumi/README.md) has the commands.

## For developers

The rules both sides follow are in the Portal's code: the shared parts in [`components/portal/src`](../components/portal/src) with tests on the computer, the device's server in [`targets/s3/net`](../targets/s3/net/README.md) and the web pages in [`components/portal/web`](../components/portal/web).

To work on the web pages without a device:

```sh
node tools/portal/mock.mjs --app apps/snake
```

It prints an address and a code: open the address and type the code. `--code 123456` makes every code the same. A few accounts of apps and networks are there at the start, unless you add `--empty`. The mock has more than the device serves: app windows. Its Store works as on the device and trusts the `sumios.json` of the checkout. It shows the app on a simulated screen and keeps its card in `build/portal/card`. `make test-portal` and `make test-sumi` test the pages' code and the command line against it.

### Updating Terminal

The browser runs the parser, shell and translations from [apps/terminal](../apps/terminal) in a worker. After changing them, run `sh tools/portal/terminal/build.sh` and include the updated `components/portal/web/terminal.wasm`. The script needs Python 3, Clang with a wasm32 target and `wasm-ld` (it also looks in the Rust toolchain). Firmware builds use the bundled module.

### Translating the Portal

The texts are in [components/portal/text](../components/portal/text), one file per language. Every file has the same keys as [en.json](../components/portal/text/en.json), the same named placeholders such as `{version}` and the same number of items in each list. A plural has the forms that the language needs and `other`: `one` and `other` in English, French, German and Spanish, `one`, `few`, `many` and `other` in Polish and Russian. The Store takes its summaries from `shopSummary_`. They apply only while the English summary in the catalogue is the one in `en.json` and the catalogue has no translation of its own. Keep each one within two lines.

`/i18n.js` carries the English texts. The page fetches the others as `/text/<language>.json` before it shows anything, so a browser loads one language and not all of them. If that fails, the page is in English. A new language of the device shows after a reload. The budget in `tools/portal/pack.py` counts what the page starts with, in its largest language. What it fetches with `import()` when a window opens has a budget of its own.

To add a language:

1. Add it to [languages.json](../components/portal/text/languages.json) with its own name and its locale, and write `<language>.json`.
2. Add it at the end of `portal_languages` in [json.c](../components/portal/src/json.c). The device needs it [in its own texts](translating.md) too.
3. Add it to [ui.js](../sdk/portal/ui.js), to the word for Cancel in [sumi.js](../sdk/portal/sumi.js), and to `TEXTS` in `apps/<id>/portal/app.js`. The hints of the account forms are in `portal.help` of each `app.json`.
4. Translate [apps/terminal](../apps/terminal) and [update Terminal](#updating-terminal). The arrow keys in its help are replaced by `build.sh`, which needs the new words for them.

Run `make test-portal` to check the texts and to compare what the firmware and the mock serve.

### Testing against the mock

Run `node --test tools/portal/test_extensions.mjs` for the checks of the bridge and the serving of window files. Run `node tools/portal/services.test.cjs` with Playwright and Chromium for the seven application windows on a simulated device. It also checks that GitHub's window cannot read cookies or storage, fetch from the device or make a call it did not declare. Set `SUMI_SHOTS` for screenshots and optionally `CHROME_BIN` for a local Chromium executable. Run `node --test tools/portal/test_tiles.mjs` for the places of the windows. Run `node --test tools/portal/test_radio.mjs tools/portal/test_sounds.mjs` for the station list, the tags and the recordings, and `node tools/portal/sound.test.cjs [radio|music|recorder]` with Playwright for their windows. Run `node --test tools/portal/test_app_files.mjs` for the files that the windows of single apps write, and `node tools/portal/app-windows.test.cjs [calendar] [flashcards] [reader] [sushi]` with Playwright for those windows. Run `node tools/portal/accounts.test.cjs` for the accounts of apps, Docker's files and the Wi-Fi networks in Settings, in every language and at 1280, 390 and 360 px; `BROWSER=webkit` uses WebKit. Run `node --test tools/portal/test_mock.mjs` for the HTTP tests. With Playwright and Chromium available, run `node tools/portal/browser.test.cjs` for paired desktop and mobile checks in every language. `NODE_PATH` may point to a separate Playwright installation, and `CHROME_BIN` to a Chromium. Set `PORTAL_SHOTS` to an output folder to save screenshots and optionally set `PORTAL_TEST_APP=apps/calculator` to start the live app simulator.

By default the Chromium tests intercept GitHub requests and serve the index and packages from the checkout. Set `PORTAL_PUBLIC=1` for a live public index and Snake package download. Uploads still go only to the loopback mock.
