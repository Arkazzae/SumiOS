# Portal on the native ESP32-S3 build

The experimental `make s3-apps` build can pair with a browser or the
[sumi command line](../../../tools/sumi/README.md) over one USB cable,
or [over Wi-Fi](#over-wi-fi) in a build that has it. Only one of the two runs.
It has its own USB Ethernet, IPv4, TCP and HTTP implementation. Building
it requires no ESP-IDF, FreeRTOS, TinyUSB, lwIP, Node or external page assets.

**The tests have a simulated USB host and a simulated Wi-Fi link only.** The steps below describe
the intended behavior on a Cardputer ADV. Use a test card, a trusted
computer with a CDC-NCM driver and a USB data cable. This link uses
plaintext HTTP. Keep the computer's connection sharing turned off.

## Use it

1. Close serial tools. Open Settings, Portal, USB Portal. The serial port gives way to USB Ethernet.
   The host has 30 seconds to activate the data interface.
2. Open `http://192.168.77.1` on the computer. Alternatively, use the
   local name once it appears on the screen. Enter the six digits on
   the Cardputer. A successful pairing changes the code.
3. The computer shows the [Portal](../../../docs/portal.md)'s desktop.
   **Files**, **Notes**, **Paint** and **Terminal** work on the card:
   folders, upload, download, rename, move, replace and delete. An
   unfinished upload stays out of the folder, and a file that is
   replaced stays whole until the new one is complete.
4. **Settings** has the brightness, the volume, when the screen turns
   off, the time zone and the language. The keys of the Cardputer change
   the same settings. Whoever saves second is told and loads them again.
   The clock's look and format, the always-on clock and the icons come
   from the [shell](../home.c), so they are missing until the
   first setup is done. Bluetooth, the Wi-Fi switch and the look with the weather
   are not shown. A build with Wi-Fi lists the
   [networks the Cardputer knows](#networks) under **Connections**, where you
   can add and forget them.
5. **Settings**, **App accounts** has the
   [accounts of apps](../svc/README.md#accounts-in-the-usb-portal): Mail,
   Nami, News, GitHub, Docker, FTP and SSH, and every app that
   [declares its hosts](../../../docs/reference/app-json.md#network).
   For such an app it says where the app connects, asks for your consent
   where that is needed, takes it back, and says what changed when an
   update asks again. Docker's three files for each profile are chosen there
   too. A saved password or key is never sent back. Without a card
   you can only change this for official apps with fixed servers. An app
   that is only on the card is listed after you opened it once.
6. **Store** shows the public catalogue, if the computer has the internet,
   and what is installed. It installs an app that the device's
   [signed list](#the-store) names and removes one, with its account if it has
   one. It also adds a `.app` file on the card: choose **Install…** in the
   menu of the file in Files.
7. G0 returns home and [the Portal goes on](#beside-the-shell-and-apps).
   Settings, Portal shows its page and the code again.
8. Sign out to end one session. Esc on the Portal's page ends every
   session, clears the working buffers and returns to microSD. The host may assign a different name to the restored serial port.

For a terminal, run these commands from the repository root with the
Portal open and a disposable `example.txt` in the current folder.

```sh
python3 -BS tools/sumi/sumi.py pair 192.168.77.1
python3 -BS tools/sumi/sumi.py status
python3 -BS tools/sumi/sumi.py ls /
python3 -BS tools/sumi/sumi.py put example.txt /example.txt
python3 -BS tools/sumi/sumi.py get /example.txt copy.txt
python3 -BS tools/sumi/sumi.py logout
```

The device keeps sessions in RAM. Pair again on the next visit. The
CLI stores its token in the usual local configuration file. For pinned
app installation, leave the Portal and press U on the microSD screen
to use [serial transfer](../transfer.md).

## Scope

* [The NCM function](../usb/ncm.c) uses the [shared controller](../usb/otg.c),
  one control interface, two data alternates and 16-bit network transfer
  blocks. Its 2048-byte limit and format negotiation follow the
  [USB-IF NCM specification](https://www.usb.org/sites/default/files/NCM11.pdf).
  Interrupt endpoint 0x81 announces link speed and status. Bulk endpoints
  0x02 and 0x82 carry Ethernet. The experimental descriptor retains
  `303a:4000` from the USB Portal prototype. Verify IDs before distribution.
* [The link](link.c) puts the cable on the shared [IPv4 stack](../ip/README.md)
  as a private link. It offers one DHCP lease at `192.168.77.2/30`
  without a gateway or DNS server, and answers local mDNS for
  `sumi.local`. A private link accepts only its own /30 and never routes
  past it. There is no IP forwarding or Internet service. [Wi-Fi](#over-wi-fi)
  has the same listener and names on another link.
* [TCP](../ip/tcp.c) listens on port 80 with [eight connections](#connections)
  of one request each. The [scheduler](../runtime.c) polls USB in every
  turn, whatever is on the screen.
* [HTTP](http.c) sends the desktop from flash, as
  [`pack.py`](../../../tools/portal/pack.py) compresses it for both
  builds, with an ETag for each file. It has hello, pairing, status,
  logout, listings, file GET, PUT and DELETE, new folders, moving and
  renaming, `/api/settings`, [`/api/networks`](#networks), `/api/apps`,
  [the Store](#the-store), and
  `/api/apps?accounts=1` and `/api/service` for the accounts, and
  [the live screen](#the-live-screen). Everything but
  the web files, hello and pairing needs a paired session. App windows
  answer `missing`. The pages may
  reach two addresses outside the cable, the catalogue and its packages.
* `/api/settings` goes through [`preferences.c`](../preferences.c), like
  the keys. A POST names the `version` that the browser has seen, which is
  the settings themselves in one number. The answer leaves out what this
  build has no call for, and the window hides it.
* A GET of a file takes one byte range, `bytes=a-b`, `bytes=a-` or
  `bytes=-n`, so that the browser can move within a track. The answer is
  `206` with `Content-Range` and `Accept-Ranges`, or `416` when none of it
  is in the file. A list of ranges, another unit or an `If-Range` gets the whole
  file, as does a request without a range. Two `Range` headers are refused.
* `POST /api/time?utc=&ms=` offers the computer's clock, which the page does
  once when it opens and the device's is more than a second and a half off.
  [`civil.c`](../civil.c) takes it when the clock is not set, or when it is
  wrong by more than two seconds and the owner has left **Set automatically**
  on. The build's day and the end of 2099 are the limits. The time on the way
  is not added: it is milliseconds, and the clock shows seconds. The answer
  says whether it was `taken`. It proves as little as a time typed in, see
  [what a clock proves](../svc/README.md#what-a-clock-proves).
* Nothing serves or changes `/accounts`, `/vpn`, `/chat.txt` or
  `/link.txt`, and no listing names them. The
  [card layer](../card/README.md) refuses them to everyone but the
  services, under their short names as well.
* Over the cable `/passwords` is listed and its files can be downloaded, so
  that you can keep a copy of the encrypted vault. No
  request changes anything there: no upload, new folder, deletion or move
  in or out. HTTP looks up what the first folder of a path is really
  called, since the folder answers to a short name too.
* The native code shares SumiOS [pairing](../../../components/portal/src/auth.c),
  [request checks](../../../components/portal/src/request.c) and
  [path rules](../../../components/portal/src/path.c). Three wrong codes
  trigger a delay. A failed random source or lost active link ends the
  session.

## Over Wi-Fi

**Settings → Portal → Wi-Fi Portal** turns it on. It is off after every start.
The page then has the code, the address and a QR code of the address, and a
sign in the status bar stays while it runs. The pages, the pairing, the
connections and the memory are those of the cable, so only one Portal runs at a
time and the other row says "Unavailable".

It uses the [services' own IP stack and link](../svc/net.c), not a second one.
The station has one hardware address, one lease and one ARP table. A second
stack on the same frames would answer the connections of the first with a reset.
[`IP_TCP_MAX`](../ip/ip.h) has had room for the Portal's eight connections and
the services' two from the start.

HTTP over the air can be read by whoever is in the network. This is what stands
against that and against other computers there:

| Rule | Where |
|---|---|
| The joined network has to be WPA2 or WPA3. In an open one the Portal does not start, and it ends when the Cardputer moves to one. The row says why. | `closed` in [portal.c](portal.c) |
| Only addresses of the own subnet are heard. A SYN from elsewhere gets no answer. | `near` of the listener in [the stack](../ip/README.md) |
| A request has to name our address or our mDNS name in `Host`. A page from elsewhere that points its own name here (DNS rebinding) gets `421`. | [http.c](http.c) |
| Adding a network, every secret of an account and the list and the files of `/passwords` answer `403 cable`. The page says to use the cable. | `cable`, `typed` and `hidden` in [http.c](http.c) |
| The live screen shows the picture and takes no key. Watching does not count as use. | `message` in [watch.c](watch.c) |
| Three wrong codes delay the next one, as over the cable. The tenth ends the Portal. | `WRONG_CODES` |
| Ten minutes without a request end it. What a timer of the open page asks for has `auto=1` in its query, with every request that follows from it, and does not count. Neither does a request without a session. Whatever has no mark counts, so a timer that lacks it keeps the Portal on and cuts nobody off. | `FORGOTTEN` |
| A connection without a session ends 30 seconds after its request, however its bytes come. So no host keeps the eight places from the owner. The largest file of the page, 24 KB, needs 0.8 KB/s for that. | `moved` in [http.c](http.c) |
| The clock of a browser is taken only while the device has none. Over the cable it also corrects one that is wrong. | `take_time` in [http.c](http.c) |
| It ends when Wi-Fi goes or is turned off, and holds Wi-Fi on until then. | `over_wifi` in [portal.c](portal.c) |

Calls to `/api/service` go by a list of what is allowed: `settings`, `keys`,
`drop`, `access`, `fields`, `withdraw`, `forget`, and `agree` without a typed
line. None carries a secret, in the request or in the answer. Every other
action, of any app and also of a later version, answers `cable` until somebody
adds it to `typed` in [http.c](http.c) and to `PLAIN` in
[service.js](../../../components/portal/web/service.js). With keys made on the
device, `ssh key new` and `ssh tidy` may join the list, as neither carries a
secret. `ssh key` with the text of a private key stays with the cable, so the
list then has to look past the action.

What is left: whoever knows the password of the network and records its frames
can read files on their way and take the cookie of a session. Until the Portal
ends or that session signs out, the cookie does what the browser may do:

* Read, change and delete files on the card. The vault in `/passwords` cannot be
  listed, downloaded or changed, and `/accounts` is not served at all.
* Change the settings and forget a saved network.
* See the screen, except for [private pages](#the-live-screen). No key works there.
* See the servers and names of app accounts, never a stored secret, and remove
  accounts, or give and take back an app's permission to connect to its servers.
* Install, update and [remove apps](#the-store). Only packages that the signed
  list of official apps names, by size and SHA-256, can be installed, so nobody
  brings code of their own. Removing an app takes its account too.

HTTPS would need
[about 18 KB for each connection](../tls/README.md), which is not free beside
an app and a job of the services.

`sumi.local` is announced on this link too, after the same look for a conflict.
With another Cardputer in the network it is `sumi-2.local`, and so on. A new
lease moves the Portal to its address. The browser pairs again there, because
its cookie belongs to the old one.

## Beside the shell and apps

The Portal has [memory of its own](../../../tools/ram/README.md): 59,504 bytes
for the connections and 3,664 for its open files. Neither exists beside a
large app, the player, an update, a serial transfer or the USB drive.

| While the Portal runs | |
|---|---|
| Home, Settings, tools, recording, small apps | Work. An app has its four open files as always. |
| Large apps, music, the USB drive, the USB keyboard | Refused on the device: "First end the Portal: Settings, Portal, Esc". |
| Checking the card for an update, serial transfer | Refused in Settings with the same words. System, C of the small launcher shows the Portal's page. |

| While an app is open | |
|---|---|
| Files, `/api/settings`, the lists, checking a package | Work. A file that the app has open is `busy`. |
| Installing, adding and removing apps, all of `/api/service` | `409 app`. An install that was under way has ended with `failed` and `app`, and the version before it stays. |
| Pairing | Works, for whoever has read the code before. |

The app, its page of permissions and what it may contact all point into
packages in flash, so nothing may move there. Turning the Portal on beside an
open app is refused too. A pulled cable ends the Portal, not the app.

## Connections

A browser decides how many connections it opens and when. These numbers
come from the desktop itself in Chromium and WebKit, over the simulated
cable:

| Measured | |
|---|---:|
| Requests from the address to the paired desktop | 60 |
| With two reloads, which mostly ask whether a file changed | 178 |
| Most connections at once, one request each | 7 |
| The same with keep-alive in Chromium: six for the page and six for requests without a cookie | 12 |
| Longest request head | 763 bytes |

And this is what a browser does when it is refused one:

* A SYN with no answer is sent again after a second. The page waits.
* A new connection that is reset, or closed with no answer, fails its
  request in Chromium. A script that fails leaves the page blank.
* A connection kept open and closed by the device just as a POST leaves
  fails that POST.
* An answer cut in the middle leaves the page blank.

So every request gets a connection of its own and an answer, if only a
late one. Eight connections are the browser's six and two that are still
closing. A connection gives its place back as soon as the computer has
acknowledged the end of the answer. The browser may close it later, and
then [TCP](../ip/README.md) answers from what it remembers of it. A new
connection costs one more round trip, which on a cable is a few turns of
the scheduler, and nobody has to guess which idle connection is about to
be used.

The memory is 59,504 bytes, and a request that needs 14 KB
cannot have eight of those. Each connection has only what a small answer
needs. The rest is one room that they take turns with:

| Bytes | |
|---|---:|
| Eight connections of 4,844 | 38,752 |
| of that: receive buffer, one segment | 1,460 |
| of that: send buffer, two segments | 2,920 |
| of that: the request and its path | 336 |
| of that: TCP | 124 |
| The room, one for all | 14,112 |
| USB network function | 4,176 |
| A package on its way | 264 |
| IP, DHCP, mDNS, pairing and the rest | 2,200 |
| All together | 59,504 |

* The head of a request is read in its own send buffer, up to 2,919 bytes,
  as nothing is sent before it is complete. A body up to 1,384 bytes is
  answered from there. Two segments let an answer go on without
  waiting for a delayed acknowledgment.
* Files go from the card to the send buffer and from the receive buffer to
  the card. Web files are copied from flash. Neither needs the room.
* Listings and accounts need the room. It is wiped each time it is given
  back. Three connections may have a file open, or two and a package on its
  way, and the fourth of the Portal's places is for work that ends at once. Who finds the room
  or the files taken waits with the body unread, and gets `503 busy`
  after 20 seconds.
* A listing reads 16 entries in a turn. What does not fit in the room
  comes with the next request: `next` in the answer is the place in the
  folder where it goes on, and `after` in the request takes it back.
  Files that come or go in between do not move it.

| Limit | Seconds |
|---|---:|
| The whole head of a request | 10 |
| The first byte, while all eight are taken | 3 |
| The room, however slowly bytes come | 10 |
| Waiting for the room or for a file | 20 |
| No byte moving, also after the answer | 30 |
| The next piece of a package | 30 |

A browser opens connections in advance. One that is never used ends with
a FIN, which is sent until it arrives, so that no request goes into it. A
request that is refused before its body has come gets its answer first, and
the body is dropped as it comes. A connection that has to be cut waits
for the cable to be free: it takes one frame at a time, and a lost reset
would leave the browser waiting for ever.

[`internal.h`](internal.h) keeps this in two layers. [`link.c`](link.c) has
the connections. `http_input` and `http_output` only see bytes, so
something like TLS can go between them.

## The Store

The Cardputer has no network here, the computer has. The browser reads the
public catalogue from GitHub, downloads the package that you chose and sends
it over the cable. The device gets the version, size and SHA-256 from the
[signed list in flash](../update/README.md#the-list-of-official-packages)
for its channel.
The Portal and the on-device Store use the same branch and package checks.

| Request | |
|---|---|
| `GET /api/apps?offset=0` | The launcher's list, five apps at a time, with `next`. |
| `POST /api/apps` | `409 portal`: apps open only with the device's keys. |
| `POST /api/store?list=1` on dev | The signed dev list followed by its 66-byte signature. The device verifies both before replacing an older list. |
| `POST /api/store`, `select <id>` | What is there of the app, whether it has an account, whether files of yours stay, and a token. If the list names a newer version, also that one, with `size`, `sha256` and its `file` in the repository. |
| `install <id> <token>` | Begins with that offer. |
| `PUT /api/store/package?id=&token=&offset=` | The next piece of it, up to 2,048 bytes. The answer has the `next` offset. |
| `stop <token>` | Ends the install. |
| `GET /api/store` | How the install goes: `downloading` with `done` and `total`, `done`, or `failed` and `why`. |
| `remove <id> <token>` | Takes the app away. |
| `POST /api/store?path=/snake.app` | Checks the file and says what it is: `new`, `update`, `installed` or `too_new`. |
| The same with `&token=` | Adds it to flash. |

The answer to a POST or a PUT comes when the work is over. The token stands
for the packages that were shown and for where the new one goes. If they
changed since, the answer is `409 conflict` and nothing happens.

* **Installing** writes to a file on the card that has no name yet. After the
  last byte the SHA-256 has to be the one that was offered. Then the file
  becomes `/apps/sumi-<id>-<checksum>.app`, the Store's file of the version
  before it goes, and the app is copied to flash. If flash has no room, that
  happens when you open it. Without a card the bytes go to free pages of flash.
  There every page stays without its first word until the end, so not even a
  part that looks like an app is taken for one.
* **The version before stays** until the new one is whole. A stop, 30 seconds
  without a piece, a logout, a card pulled out, a full card, the cable and an
  app that is opened end the install. A piece with another offset, token, app or session changes
  nothing. While a package comes, `503 busy` refuses every other install,
  addition and removal, as they write to the same free pages.
* **The list** can come from the [card](../card/README.md#apps) or the Wi-Fi
  Store. On dev the browser also fetches the list and signature from GitHub
  and sends them to the paired device on refresh. The device reports the number
  of available SDK slots as `services`. The browser can restrict a command to
  `?version=<version>` to select the compatible version in the signed list.
  The device checks the actual package header before installing it.
* **Removing** takes the account first, then the file in `/apps`, then the
  copy in flash. A power cut in between leaves an app that can be removed
  again, never an account without its app. If you took back its permission
  to connect, that is forgotten last. A file goes only if
  it has the name and the content that the Store gave it.
* **Without the card** an app stays if its file is there, or if it can have
  files in `/accounts`, and the answer is `no_card`. An app with fixed
  servers counts too, as an older version of it may have had an account.
* **Certificates and keys for Docker** in `/accounts` stay, whether they came
  through Settings or you copied them there. The question before the removal says so if there are any.
* **Adding** a file from the card reads a sector of it, writes it and reads it back in each
  step, so a step waits for an erase and 16 pages of flash. Only official
  packages are added. The consent and the account stay as they are: when an
  app that needs your consent connects elsewhere after an update, the
  [device asks](../svc/README.md#https-for-apps) before it runs, and
  Settings shows the change. The Portal never agrees for the owner.
* What an install or a removal does is in [`install.c`](../card/install.c), which
  the Store on the device uses too. Here are its requests, tokens and answers.
* The work is in the room, 14,112 bytes. [`shop.c`](shop.c) keeps 264 bytes
  between two requests, for a package that is on its way.

## Networks

[`networks.c`](networks.c) has the list of the [Wi-Fi
manager](../wifi/README.md). `/api/settings` says
`networks` where a build has Wi-Fi, and elsewhere the answer is `missing`.

| Request | |
|---|---|
| `GET /api/networks` | `max` and `networks`, each with `id`, `name` and `locked`. The one connected last is first, and those added here wait at the end. |
| `POST /api/networks` | `{"name", "password"}`. A new one goes to the end. One that is there gets the password and keeps its place. An open network has no password. |
| `DELETE /api/networks?id=` | Forgets it, and leaves it if it is the one in use. |

The `id` is the bytes of the name in hexadecimal, as a name need not be text.
A name has 1 to 32 bytes and a password 8 to 63, else the answer is `400
network`. A ninth is `409 full`. When flash does not take the change,
the list stays as it was. No answer has a password. None of this turns the radio on by itself. After the first
network the clock may, as after the setup on the device.

## Pace

The keyboard, the sound and the Wi-Fi share one loop with the Portal, so
a step is small. It moves the bytes of one connection, at most 1,460 in
and 2,920 out, and the next step begins with the next connection. While
packets move, [`s3_portal_wait`](portal.c) asks for the next step at once.
After 4 ms of that, or 2 ms without a packet, the next one is due in a
millisecond and the others get their turn.

A step that moves bytes reads at most 9 sectors. The way to the first byte
of a range is as short: it goes through at most 8 sectors of the FAT in a
step, and the others get theirs in between. An upload to a card
with clusters of 512 bytes takes at most 25 sector operations. Three kinds
of steps take longer. A write that needs a cluster looks for a free one
where the card says, and reads a sector for each 128 clusters in use that
it passes there. Those are many when the card has no such place or is
almost full. Work on names reads whole folders: the end of an upload
into a folder of 260 long names reads about 590 sectors. And adding an app
erases and writes a sector of flash in each step.

In the emulator, with a wire that takes 52 microseconds for a packet of
64 bytes, a file of 33,692 bytes takes 99 to 143 ms. That is 235 to 340
KB/s. With one packet in each millisecond it took 750 ms, 44 KB/s. The
rate on a real cable has not been measured.

## Limits

* One request for each connection and no HEAD.
* A long folder comes in pieces and in the order of the card. The web
  page puts them together and sorts them.
* When the card does not say how much of it is free, `free` and `total`
  are 0 until it has been counted, a little in every idle turn.
* An upload has no `.portal-*.part` file. Its clusters have no name until
  the whole file is there, so a power cut or a card pulled out leaves
  lost clusters and no file.
* A replaced file changes in one write to its folder.
* `/passwords` can only be read.
* The Store offers the newest version that the list names, also one for a
  newer system. The list does not say that, so its first piece is refused.
* An app that went to the card while flash was full is in `/api/apps` after
  the launcher has looked at the card again.
* The accounts of all apps are in Settings.
* Sessions end with the Portal, and the cookie with the browser.

## The live screen

`GET /api/screen` becomes a WebSocket for one browser, in [`watch.c`](watch.c).
It sends the picture of the device and takes keys. The messages are those of
[`screen.c`](../../../components/portal/src/screen.c).

* It keeps one of the eight connections for as long as it is open. The desktop
  needs six, so there is one viewer. The next one is told so with `1013`.
* A picture is 64,800 bytes and the Portal has no room for it. So
  [`mirror.c`](../mirror.c) composes it again between two pictures of the
  device, eight columns at a time, in the [strips](../display.md) that are free
  then. A checksum for each group says whether the browser has it already. Only
  groups that changed go out, at most 15 times a second.
* A text message says what is on the screen: `{"screen":"on"}`, `"private"` or
  `"off"`. `private` stands for every page that the [screenshot](../shot.h)
  leaves out as well, such as the code of the Portal, a PIN or the password of a
  network. No picture and no key goes through meanwhile, so whoever watches can
  not pair another browser. A key does not answer the question whether an app
  from elsewhere may run either.
* Keys wait in a queue of eight, and the runtime takes them like those of the
  keyboard. It keeps which of them are down. When the browser goes away, they
  are released.
* The connection pings every 10 seconds. One without an answer ends like any
  other.

## Tests

`make test-s3-host` exercises [USB negotiation and framing](../tests/test_ncm.c).
The [stack's own tests](../ip/README.md#tests) run there too.
A [local peer](../tests/test_net.py) sends Ethernet through the simulated
controller and verifies checksums, pairing, refusal of other peers, other
hosts and invalid requests,
retransmission, many connections at once, every limit above, files and
folders, settings, accounts, a card pulled out and CLI transfers on a FAT32
fixture. The Store works on an image of flash there: what it takes away and
leaves, every file it refuses, an update that connects elsewhere, a full
flash, and a browser, card or cable that goes while an app is written. An
install is stopped in five ways at six places, on a card and without one,
and gets wrong bytes, pieces and tokens. It also counts the sectors and the steps of a download.
[`test_files.c`](../tests/test_files.c) cuts the power at each write of a
replacement, a rename, a deletion and a new folder.
The tests never connect to the host's network or a physical card.

`OverWifi` in the same file has a simulated access point: the link, its lease,
its security and its end. Each rule of [the table](#over-wi-fi) has a test
there that fails without the check.

Five browser tests use the same bridge. They need Playwright and are run
by hand, like the browser tests of the full Portal:

* [`desktop.test.cjs`](../tests/desktop.test.cjs) pairs, loads the desktop
  three times and uses Files as a person would, in every language: a
  file there and back, replaced, renamed and refused, a folder in pieces,
  the card pulled out during an upload. In the live screen it moves a square
  with the arrows and meets a private page, a dark screen and another viewer.
  It fails when one connection was
  not answered at once or one request failed. `BROWSER=webkit` runs it in
  WebKit. Firefox has not been tried.
* [`settings.test.cjs`](../tests/settings.test.cjs) opens Settings at 360
  and 1280 pixels in every language: what is shown and saved, a change on
  the device meanwhile, networks up to the last place and with names that are
  no text, flash that takes nothing, consent, saved secrets, a changed app,
  forgetting, a service's profiles, Docker's files, and that nothing is cut off.
* [`store.test.cjs`](../tests/store.test.cjs) removes and adds apps at the
  same widths, from the menu of the file in Files on, with refused files, an
  account that goes and one that has to stay. Then it installs from a
  catalogue of its own and stops one install in the middle.
* [`windows.test.cjs`](../tests/windows.test.cjs) opens Calendar, Flashcards,
  Reader, Radio, Music and Recorder in every language: folders that are not
  there yet, the longest names, a file that the device changed meanwhile,
  what the Reader keeps, and a song and a recording that play from the middle.
* [`wifi.test.cjs`](../tests/wifi.test.cjs) opens the Portal of the simulated
  Wi-Fi link at 390 and 1280 pixels in every language: what the page says of the
  link, that no password or key leaves it, and the live screen without keys.

`make test-s3-apps` boots [a separate QEMU disk](../boot/portal_session.c),
opens the Portal through the keyboard, pairs over USB, checks code rotation,
loads a font and exits before the last reply is acknowledged. The live screen
runs there on the real desktop: private beside the code, then whole on the home
screen, and an app opens with keys from the browser. The packager rejects the
test USB controller and deterministic random source in board images.
Physical enumeration, host compatibility, transfer rates and reconnecting
USB Serial/JTAG still require hardware testing. So do the speed, the range and
the power of the Portal over Wi-Fi.
