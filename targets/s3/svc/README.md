# Network services on fibers

"The release" below is the version at the tag `last-esp-idf`, built with
ESP-IDF. The file names of the release are found there. Its services are blocking C code that runs in FreeRTOS tasks.
This folder lets the same code run on the native build. Each service
gets a [fiber](../fiber.h) with its own stack. A blocking network call
parks the fiber. The scheduler resumes it when the connection is ready,
a deadline passes or the fiber is cancelled. The service files compile
unchanged or nearly so.

The [QEMU service test](../../../tests/device/svc_qemu/run.py) links the
whole layer into a native image and runs the release Weather, News,
Nami, Mail, FTP, GitHub and Docker services and the chat service over the
[native IPv4 stack](../ip/README.md), end to end. The Cardputer
runtime has the hook behind `S3_SERVICES`, and `make test-s3-apps` links
a board image with it and Weather (`build/s3/services`) to check that it
fits in the [room](#room-on-the-cardputer). The packaged firmware
(`build/s3/cardputer/with-apps`) runs the service network too, and lends
the room the app page above the open app. The Cardputer's link with a
default route is Wi-Fi, over [Espressif's driver](../vendor/README.md). In a
build without it, such as those for the emulator, every service reports offline.
The host tests run the seam against a local server.

## Fibers

* [`fiber.c`](../fiber.c) keeps the bookkeeping. [`fiber_s3.S`](../fiber_s3.S)
  holds the switch. A fiber runs until it parks. It parks on a condition,
  a deadline or both. Only `s3_fiber_step` resumes it, from a scheduler
  callback. One fiber runs at a time.
* The switch keeps only a0 and a1. Before it changes stacks, a chain of
  four `call12` helpers writes quads 4 to 15 of the register file. Every
  older live frame then overflows to its own stack through the ROM's
  window vectors. The `retw` after the switch takes an underflow and
  loads the resumed caller from the other stack.
* A new fiber starts by returning into a landing routine as if from a
  `call4`. Its first frame sits 16 bytes below the top of the stack.
* The native runtime keeps PS.INTLEVEL at 5 outside `idle.S`. No
  interrupt can run on a half-switched stack. Never switch from an
  interrupt handler.
* The bottom 32 bytes of each stack hold a canary derived from its
  address. It is checked before and after every resume. A broken canary
  or a saved stack pointer outside the stack marks the fiber broken. A
  broken fiber is never resumed. The rest of the stack is filled with
  0xa5. `s3_fiber_peak` reports the bytes ever touched, including the
  switch's own frames.
* The host build ([`tests/fiber_host.c`](../tests/fiber_host.c)) gives each
  fiber a thread and passes one turn token between them. It works under
  AddressSanitizer and UBSan. Host threads do not use the stack buffer,
  so peaks are only meaningful on the chip.

The [QEMU test](../../../tests/device/fiber/native.c) runs three fibers
for 12,000 switches. Each one recurses up to 48 frames deep with eight
live values per frame and parks at the bottom. The scheduler side steps
from up to 22 frames deep. After each spill a probe reads WINDOWSTART
and requires exactly the current frame's bit. A fourth fiber overflows a
1 KiB stack into a padded buffer. The canary catches it and the others
keep running. A switch costs about 540 to 780 emulated cycles, including
the step bookkeeping and both canary checks. QEMU cycles are not chip
timings.

## Transport

[`transport.h`](transport.h) is the only thing the seam needs from a
TCP/IP stack: open by host name and port, poll status flags, send and
receive without blocking, close. Name lookup is part of `svc_tcp_open`.
The [test version](../tests/svc_posix.c) uses POSIX sockets and a route
table to 127.0.0.1.

[`stack.c`](stack.c) is the native version, on `ip_tcp` and the
[resolver](../ip/dns.h):

* One stack, resolver and service link are bound by pointer. Only a link
  that is up, has an address and a default route and is not private
  carries services. The USB cable is private and carries no Internet by
  design. A dotted address on its subnet would route there on-link, so
  a connection whose link is not the service link is aborted before its
  SYN leaves and reports `SVC_TCP_REFUSED`. With no such link every open
  fails at once with the same error.
* Two handles, `SVC_CONNECTIONS` plus one that may still be closing,
  each with a static 2,920-byte receive buffer (the window it offers) and
  a 1,024-byte send buffer, room for two TLS records. A static assert
  keeps eight of the stack's ten TCP slots (`IP_TCP_MAX`) for the
  Portal's eight clients. By cable the Portal has a stack of its own.
  [Over Wi-Fi](../net/README.md#over-wi-fi) it uses this one, and the
  limit counts.
* A dotted IPv4 address or a cached name connects at once. Any other
  name starts a lookup that `svc_stack_step` advances on each scheduler
  turn. The status stays 0 until the handshake ends.
* Errors map onto `transport.h`: a reset, refusal or unreachable host
  before the handshake is `SVC_TCP_REFUSED`, a reset after it is
  `SVC_TCP_RESET`, a failed lookup `SVC_TCP_NO_NAME`, a full pool
  `SVC_TCP_NO_ROOM` and anything else, such as the 20-second connect
  deadline or a lost address, `SVC_TCP_FAILED`.
* `svc_tcp_close` queues FIN and gives the handle back to the pool's
  background. The FIN exchange finishes there. A peer that never
  answers is cut off after 5 s. Until then the handle counts as busy.
  A peer that has everything of ours and sends more than 4 KB after the
  close, such as a radio station, is reset at once: nobody reads that
  stream, and it would crowd out the next lookup.

[`test_svc_stack.c`](../tests/test_svc_stack.c) runs it under
AddressSanitizer and UBSan against a second stack that plays router,
DNS server and peer, with a private link that stands for the cable:
both offline cases, a dotted address on the cable's subnet, names from
the server and the cache, an unknown name, a refused port, a reset after
the handshake, a lost address, the peer closing first, a peer that never
answers FIN, a peer that streams on after the close or sends a short
tail, an unanswered SYN, a full pool and unbinding.

## Network and scheduling

[`net.c`](net.c) owns the stack, DHCP on the service link, the resolver
and SNTP. `svc_net_run` is one scheduler callback: `ip_input`, DHCP, the
clock, the adapter, the service fibers, then `ip_output`, so what a fiber
writes leaves with the ACK of what it read. `svc_net_arm` arms its
scheduler task from `svc_net_due`: the earliest fiber deadline, the
stack's timers and, while a link is attached, a poll every 2 ms. It never
pushes an earlier turn back.

* It runs on the scheduler's stack, never from an interrupt, so fibers
  switch only there and PS.INTLEVEL stays at 5 outside `idle.S`.
* `svc_net_attach` refuses a private link. A lease sets the default
  route and the resolver's servers. A lost lease clears them.
  `svc_net_detach` takes the link away with every connection on it.
* Once the link is online, the clock is asked for once: `pool.ntp.org`,
  as in the release, through the resolver, then SNTP. A failure is
  retried every 30 s. The trust check refuses every host until the clock
  is set. `svc_net_sync` asks again, or stops asking.
* In the runtime (`S3_SERVICES` in [`runtime.c`](../runtime.c)) the
  callback is the `SERVICES` task, re-armed after every pass, and a
  service's `keyboard_wake` becomes a redraw. [`board.c`](board.c) starts
  it with a seed from the chip, takes `svc_random` from it and sets the
  wall clock in [`civil.c`](../civil.c). The [Wi-Fi
  manager](../wifi/README.md#manager) attaches the link.

### What a clock proves

The time comes from SNTP, from a hand on the keys, from a computer with a
paired page of the [USB Portal](../net/README.md), or from
[RTC memory after a restart](../README.md#the-clock-over-a-restart).

| Use | Counts |
| --- | --- |
| Dates of certificates (`svc_trust`), what the clock shows, dates on the card | Any of them. A clock that is not set refuses every host. |
| Expiry of signed descriptions (`update_now`), the start of the VPN | Only SNTP in this run: `svc_net_clock_set`. |

A time of the other three kinds never sets `svc_net_clock_set`, also when SNTP
had set the clock before the restart. So with **Set automatically** on, the
first connection asks for the time even if it was asked for a minute before the
restart. SNTP takes the clock over whenever it answers.

## The seam

[`network.c`](network.c) and [`download.c`](download.c) implement
`fetch_url`, `stream_open`, `stream_secure`, `stream_read`,
`stream_write`, `stream_close`, `subsonic_token`, `transfer_nonce` and
`download` with the release signatures and results.

* [`conn.c`](conn.c) runs TCP and the [TLS client](../tls/README.md)
  from the fiber. Key exchange, signatures and path checks run in budgets
  of about 3 ms. A turn goes on with them until 10 ms have passed, then it
  yields, so the last budget may end at about 13 ms. An app that draws all
  the time leaves about 20 ms between two turns, and with one budget in
  each a handshake took seconds. While the microphone, the player, an
  alert or a game runs, a turn is one budget. The TLS data callback only
  records where the plaintext is. The HTTP parser and the service's sink
  run after `tls_read` returns. A TLS stream ends cleanly only with
  close_notify. A bare TCP close is an error.
* Every wait parks, even when data is already there. A long transfer
  lets the other tasks run once per piece.
* [`http.c`](http.c) is an HTTP/1.1 client from
  [RFC 9110](https://www.rfc-editor.org/rfc/rfc9110.html) and
  [RFC 9112](https://www.rfc-editor.org/rfc/rfc9112.html). It sends GET or
  POST with Host, User-Agent, `Connection: close` and
  `Accept-Encoding: identity`, or `gzip` for an app that unpacks it itself. It reads Content-Length, chunked and
  close-delimited bodies, skips 1xx responses and drops trailers. The
  status line and fields have at most 32,768 bytes together. Line folding,
  conflicting lengths and codings other than chunked are refused.
* Redirects keep the scheme. Absolute, scheme-relative, absolute-path
  and relative Location values are resolved. A 303, and a 301 or 302
  after POST, becomes a GET. `download` follows up to five, all HTTPS,
  inside one deadline. `fetch_url` follows none, as in the release.
* Trust is one function, `svc_trust` in [`trust.c`](trust.c). Every
  host is checked against the built-in Mozilla roots with path building.
  A request that brings its own CA and client certificate trusts that CA
  alone. It refuses all hosts until the clock is set, so a connection with
  TLS waits up to 10 s for the time before it opens. The host tests add
  their per-run CA only in a build with `SVC_TEST_TRUST`.
* [`md5.c`](md5.c) is MD5 from [RFC 1321](https://www.rfc-editor.org/rfc/rfc1321.html)
  for the Subsonic token. The ROM's MD5 is not in the allowed ROM list.
* Docker uses mutual TLS. `fetch_url` loads `dockN.ca`, `dockN.crt`
  and `dockN.key` as the release does, decodes the PEM in place and
  trusts only that CA. A missing file gives `OS_UNCONFIGURED`. An
  encrypted key or broken PEM gives `OS_FAILED_REQUEST` before any
  connection. The three 3 KiB files are one lease on the page the open
  app lends ([GitHub and Docker](#github-and-docker)). A request with a
  client certificate follows no redirect.
* [`tasks.c`](tasks.c) and [`compat/`](compat) map `xTaskCreatePinnedToCore`,
  `vTaskDelete`, `vTaskDelay`, critical sections and NVS onto fibers.
  Critical sections are empty, because nothing runs between two parks.
  Tasks run on 10,240-byte stacks from the [room](#room-on-the-cardputer):
  the first static, the second borrowed. A release request up to 10,240
  bytes gets one. A larger request, or a task with no stack left, fails.

Platform hooks: `svc_random`, `svc_utc`, `svc_count`, `svc_turn` and
`interrupted()`. `svc_count` is a counter that runs within a turn, the
CPU's cycles on the Cardputer. `svc_turn` says how many of its counts a
turn may use, 0 for one budget. A film played without sound counts as
nothing here, so a handshake beside it may make a frame late. Outside a
fiber every wait fails at once.

## Memory and size

Built with the native flags (`-Os`, Xtensa GCC 15.2). Sizes are from
`xtensa-esp32s3-elf-size`, text including literals and constants.

| File | Text | BSS |
|---|---:|---:|
| `fiber.c` | 927 | 12 |
| `fiber_s3.S` | 110 | 0 |
| `svc/room.c` | 1,582 | 34,680 |
| `svc/conn.c` | 1,937 | 0 |
| `svc/http.c` | 4,449 | 0 |
| `svc/rules.c` | 4,313 | 0 |
| `svc/network.c` | 1,689 | 48 |
| `svc/download.c` | 371 | 0 |
| `svc/md5.c` | 799 | 0 |
| `svc/trust.c` | 81 | 0 |
| `svc/tasks.c` | 412 | 112 |
| `svc/stack.c` | 1,416 | 9,296 |
| `svc/net.c` | 1,313 | 2,352 |
| `svc/system.c` | 774 | 2,352 |
| `svc/board.c` | 299 | 1 |
| `svc/app_store.c` | 8,238 | 57 |
| `svc/system_update.c` | 3,396 | 718 |
| `svc/glue.c` | 429 | 36 |
| `svc/chat.c` | 2,136 | 371 |
| `svc/jobs.c` | 1,738 | 20 |
| `svc/app_http.c` | 1,294 | 0 |
| `svc/access.c` | 1,498 | 0 |
| `svc/accounts.c` | 2,418 | 4 |
| `svc/settings.c` | 3,719 | 0 |
| `account.c` | 10,965 | 0 |
| `svc/card.c` | 534 | 140 |

`room.c` holds the one connection, 24,272 bytes and mostly the TLS
record buffer, the static task stack and the lease table. `stack.c` holds two TCP
handles with their 3,944 bytes of buffers and a 560-byte DNS query
each. `net.c` holds the stack, the resolver with its cache, DHCP and
SNTP. `network.c` borrows Docker's PEM files from the lent page. Set
`SVC_CONNECTIONS`, `SVC_TASKS`, `SVC_ROOM_STACKS`, `SVC_TASK_STACK` and
`SVC_ROOM_WAIT` to change the room.

Stack from `-fstack-usage` (see `build/s3/svc/*.su`), above the caller:

| Call | Deepest path | Bytes |
|---|---|---:|
| `download` | handshake, `tls_read` | 4,080 |
| `download` | body, `tls_read` | 3,950 |
| `fetch_url` | handshake, `tls_read` | 4,880 |
| `stream_open`, `stream_secure` | handshake, `tls_read` | 3,070 |
| `stream_read` | `tls_read` | 2,910 |
| any wait | `s3_fiber_park` and the spill chain | 370 |
| Weather's `fetch` | `download`, handshake, `tls_read` | 4,416 |

These were measured with the TLS 1.3-only client, whose `tls_read`
took 2,848. The current client peaks lower, at 2,544 in `tls_poll` and
2,416 in `tls_read`, so the figures still bound it. Sinks run on top of the `download` frame
(688) or the `fetch_url` frame (1,488).

Measured with `s3_fiber_peak` in the QEMU service test, the whole
Weather fiber peaks at 3,808 bytes, below its static 4,416.

The Store and the system update run on the same 10,240-byte task slots.
The Store's figures are its frames from `-fstack-usage` along the deepest
path in the product's code. The update's are peaks in the
[QEMU store test](../../../tests/device/store_qemu/run.py):

| Job | Deepest part | Peak |
|---|---|---:|
| Store look and install | `work` 384, `store_file` 160, `download` and the handshake | about 4,600 |
| Store removal | `work` 384, `take_away` 160, then the access file on the card | about 4,400 |
| Update look | description and signature on the stack (`look` 3,168), then `update_trust` | 6,672 |
| Update install | the slot writer on the stack (`install` 1,216), `download` and `ota_feed` | 4,720 |

`app_store.c` keeps the facts and the place of its room, 50 bytes.
Everything else is in the [room](#store) that it borrows. `system_update.c`
keeps what was found (324: version, size, SHA-256, address) and the
`link_update_t` facts (359). Everything else lives on the task's stack
while a job runs.

## Weather

The [host test](../tests/test_svc.c) runs the release `weather.c`,
`forecast.c` and `city_api.c` unchanged. `os_weather_request` creates a
task through the FreeRTOS shim. The task calls the native `download`.
An OpenSSL server on 127.0.0.1 presents a leaf for `api.open-meteo.com`
from a test CA made for each run, sends two session tickets after the
handshake and serves Open-Meteo-shaped JSON.

Covered: success with a length, chunked and close-delimited bodies, a
100 Continue, a reply with a value out of range or broken JSON, a slow server, a stalled server and its
15-second timeout, redirects to another host and to a relative path,
refused redirects to HTTP, a redirect loop, over 32,768 bytes of header fields, a
server that closes early with and without close_notify, bad and
chunk sizes that overflow 64 bits, chunk data longer than its size, 404, limits,
offline Wi-Fi and the saved forecast after a restart. Timeouts run on
virtual time, a hundred times faster than real time.

The same test covers `fetch_url` statuses, the GitHub token field, POST
without a body, Docker against a server that demands a client
certificate (with a missing key file, an encrypted key and the wrong
CA), `stream_*` with TLS and with an FTP-style `AUTH TLS`
upgrade, close_notify on both sides, the RFC 1321 vectors, URL parsing,
cancellation during a stall and a full connection pool.

### Weather on the native image

The [QEMU service test](../../../tests/device/svc_qemu/run.py) links
`weather.c` and `forecast.c` unchanged with `download.c`, `conn.c`,
`http.c`, the TLS client, the IPv4 stack and [`net.c`](net.c) into one
native image, with the room's sizes. `make test-s3` and
`make test-s3-apps` run it after the IPv4 test. It takes about 2.7 s.

1. With no service link, as on the Cardputer today, `os_weather_request`
   ends in `OS_WEATHER_OFFLINE` after about 1.1 s of guest time, with
   nothing allocated or held.
2. The emulated OpenCores MAC becomes the service link. slirp, with
   `restrict=on`, gives the lease. Under `restrict=on` the lease names no
   router and no DNS server, so the image, built with `SVC_TEST_NET`,
   fills in 10.0.2.2 and a test resolver at 10.0.2.53.
3. SNTP sets the clock: `pool.ntp.org` through the test resolver, then
   the runner's SNTP server.
4. Weather resolves `api.open-meteo.com` to the `guestfwd` address and
   fetches the forecast over TLS 1.2 from the runner's HTTPS server.
   `guestfwd` starts a small relay for each connection, so the same
   server takes every request of the run. Its
   certificate comes from a CA made for each build, trusted only in this
   image through `SVC_TEST_TRUST`.
5. The image lends a buffer, as the app host lends the page above an
   app. Weather and a second download start at once on the room's one
   connection; the second task's stack is borrowed from the buffer. The
   second waits in line and runs when Weather gives the connection back. A third task finds both stacks taken and is refused
   at once. Both downloads end with the full body, nothing is left
   taken, waiting, borrowed or allocated, and the buffer is recalled.

The image fails if a task's measured peak times 1.5 exceeds its stack,
the room's stated margin. The runner checks the lease, the clock against the host's, the request
line and Host field, close_notify, the parsed forecast (including
`lround` of 2.5 and -0.5), the copy saved in the native store, the two
DNS questions in order, the SNTP request and the line in step 5: the
three requests, one wait, no refusal. Nothing leaves the machine.
slirp forwards only the one `guestfwd` port. A `tcp:` target would open
one host connection for the whole run, so the target is `cmd:`, a
relay to the runner's HTTPS server that QEMU starts for each guest
connection. `guestfwd` carries only TCP
and slirp drops guest UDP under `restrict=on`, so QEMU's network is a hub
with a third port: a UDP socket on 127.0.0.1 that the runner reads. The
runner answers ARP for 10.0.2.53 and relays the DNS and SNTP payloads to
a resolver and an SNTP server on 127.0.0.1. It also sees every frame the
guest sends and fails if one is addressed anywhere but 10.0.2.53,
10.0.2.100 or the DHCP broadcast. The server keeps to TLS 1.2 so that
every host runs the same exchange: the system Python on macOS has no
TLS 1.3. The [IPv4 test](../../../tests/device/ip_qemu/run.py) and the
host test cover TLS 1.3.

What the Weather files need beyond the seam, and where it comes from:

| Piece | Native version | Stand-in until later work |
|---|---|---|
| `malloc`, `free` | [`system.c`](system.c): two static blocks of 768 and 1,536 bytes for the 672-byte reader and the 1.4 KiB `wifi_facts_t` that `online()` holds at the same time | |
| `strtod`, `snprintf` | `s3_strtod` ([`decimal.c`](../decimal.c)) and `s3_snprintf` ([`format.c`](../format.c)) through `-D` | |
| `lround` | the toolchain's `libm` | |
| NVS | [`system.c`](system.c) on the [native store](../store.h): namespace `weather` is id `!weather` | |
| `keyboard_wake` | [`system.c`](system.c): a flag the runtime turns into a redraw | |
| `wifi_facts` | | Online while the service link has a default route, failed otherwise. A request without a link ends offline in about a second. With `S3_WIFI` the [Wi-Fi manager](../wifi/README.md#manager) answers. |
| `wifi_hold`, `wifi_release` | | Counted only. With `S3_WIFI` they hold the radio. |
| `settings_current` | | Wi-Fi allowed. With `S3_WIFI`, the manager's stored switch. |
| `app_hold`, `app_release` | | Nothing: a native app is not unloaded while a service runs. |
| `svc_random`, `svc_utc` | [`board.c`](board.c): the chip's generator and [`civil.c`](../civil.c) | The QEMU image uses the stack's generator with a fixed seed and its own clock. |
| `svc_count`, `svc_turn` | [`board.c`](board.c): the cycle counter, and 10 ms without sound or a game | The QEMU image takes one budget a turn. |

Weather uses `download`. News and Nami, later in the same run, use
`fetch_url`.

The Weather fiber's measured peak in QEMU is 3,808 bytes of its
10,240-byte stack (the release asks for 9,216), with TLS 1.2,
ECDHE-RSA and ChaCha20-Poly1305 and RSA-2048 certificates. The static
estimate is 4,416: `fetch` (336) above the `download` path (4,080).

### Room on the Cardputer

The packaged board places its large buffers by the
[RAM plan](../../../tools/ram/README.md): in the data window from
0x3fc92000, where the resident code ends, to 0x3fce7000, and in the ranges
outside it. The
small static data, the 12 KiB main stack and its 64-byte guard stand at the
start of the window. `make test-s3-apps` also links
`build/s3/services/primary.elf`: the interactive board with `S3_SERVICES`
and every network call the apps import linked in (`-Wl,-u,...`: Weather,
the job layer and Chat). It takes the product's plan, so it fails when a
buffer of that link is missing from the plan or has another size there, and
when `image.py` or [ramcheck.py](../ramcheck.py) refuses the image. The
figures below are from the time when everything lay in the one window.

Before the room, that board fitted only because nothing called a
service, so the linker dropped the pools: BSS 249,680, 40,864 bytes
spare. With Weather linked it needed 30,592 bytes more than the budget:
two connections of 24,272, two 10 KiB stacks and the 2,304-byte heap.

#### What uses the RAM

The largest BSS users of the board with Weather linked, from
`build/s3/services/primary.map`:

| Symbol | File | Bytes | What it is | Shared |
|---|---|---:|---|---|
| `page` | `app_host.c` | 65,536 | the app page | The open app (up to 48 KiB) and above it the service room's loan, or with no app open the shell's frame (56,896), the Portal (59,208), SD and USB staging or the tour. |
| `pixels` | `desktop.c` | 65,280 | the panel's frame buffer | Drawn every frame. The store borrows it to mount at boot. |
| `p` | `playback.c` | 49,000 | the music player and MP3 decoder | In use while music plays, over the shell and every app. |
| `pool` | `svc/room.c` | 24,272 | the service connection | Room |
| main stack | `ram.ld` | 12,352 | the scheduler's stack and guard | |
| `image` | `store.c` | 12,288 | the settings store's RAM copy | |
| `stacks` | `svc/room.c` | 10,240 | the static service fiber stack | Room |
| `st` | `svc/stack.c` | 9,296 | two TCP handles with buffers | |
| `blocks` | `i2s.c` | 5,120 | audio DMA buffers | |
| `notices` | `civil.c` | 4,256 | a notice per app | |
| `slots` | `card/files.c` | 3,664 | open files | |
| `update` | `runtime.c` | 3,104 | the SD card update | |
| `shell` | `home.c` | 2,464 | the shell's state | |
| `net` | `svc/net.c` | 2,352 | stack, resolver, DHCP, SNTP | |
| `small`, `large` | `svc/system.c` | 2,304 | the Weather heap | Weather and Chat |
| `pcm` | `pcm.c` | 2,060 | an app's own audio | |

#### Where the room is, and why

One connection needs 24,272 bytes in one piece, 16,640 of them for the
TLS record buffer. Other services add buffers of their own: News and
Nami about 23.7 KiB (accounts and profiles 4,896, the reader 2,460, one
cover 16,384) plus an 18,432-byte cover output, Chat 8,023 (request
5,608, reply 2,048, settings 353). None of it fits in the 40 KiB of
spare BSS next to a connection. Places that could hold it:

* **The app page.** With an app open, the page above the app's own
  memory is free: 65,464 bytes above Weather, 46,576 above News, 46,688
  above Chat, 25,188 above Nami. With no app open the shell's frame
  leaves 8,640 bytes and the Portal 6,328, less than one record buffer.
  Services also run with no app open (the Store, the update), and a
  Weather fiber outlives the app that asked (`app_hold` is a stand-in).
* **Sharing with the Portal.** The Portal takes 59,208 of the page
  whenever the cable is up, and only with no app open.
* **The player buffer.** Music plays over everything, including while
  a forecast loads.
* **The frame buffer.** Drawn every frame.

So the room has two parts, in [`room.c`](room.c):

* **A static part** that any service can count on, with or without an
  app: one connection and one task stack.
* **A borrowed part**: the app page above the open app's memory, lent
  by [`app_host.c`](../app_host.c) when the app opens. Service buffers
  are leases on it (`svc_room_borrow`, `svc_room_return`), and so is the
  stack of the second task. A lease belongs to the fiber that took it
  until it is returned or the fiber ends or breaks. Before the page goes
  to anyone else (the shell's frame when the app closes, the Portal,
  SD and USB staging, the next app, the QR reset), the app host recalls
  it: no new leases, every holder cancelled and stepped. A cancelled
  fiber's waits all fail at once, so it ends within that step and its
  service reports the failure as usual. Should a holder somehow still
  run, the recall says so and the page stays withheld: the shell's
  frame, the Portal, staging and app opening get NULL or false and ask
  again on their next call. A recall from a fiber is refused.
  Recorder's 8 KiB of sound are a lease without a fiber (`s3_app_spare`),
  which goes back before the recall as the app closes.

The rules of the static part:

* **One connection** instead of two. A fiber that finds it taken waits
  in a first-come line for up to 10 s (`SVC_ROOM_WAIT`). Then it is
  told there is no room: `download` returns `DOWNLOAD_NO_MEMORY`,
  Weather publishes `OS_WEATHER_FAILED`, `stream_open` returns NULL.
  Cancelling the fiber ends the wait at once. A fiber that holds the
  connection is refused a second one at once instead of waiting on
  itself, so FTP's data connection, beside its control connection, is
  a lease on the borrowed part ([Mail and FTP](#mail-and-ftp)). The line has
  `SVC_TASKS + 2` places, and a fiber that breaks or ends leaves it.
  A long stream that holds the connection makes every other request
  fail after 10 s.
* **What an ended or broken fiber holds** goes back: when `tasks.c`
  sees the task end, and otherwise at the next take. TLS is cleared,
  TCP closed without close_notify and the connection wiped.
* **Task stacks of 10,240 bytes**: 1.5 times the deepest measured peak,
  6,672 for the update check (News 5,856, Nami 6,272, Chat 3,648,
  Weather 3,808, Store 4,880 and 5,680, update install 4,720). The
  QEMU test fails when a task's peak times 1.5 exceeds its stack. Task
  0's stack is static. Task 1 borrows its stack, so with no app open,
  or no room above it, a second task at once is refused. A release
  request up to 10,240 bytes gets a native stack, because release sizes
  count ESP-IDF's lwIP and mbedTLS frames. Larger requests (SSH asks
  20,480, `direct.c` 14,336) are refused. Weather then publishes
  `OS_WEATHER_FAILED`.
* **Two TCP handles** in `stack.c` instead of three: the connection
  and one that may still be closing. A new connection takes over the
  oldest handle still closing, so redirects and back-to-back downloads
  never wait for a FIN exchange.

Where the buffers from the other ports go: Store and update (about
1.5 KiB) stay static, as they run with no app open. News, Nami and
Chat run while their app is open and borrow theirs. Chat's 8,023
bytes and a borrowed stack fit above Chat's 18,848 with 28 KiB left.
News's buffers fit above its 18,960. Nami's 23,740 fit in its 25,188,
but not with its 18,432-byte cover output or a second task's stack:
the cover output has to share with the cover input or the app's own
memory. A service whose borrow fails reports offline or busy, never
crashes.

The 1,536-byte heap block for the Wi-Fi status stays static and
shared: Weather and Chat use it for a moment each, and the second at
once reports offline.

The room and the Portal take turns on the page. The Portal can only
start with no app open, so after a recall. While the Portal is up, the
static part still serves services. The one other thing they would share
is the TCP table once the cable and a Wi-Fi link use one stack: the
Portal's eight clients and the two service handles stay within
`IP_TCP_MAX`.

[`test_svc_room.c`](../tests/test_svc_room.c) checks the rules under
AddressSanitizer and UBSan on host fibers: the order of the line, a
newcomer that may not pass a waiter, the 10 s limit, cancelling, the
second connection refused to its holder, a full line, a broken holder
and a broken waiter, the task slots and request sizes, a borrowed
stack with and without an app, two tasks sharing the connection, a
task that ends holding the connection, News and Nami's buffers on the
page above Nami, a reused gap, and the Portal recalling the page from
Chat in the middle of a request. [`test_svc_stack.c`](../tests/test_svc_stack.c)
runs eight Portal clients and both service handles on one stack at
once, both carrying data, with a third service handle refused, and
back-to-back connections.

#### The result

| Board image | BSS | Spare |
|---|---:|---:|
| services, before the room, Weather not linked | 249,680 | 40,864 |
| services, before the room, Weather linked | 308,784 | 30,592 over |
| services, with the room, Weather linked | 282,160 | 8,384 |
| services, with the room, every app's service linked | 284,128 | 6,368 |
| packaged, before | 233,280 | 57,264 |
| packaged, with the service network, no caller | 245,168 | 45,376 |
| packaged, with the six network apps | 284,128 | 6,368 |
| packaged, with GitHub and Docker as well | 284,576 | 5,920 |
| packaged, with SSH as well | 284,800 | 5,696 |

The static part is 34,680 bytes: the connection, one stack and the
bookkeeping. Weather's other state (the heap, its forecast and reader)
brings the total to 37,120. 8,384 bytes are left, and the Wi-Fi
station's buffers will need a home of their own.

The six apps and their services take 1,968 bytes of BSS over Weather
alone, 1,344 of them `civil.c`'s notices for six more apps. GitHub and
Docker add 448, their two notices: their services were already linked.
Their
buffers (about 41 KiB with the
old fixed pools, Docker's PEM files and Chat's request) are all leases
on the page the open app lends ([The job layer](#the-job-layer-and-accounts)).

Since Weather, News, Nami, Chat, Mail, FTP, GitHub and Docker are native packages,
the packaged board is the services image.
The QEMU sessions for the update, transfer, USB keyboard and audio link
the same objects. The card, voice and Portal sessions do not: their
test files leave too little room, and their network calls report
offline ([`offline.c`](offline.c)). Nor does the vault session, which
scripts `vault_random`, and the network's seed would draw from it at
boot. The interactive QEMU board has no network device either: its tour
opens all eight apps on the offline calls and checks each screen.
Docker's empty host list is the same screen as FTP's. The USB
keyboard session runs on the services objects, and after its own checks
opens News there: the real job layer runs `direct_run` once on the app's
lent page, which ends unconfigured with no card, News reads the result,
and going Home leaves no lease, task or lent page.

## Store and system updates

[`app_store.c`](app_store.c) and [`system_update.c`](system_update.c) are
the Store on the device and the release's `update.c`, each with one
job at a time on a task from [`tasks.c`](tasks.c). A stop cancels the task,
so a stalled download ends at its next wait. The daily update look skips a
turn while the Store is busy, as in the release.

### Store

[`app_store.h`](app_store.h) has the calls, [`home.c`](../home.c) makes them
for the shell. Only a build with Wi-Fi has the tile.

* **Signed lists** supply the offers. Dev builds use `updates/dev/sumios-apps.list`
  on `dev` and a dedicated public key. Release builds use `updates/sumios-apps.list`
  on the default branch and the release keys. A look downloads the list and its
  `.sig` and hands them to `s3_official_offer`, which keeps a newer one. With
  the same or an older one the Store goes on with the list in flash. With no
  list, or a check that failed, it says that the source cannot be reached.
* **The index**, `sumios.json`, adds the name, the summary, the author, the
  icon, the category, the interface and the file. An author that is empty, too long or not
  a text leaves no offer, as the shell calls an app without one official. A
  version is an offer only if a line of the list has the same id, version,
  size and SHA-256. Otherwise that app is not shown and
  the others are.
* **The offer** of an app is its newest version for this API that uses at
  most the SDK slots available on this system. An app that has none is `TOO_NEW`, and nothing installs. An app that
  is there is `INSTALLED`, or `UPDATE` if the offer is newer, whether the list
  still names the version that is there or not. Nothing goes back.
* **Addresses** are the source and `store/<id>/<version>.app`. A version whose
  `file` says anything else is no offer, so the Store keeps no paths.
* **All apps** are there at once, at most as many as the signed list has room
  for (103). Behind a record for each lie the summaries, the authors and the
  icons, without the space they do not need. A summary always fits, and an icon
  only while a summary of any length still fits for each app that follows.
* **Shelves** come from `category`, `featured` and `new` in the index. An index
  from before them leaves them as they were when this system was built.
* **The card** keeps the index only on a dev build with a pinned commit, as
  `/SumiOS/store-dev.idx`. The same commit and list number let it serve the
  next opening. The raw JSON is parsed again with all the offer checks, and a
  digest finds a damaged file. Without a pinned commit each opening fetches a
  fresh index.
* **Installing and removing** is the Portal's [installer](../card/install.h).
  The app goes to the card if there is one, then into flash. A removal takes
  the account first, and saved values stay. home.c refuses both while the
  Portal, the USB drive or a card update has the card. An app that needs your
  consent still asks when it opens.
* **Leaving** the Store cancels the job, steps it to its end and gives the
  memory back. A download that ends early leaves no app and the version before.

The Store borrows the 38,400 bytes of picture memory in the shell's frame.
App artwork comes from the launcher atlas in flash, and the covers of featured
apps, games and emulators from [`covers.c`](covers.c), 157 KB. An app that the
system does not know shows its icon from the index. Installation takes the size
and the SHA-256 from the signed list again, and the request carries the token of
the list it was made from.

[`summaries.py`](summaries.py) puts the summaries in the other languages into
the build. Both stores use the [Portal dictionaries](../../../components/portal/text),
looking up each summary by its app and the checksum of
the English text. An app whose text has changed since shows it in English, and
so does one without a translation. The same table has the categories and the
shelves from [`app.json`](../../../docs/reference/app-json.md) and
[`shelves.json`](../../../apps/shelves.json).

### System updates

* The native channel is `updates/s3-stable.json` or `s3-test.json` with a
  `.sig` next to it, the release's signed description format for the board
  `cardputer-adv-s3`. `update_trust` checks the signature with the
  [native P-256](../update/p256.c) and the release keys, then the board,
  the size against a slot and the address, and `update_fresh` the expiry
  against the clock SNTP set. `update_offer` decides what to offer, with a
  version whose trial was never confirmed marked as failed.
* The image is a [native A/B update](../update/README.md): a 256-byte
  signed header, then the primary. The first 256 bytes must pass
  `ota_authorize` (signature, board, apps partition, newer version) and name the
  offered version and size before the inactive slot's metadata is erased.
  The rest goes into the slot as it arrives. `ota.c` reads every page
  back and hashes it. Each 512-byte piece comes after a park, so hashing
  never holds the scheduler for longer than a piece.
* The whole file must match the description's SHA-256. Only then
  `ota_finish` checks the resident and image digests and writes the
  header into the slot's metadata. That write is the switch. Any earlier
  failure leaves the metadata erased, and the loader keeps the running
  slot.
* An install is refused while the system runs on trial or a written slot
  waits for its first start, below 20% battery and for a version that is
  not newer. `LINK_UPDATE_RESTARTING` asks the runtime to reset.
* `svc_update_daily` looks once a day and only offers. Nothing installs
  by itself, and nothing here updates apps.

The two P-256 checks (description and header) do not park. In QEMU each
takes about 6 ms of guest time. These are not chip timings.

[`test_svc_store.c`](../tests/test_svc_store.c) runs the Store under
AddressSanitizer and UBSan against a local OpenSSL server, with the real list,
installer, library and file system: every rule above, two versions of the same
size, a list that no longer names what is installed, a full card and flash, a
card pulled out, a stop and a close at any moment, and power cuts at every
change of flash and of the card. [`test_home_store.c`](../tests/test_home_store.c)
runs home.c with the real shell. [`test_svc_update.c`](../tests/test_svc_update.c)
does the same for the system update: the good paths, a bad signature on the description and on the header, truncated and
altered downloads, an image that matches its description but not its
signed header, 404, 500 and 503, cancellation while bytes arrive and
during a stall, no room (an image larger than a slot, a slot that refuses),
another board, an expired list, low battery, offline, a pending and a failed
trial, flash that cannot be written and the daily look. The
update key is made for each build into `build/*/svc_store` by
[`keys.py`](../../../tests/device/svc_store/keys.py) and trusted only by
this test as `SUMIOS_TEST_KEY`.

### In QEMU

The [store test](../../../tests/device/store_qemu/run.py) builds a native
image with both services, the network of the Weather test and an A/B
loader. `make test-s3` and `make test-s3-apps` run it after the Weather
test. It takes about 7 s. guestfwd starts a [relay](../../../tests/device/store_qemu/relay.py)
for each connection, so one forward address serves all eight requests. The
CA, the update key, the test package and the signed files are made for
each build, and only this image and its loader trust the key. Disks
persist between boots:

1. The signed list comes in, and only the apps that it and the index agree
   on are offered. Clock installs into the apps partition with no card, goes
   and installs again, and the runner compares the flash bytes. The update is found, written into B and checked: B's
   metadata holds the header, B the image, and nothing is marked tried.
   The next boot starts B on trial (`S3:slot-b`), the image reports the new
   version from its signed header and confirms it. The boot after that
   finds B stable.
2. A copy of the written disk is stopped on trial before it confirms. The
   loader has marked it tried, and the next boot starts A.
3. An image with one changed byte under a valid header and a description
   that matches it is refused by the native verifier. B's metadata stays
   erased and A keeps booting.

The runner also checks every request's Host field, close_notify and that
the guest addressed nothing but the test addresses.

## News, Nami and chat

News reads RSS and Atom feeds and Nami a Subsonic server through the
release [`direct.c`](../../../components/system/src/direct/direct.c),
[`feeds.c`](../../../components/system/src/direct/feeds.c) and
[`api.c`](../../../components/system/src/direct/api.c), compiled
unchanged. The chat service is [`chat.c`](chat.c): the release's calls,
states and rules over `svc_http_open`, with the release
[`chat_wire.c`](../../../components/system/src/chat_wire.c) for the
profile, the body and the reader.

* The direct files compile with `-Dcalloc=svc_direct_calloc`,
  `-Dmalloc=svc_direct_malloc` and `-Dfree=svc_direct_free`. Each block
  they ask for is a lease on the page the open app lends
  ([`glue.c`](glue.c)), held by the fiber that runs the service. With
  nothing lent, or no room left, the block is refused and the request
  fails as the release does when its heap is empty. A refusal is
  counted, and the tests fail on any they did not expect.
* `glue.c` also has the release's `decode_cover` on `album_jpeg.c`.
  SSH is [`ssh.c`](#ssh); a build without it gets `OS_FAILED_REQUEST`.
* `vsnprintf`, `%X`, `strsep`, `strpbrk` and the `<ctype.h>` table
  joined the native C subset for these files.
* Chat sends the body with `Content-Type` and, with a key, the
  `Authorization` field, which is built on the worker's stack and wiped
  once `svc_http_open` has sent it. The whole exchange has 90 s, as in
  the release, so a slow first token is fine. The release's short read
  timeouts only polled for a cancel. A cancel cancels the worker's
  fiber, so its wait ends at once. No redirect is followed. A streamed
  answer comes chunked, without a length.
* Chat's request and answer are one lease (7,656 bytes) held by its
  worker. The worker parks once the answer is in and keeps it readable
  until the app sends again, cancels or closes. `os_chat_settings`
  parses the card's settings in a short lease of its own
  (`svc_room_scratch`), returned before it returns.

What each takes of the lent page, from `sizeof` and the services'
own requests:

| Lease | Bytes | Holds |
|---|---:|---|
| `direct_run`'s accounts | 4,896 | the accounts file and eight parsed profiles |
| `api.c` reader | 2,460 | the reader (1,404, bounded as `sizeof(json_t) + 800 + 8 pointers`) and two 512-byte strings |
| Nami's cover | 16,384 | one cover JPEG |
| the job | input + answer + about 100 | [`jobs.c`](jobs.c): the copied input and the answer up to 20,480 |
| chat | 7,656 | profile, body and reader, then the answer the app reads |
| chat settings | 5,608 | while `os_chat_settings` parses them |

Only `chat.c`'s `shown` (353, the settings the app read) and the job
layer's few words stay static. Chat's `online()` takes its 1.4 KiB
`wifi_facts_t` from [`system.c`](system.c)'s 1,536-byte block, which
Weather's `online()` also uses: if both wait for the link at the same
moment, the second reports offline. Above Nami (25,188 bytes) a list
fits, but a cover (the 18,432-byte answer, the 16,384-byte JPEG and
the accounts block) does not: the request fails and the app keeps its
drawn cover.

[`test_svc_apps.c`](../tests/test_svc_apps.c) runs all three on host
fibers under AddressSanitizer and UBSan against a local OpenSSL server
with a per-run CA. News: RSS and Atom together, one feed failing, 401,
404 and 500, HTML, an unfinished item, unfinished CDATA, an empty body,
a body cut short, a full output, a stall (8.5 s of virtual time),
cancellation, offline and broken account files. Nami: the album list
with paging, tracks for the app and for the paired browser, play, the
cover decoded and stretched to 96 by 96, a cover over 16 KiB, too small
an output, a `failed` Subsonic status, 401, 404 and 503, truncated JSON,
HTML, a cut body, a stall, cancellation and bad input, each token
checked against md5(password + salt). Chat: a streamed answer and a
plain one, the request's fields and body, a first byte after 15 s, 401,
403, 429, 500, a redirect, an error object, broken stream lines, a cut
stream, a length too large, a server that never answers (the 90 s
deadline), cancellation and the next request after it, offline, changed
and refused settings, and a plain `http://` POST with a body and fields
at the seam.

The QEMU test runs them after Weather on the same image and hub: News
with two feeds, Nami's album list, a cover, a play list whose chosen
track then streams into the native player (see [Radio and Nami
streams](#radio-and-nami-streams)), and one streamed chat answer, under test names that the runner's resolver
points at its HTTPS server. It checks every request, the Subsonic
tokens, the results, close_notify on every connection and that every
fixed block came back.

| Piece | Native version | Stand-in until later work |
|---|---|---|
| `fetch_url`, `subsonic_token` | [`network.c`](network.c) | |
| `calloc`, `malloc`, `free` in the direct files | [`glue.c`](glue.c): leases on the lent page | |
| `decode_cover` | [`glue.c`](glue.c) on `album_jpeg.c` | |
| `vsnprintf`, `strsep`, `strpbrk`, `<ctype.h>` | `format.c` and `app_string.c` | |
| `os_request`, `os_response`, `os_cancel`, `interrupted`, `network_ready` | [`jobs.c`](jobs.c) ([The job layer](#the-job-layer-and-accounts)) | Online while the service link is. |
| `profile_load`, `profile_store`, `files_chat` | [`accounts.c`](accounts.c) on the card | |
| `app_is_chat`, `app_caller` | [`app_host.c`](../app_host.c): the open app | |
| `music_command`, `play_*` | [`music.c`](music.c), [`player.c`](player.c) on the native player | |
| `radio_room` | | Not called: there is no radio to make room for. |

Peaks with `s3_fiber_peak` in QEMU, next to the static sums from
`-fstack-usage` of this build (task entry, the service, the seam's
handshake path above it):

| Fiber | Static | QEMU peak |
|---|---:|---:|
| News, two feeds | about 6,500 | 5,856 |
| Nami: albums, cover and play | about 6,900 | 6,272 |
| Chat | about 4,350 | 3,648 |

All fit the 10,240-byte task slot. The release asks 14,336 for the
direct services and 9,216 for chat. The chat service's plain `http://`
path is reachable only through the local-server profile and is covered
at the seam, not through the service.

## The job layer and accounts

[`jobs.c`](jobs.c) is the release's job layer (`connect.c`) for the open
app: `os_request`, `os_response`, `os_cancel`, `interrupted` and
`network_ready`, with the release's checks and results.

* **One job** for the app in front. A second request while one runs or
  waits to be read is `OS_IN_USE`.
* **A worker task and one lease.** The request takes a task slot, then
  one lease on the lent page, held by the worker's fiber: the job, the
  copied input and room for the answer. No
  page or no room is `OS_FAILED_REQUEST` at once, with the slot given
  back. Nothing of a job is in BSS.
* **The worker** runs `direct_run`, wipes the input and parks with the
  result. `os_response` copies it once (`OS_TOO_LARGE` if it does not
  fit, and the result is gone either way), then ends the worker, which
  wipes and returns its lease. A cancel, the app closing
  (`connect_end_app` from [`app_host.c`](../app_host.c)) or a recall
  cancels the worker: its waits fail at once and it ends within the
  same call.
* **Time** is fiber time: 60 s for a job, 300 s for FTP, as in the
  release. `interrupted` is also true once the job was dropped. Any other
  fiber that runs a direct service stops only on its cancel.
* **`network_ready`** is offline when the settings forbid Wi-Fi, and
  otherwise waits up to 20 s for the service link, as in the release: the
  worker holds Wi-Fi, so the first request turns the radio on. It ends as
  soon as Wi-Fi has failed, but not in the first second, when the failure
  may be that of an earlier attempt.

Not ported: the paired browser's jobs (`connect_service`), as the native
Portal asks only for [accounts](#accounts-in-the-usb-portal). `play` stays refused to apps, as in the
release. `settings` opens the [form of the account](#the-form-on-the-device).

`os_response` also tells [`app_host.c`](../app_host.c) what the service
said of the account: missing, refused or fine. `app_http.c` does the same
for `OS_UNCONFIGURED` and for a 401 to a request with the account. The
system then draws its page over the app.

[`accounts.c`](accounts.c) keeps the release's private files on the
card: `/accounts/<app>.ini` (and Docker's `dockN.*`) through
`profile_load` and `profile_store`, with the release's `.tmp` and `.bak`
order. When a cut left only the `.bak`, that is the account. Chat's
`/chat.txt` goes through `files_chat`. A file counts only under its own name, ignoring case. The app file calls never see either:
[`card/volume.c`](../card/volume.c) hides both, and only these calls
switch the card to its private mode, for their own synchronous work,
leaving `os_error()` as the app last saw it.

[`test_svc_jobs.c`](../tests/test_svc_jobs.c) runs the layer on host
fibers under AddressSanitizer and UBSan with a stand-in service: the
copied input, one job at a time, the result read once, an answer too
large for the caller or the service, the release's refusals, cancel
while running, before running and with the answer waiting, an app
exit, a recall mid-job, no page and too small a page, 60 s and 300 s
on virtual time, offline by setting and by link, and three back-to-back
20,480-byte answers in the page above Nami. Every case ends with no
lease, no task and the radio let go. [`test_files.c`](../tests/test_files.c)
stores, replaces, restores and removes profiles on the FAT fixture and
checks that no app call reaches them.

## HTTPS for apps

[`app_http.c`](app_http.c) gives an app `os_http`, `os_http_read` and
`os_account` ([`http.h`](../../../sdk/include/sumios/http.h)) on the same
job as `os_request`. What an app may ask is in [`rules.c`](rules.c),
which has no I/O, so the simulator refuses with the same code.

* **What the app declares** is the `network` section of its package, made
  by [`network.py`](../../../tools/apps/network.py) and read in place from
  the mapped package. `app_host.c` finds it for the open app.
* **What the owner allowed and typed** is `/accounts/<app>.net`, one of
  the private files: the SHA-256 of the section the owner agreed to, then
  the fields. Any change of the section asks again. The id
  alone names the file. An app [from outside](../card/README.md#apps-from-outside-sumios)
  under the id of an official one shares it: with the same section, so the
  same hosts, the owner's word holds for both.
* **Who may connect** is one answer, `access_word` in
  [`access.c`](access.c). An official app with fixed hosts only may,
  unless its id is in the store under `S3_TAKEN_KEY`, the list of apps
  the owner took the permission back from. While that list cannot be
  read, and for every other app, the file above decides.
* **The owner's word** comes from the Cardputer or from the form in the
  USB Portal. [`consent.c`](../consent.c) asks before the app starts, at
  the first open and after any change of the section, and its list in
  Settings takes the word back. Without it every request is `OS_DENIED`, and the app
  opens all the same. Beside the account lies `/accounts/<app>.had`, the
  section agreed to, so that both can show what an update changed. It
  decides nothing.
* **Before a byte leaves** the hosts, the header lines and the auth header
  are checked against one reading of that file. A refused request opens no
  connection and asks no DNS question.
* **Redirects**, at most three, go only to declared hosts over HTTPS. The
  auth header is dropped for good when the host or port changes.
* **Memory** is one lease: the job, the request and room for the answer,
  at least 3,200 bytes. Until the last head has come that room holds the
  account file and the auth header, and both are cleared before the body
  is read. Nothing is in BSS.
* **Web access that sends** (`h*` and `h+`) is one more word of the
  section, so it is in the digest the owner agreed to. It allows POST
  with a form and the lines Cookie, Content-Type and Origin, each once.
  The cookies of an answer are collected where the account file would be,
  which web access does not have, and go to the app as the first piece of
  the stream. A cut line is dropped, because half a `Set-Cookie` can be a
  cookie with other limits. The system keeps none.

[`test_svc_http.c`](../tests/test_svc_http.c) runs this on the real job
layer, room, client and TLS against a local server, stops a request at
every turn, and looks for the token in the lent page after each case.
[`test_rules.c`](../tests/test_rules.c) covers the rules, and
[`test_hosts.c`](../tests/test_hosts.c) puts the same cases to the page,
`os_http`, the forms and the list in Settings. The QEMU test
makes the requests of a [small app](../../../tests/device/svc_qemu/app)
with the hosts and the account of its package.

## Toolkit

[`toolkit.c`](toolkit.c) answers `os_request` for the official app
`toolkit`. The app asks what it likes; the limits are kept here.

| Action | Input | Answer |
|---|---|---|
| `info` | none | A line each with key, tab and value: `name`, `rssi`, `channel`, `security`, `address`, `mask`, `gateway`, `dns` |
| `scan` | none | Up to 32 lines, strongest first: channel, rssi, security, name |
| `ping` | an address or a name | Address, milliseconds or `-`, the neighbour's MAC or nothing |
| `ports` | address, tab, a port, or tab and a last port | One port: `open`, `closed` or `silent`. A range: a line each, `port` tab state |
| `wake` | `aa:bb:cc:dd:ee:ff` | `sent` |
| `lookup` | an address | The name of the address, or `-` for none |
| `sweep` | none | A line each for a live host in our subnet: address, tab, MAC |
| `trace` | an address or a name | A line each, from TTL 1: the hop's number, tab, its address or `*` |
| `dns` | a host name | One IPv4 address with a final newline, without sending an echo |
| `signal` | none | Current RSSI in dBm, or `OS_OFFLINE` immediately if the link is down |

Fields are split by a tab and the lines of the first three end with a
newline. An answer that does not fit is `OS_TOO_LARGE` and never cut.

* **Who may ask** is the package that the launch gate found official. The
  id alone opens nothing. [`consent.c`](../consent.c) asks the gate for
  this app too, although it declares no network section. If the verdict is
  gone at the next request, the job that runs ends as well.
* **A pause** of 50 ms comes before anything is sent for `dns`, `ping`, `ports`
  and `wake`. An app that asks and cancels in a loop sends nothing, or
  20 packets a second at most. There is one job, so one echo and one
  connection at a time. A neighbour that sleeps is asked for by the
  [stack](../ip/README.md), once a second, until 3 s after the last use.
* **`ping`** sends one echo by the service link, never by the cable or a
  tunnel. The neighbour request and the reply have 2 s together, and the
  time counts from the echo. A reply counts if its sender, identifier,
  sequence number and payload are right. The first two numbers are random,
  and the payload is the same from every device. A name is looked up like
  any other service's, so with a VPN the question may go through it.
* **`ports`** connects for a second, only inside the subnet of our own
  lease, and only if the service link is the way there. The connection is
  one of the transport's, so a radio station that plays does not matter.
* **`wake`** sends the magic packet to the subnet's broadcast address, UDP
  port 9. A busy link is tried again for a second, then it is `OS_IN_USE`.
* **`ports`** also takes a range of up to 32 ports as `address`, tab, the
  first, tab, the last. One port keeps its old bare word; a range answers a
  line each so the whole range, if it fits, comes in one answer.
* **`lookup`** asks for the PTR name of the address, like any other name,
  so a VPN may carry the question. A name that does not exist is `-`.
* **`sweep`** walks our own subnet, a `/24` or narrower, one host at a
  time: it asks for the neighbour, waits up to 100 ms, and writes a line
  for each that answers. A wider subnet is `OS_FAILED_REQUEST`. A cancel
  stops it where it is. It is the only action that sends to more than one
  address, always inside the lease's subnet.
* **`trace`** sends an echo with a growing TTL, up to 20, and names what
  answers each: the router of a Time Exceeded, or the target itself. A hop
  that says nothing within a second is `*`. It ends at the target or the
  limit.
* **`scan`** asks the [Wi-Fi manager](../wifi/README.md#manager) on the
  scheduler's stack, once the job is there, and the worker waits for the
  end, at most 20 s. A search that somebody else started is as good. A
  cancel only stops the waiting. A channel gets a line without a name if
  something louder was heard there than the names of that channel.
* **Names** may have any bytes. Broken UTF-8 is left out and control
  characters become spaces.
* **Memory** is the lease of the job, with both sockets, and nothing in
  BSS. Every way out closes them. For a worker that broke, `room.c` takes
  them out of the stack (`svc_sockets_forget`) before the memory goes to
  somebody else. It does so for every service with a socket in a lease. A
  transport handle is not in the lease: if a worker breaks during `ports`,
  that one stays taken until the link goes, as with FTP.

`toolkit.c` is a few kilobytes of code and constants. Its fiber uses about
1,440 bytes of stack, and a request about 550 of the scheduler's.

Without `S3_WIFI` `info`, `signal` and `scan` are `OS_OFFLINE`.

[`test_svc_toolkit.c`](../tests/test_svc_toolkit.c) runs it on the real
job layer, room, transport, resolver and stack against a made-up LAN, and
checks every frame. Requests are cancelled and the link is taken away in
every stage, and a worker breaks with a reply on its way, after which the
page is freed. The search runs on the real manager in
[`test_wifi_manager.py`](../tests/test_wifi_manager.py).

## Accounts in the USB Portal

[`settings.c`](settings.c) answers the forms of the [USB
Portal](../net/README.md): the list of installed apps with an
account, official or allowed by the owner, and one request each to read, agree, take back, save and forget.
The list says how many `profiles` each of them has, and the `label` of the first:
its name, or for an app with a `network` section the first value that is no
secret. Without a card it leaves both out.

* **The seven services** go through `direct_run` with the release's
  `settings` and `save`. Its accounts are leases, so the end of the
  connection's own buffer is lent to the room for that one call, which
  never parks. `glue.c` takes them off a fiber with `svc_room_scratch`.
* **Docker's files** are `/accounts/dockN.ca`, `.crt` and `.key`. `keys`
  says which of them are there, `key` with `N ca` and the PEM text puts one in
  place, whole or not at all, and without a text it takes one away. A file has at
  most 3,071 bytes and a certificate or a private key without a password.
  Nothing gives a file back.
* **Removing a Docker profile** is one request, `drop` with its number, as the
  files go by the number: its own go and those of the later profiles
  move down. The files are set aside first and the list is written before they
  come back. A power cut leaves a profile without files at worst, never with
  those of another. A write that fails leaves everything as it was.
* **SSH's login keys** are `/accounts/sshN.key`, 64 bytes: the private half and
  the public one. N is no place in the list of hosts. A profile has the line
  `key=N` with the public half after it, and a file with another public half is
  not its own, so no change of the list leads a host to the key of another.
  `key` with `new` or with the text of an OpenSSH file puts a key in a free N and
  answers with that line, or with `refused=` and `locked`, `rsa`, `ecdsa`, `other`
  or `none`. The list that names it is saved after that, in one piece, so a
  power cut leaves the old list with its keys or the new one with its keys. A
  save is refused with `OS_CHANGED` when a key would go to another server, or to
  two, or is not there. Another server is one where the pin and the address, a
  host or a port, are both new. With the old pin it is the same server at a new
  address, and with the old address one that was installed again. Keys that no
  profile names go after a save and with `tidy`, which each form calls when it
  opens. Nothing gives the private half back, and the buffers of the card are
  cleared after each of these files.
* **Apps with a `network` section** get the section and the values as
  JSON, never a secret. The form sends back the digest of the section it
  showed. If the package changed meanwhile, the word does not count.
* **A secret stays with its server.** When the owner changes a server
  that gets the account, every secret has to be typed again or cleared,
  as the release does for the services.
* **Which apps**: `s3_apps_next` walks the packages in flash and
  `s3_apps_genuine`, or else `s3_apps_may`, hashes the few with an account. The library's own
  list is empty while the Portal has the page. An app that is only on the
  card shows up after it was opened once.
* **Without a card** the owner can still agree for an official app with
  fixed servers and take it back, as that list is in flash. Any other
  request is refused, and the list of apps does not say who agreed where
  only the card knows.

To forget deletes the files and allows nothing: what was taken back stays
so. `access_remove`, for an app that goes, also takes it off the list. The
Portal's Store calls it once the app is gone, and forgets first.

[`test_net.py`](../tests/test_net.py) runs all of it over the simulated
cable with the FAT fixture, and [`test_files.c`](../tests/test_files.c)
the texts and the files.

## The form on the device

[`account.c`](../account.c) is the same form on the screen. It calls
`settings_call` like the Portal and has no checks or files of its own. Two
requests are only for it: `fields` gives what an app's own fields hold, and
`fill` saves them without the owner's word on the servers, which
[`consent.c`](../consent.c) asks for.
`settings_fault` names the field that a service would refuse, by the check
of `direct.c`. The fields of the seven services come from their `app.json`
([`accounts.py`](../../../tools/apps/accounts.py)), as in the Portal.

* **The app is closed** before the form opens and starts again after it.
  The form's state is in the page that the app had, and is wiped before
  the page goes back, with the picture.
* **A stored secret** is not read into the form, which knows only that it
  is there. Leaving it out of the save keeps it.
* **Removing a profile** saves the list without it. For Docker it is the
  `drop` above, so that its files go too.
* **SSH's key** is a row that makes one with Enter, or shows the whole line for
  `authorized_keys`. The form has its public half only. A new address and
  a new pin together take the key out of the form.
* **A change meanwhile**, in the Portal, is found before the save, which
  compares what is on the card with what the form opened.
* **The card has the accounts as plain text**, and the form says so.

[`test_accounts.c`](../tests/test_accounts.c) runs the form over the FAT
fixture and the real `settings.c`, `direct.c`, `access.c` and `accounts.c`,
in both languages.

## Mail and FTP

The release [`mail.c`](../../../components/system/src/direct/mail.c)
and [`ftp.c`](../../../components/system/src/direct/ftp.c) compile with
the direct files, with `-Dstrtol=s3_strtol` added. `mail.c` keeps a
message's FETCH line (1,024 bytes) and its skip buffer (256) in its
message block instead of on the stack, for the release too. Mail
reads IMAP over TLS on 993 (list, read with MIME, star) and sends
through SMTP on 465. FTP lists, gets and puts over explicit `AUTH TLS`
or implicit TLS on 990, with passive data and a `transfer_nonce` temp
name for uploads that is renamed once the size matches.

* Mail's one block of 4,353 or 13,569 bytes is a lease on the page the
  open app lends to the [room](#where-the-room-is-and-why): `mail.c`
  compiles with `-Dmalloc=svc_lent_malloc` and `-Dfree=svc_lent_free`
  from [`glue.c`](glue.c). With nothing lent the request fails with
  `OS_FAILED_REQUEST`. Under AddressSanitizer the lease's rounding is
  poisoned, as in the fixed pool.
* A fiber's first stream takes the room's static connection, waiting in
  its line. A second stream at once, FTP's data connection beside the
  control connection, is a 24,272-byte connection in a lease
  ([`network.c`](network.c)). The room refuses a holder a second static
  connection, so with nothing lent the transfer fails at once with
  `OS_FAILED_REQUEST`, after `EPSV` and before `RETR`, `STOR` or `MLSD`,
  and never waits on its own connection. `stream_close` gives the lease back. The release services
  close every stream they open, so `network.c` keeps only the open
  streams and their fibers (48 bytes).
* A recall (the user leaves the app, the Portal starts) cancels the
  fiber. Its waits fail at once, `ftp.c` and `mail.c` close their
  streams, the lease goes back and the card's unnamed chain is freed,
  within the recall's steps.
* [`card.c`](card.c) gives FTP the release's `file_start`,
  `file_piece` and `file_end` on the native FAT in [`card/`](../card).
  A download goes into an unnamed chain (`s3_temp_open`) that is named
  `/ftp/<name>` only when the transfer ends whole, so a cut transfer
  leaves nothing behind and frees its clusters. An existing name is not
  overwritten. An upload reads a file whose name and size match exactly.
  `/ftp` is made on the first download. Dates come from `os_time`
  through `directory.c`, which replaces `get_fattime`.
* The transfer takes one of the four app file handles. `s3_files_release`
  (an app leaving, a USB transfer) ends it, and the job then reports the
  failure.
* `strcasecmp`, `strstr` and `strncat` joined the native C subset in
  [`app_string.c`](../app_string.c).
* `inbox_t` with the user and password (2,352 in `mail_request`) and
  FTP's `buf[2048]` (2,960 in `exchange`) stay on the stack. With the
  FETCH line in the block, `literals` takes 64 bytes and Mail's read
  peaks at 5,264, so 1.5 times every peak fits the 10,240-byte slot, as
  the room asks. The QEMU test checks that margin after every job.
* Jobs follow each other without a pause: the data connection's handle
  is still closing when the next job connects, and a new connection
  takes it over.

What fits in the page an app lends, with the app's own memory from
`sizeof` on Xtensa:

| App | Own memory | Lent | Service leases | Left |
|---|---:|---:|---:|---:|
| Mail (`mail_t`) | 13,928 | 51,600 | one block, 13,584 | 38,016, room for a borrowed task stack |
| FTP (`ftp_t`) | 10,140 | 55,392 | the data connection, 24,272 | 31,120, room for a borrowed task stack |

Static memory, from `xtensa-esp32s3-elf-nm -S`:

| Buffer | Bytes | Holds |
|---|---:|---|
| `card.c` transfer | 140 | the open file, `/ftp/<name>` and the direction |
| `network.c` streams | 48 | the open streams, their fibers and whether each is a lease |
| `ram_card.c`, test only | 43,521 | the QEMU and host tests' FAT16 card, 80 usable clusters |

Mail's block, FTP's data connection and `direct_run`'s accounts block
(4,896) are leases, and the control connection is the room's.

Peaks with `s3_fiber_peak` in QEMU, next to the static sums:

| Fiber | Static | QEMU peak |
|---|---:|---:|
| Mail list | about 6,500 | 4,912 |
| Mail read, MIME to depth 5 | about 6,500 + 4 × 496 | 5,264 |
| Mail star | about 6,500 | 4,912 |
| Mail send | about 6,500 | 4,912 |
| FTP list, get, put, cut | about 8,100 | 5,552 |

[`test_svc_mail.c`](../tests/test_svc_mail.c) runs both on host fibers
under AddressSanitizer and UBSan against local IMAP, SMTP and FTP
servers with a per-run CA, and the FTP files on a RAM FAT16 card. Mail:
the list with flags and a size limit, encoded-word headers, reading
plain, quoted-printable, base64 with stray bytes and multipart bodies
read to depth 4 and not past it, IMAP literals, a star, a reply with
`In-Reply-To` and a base64 body, tagged `NO` and `BAD`, a cut greeting,
cut literals, a cut send, stalls on virtual time, cancellation, a wrong
password, offline and incomplete or missing account files. FTP: the
list, explicit and implicit TLS, get and put with sizes and dates
checked, `EPSV` replies with ports out of range or malformed, an
address field, a `227` reply, a refusal, a multi-line reply and a dead
data port, a data connection that is cut, sends too much, too little or
stays plain, stalls, `550` and `451` replies, a full card, a name that
already exists, a missing upload, bad paths, a removed card and
cancellation. The room: the Mail app's 51,600 bytes lent; with nothing
lent, Mail and FTP fail at once, before any connection; a recall in the middle of a download, during an upload
and while a message is read ends each with no file left, no lease out
and every connection closed; both work again once lent. All use made-up
`example.test` accounts. The client's clock runs in lockstep with the
servers (`tests/lockstep.c`, shared with the stream player's test), so
stalls, cancels and recalls land at the same virtual moment on a busy
host, and each request ends only once the server has read and answered
all the client left behind, such as the `DELE` it does not wait on. A
reset connection owes nothing, as Linux drops what it held;
`LOCKSTEP_RESET=1` makes the servers close with resets to try that on
any host. A request that hangs prints what each socket still waits for.

The QEMU test runs both after chat on the same image and hub, against
[scripted](../../../tests/device/svc_qemu/scripted.py) local IMAP, SMTP
and FTP servers: Mail lists, reads a message nested to depth 5, stars
and replies; FTP lists, gets a 6,000-byte file onto the RAM card, puts
a 3,000-byte one and has a download cut, each with a page lent that
comes back empty, and with no pause between jobs. The runner checks the logins,
each command, the files' hashes and dates, the rename after upload,
that the cut file is gone with its clusters, and close_notify on every
connection.

| Piece | Native version | Stand-in until later work |
|---|---|---|
| `file_start`, `file_piece`, `file_end` | [`card.c`](card.c) | |
| `transfer_nonce` | [`network.c`](network.c) | |
| `strtol` | `s3_strtol` | |
| `profile_load`, `profile_store` | [`accounts.c`](accounts.c) on the card | The host test keeps its own stand-in. |
| SD card | | The RAM card in the tests. The board passes its card through `blocks_*`. |

## Radio and Nami streams

The release's stream task (`play.c`)
is [`play.c`](play.c) here, on a service fiber. It keeps the release's
steps (Wi-Fi, connect, send, head, list, body), its redirects and
`.m3u`/`.pls` lists, ICY names, the 8 s stall limit, reconnect after a
drop and the release `player/` parsers. The native player
([`../playback.c`](../playback.c)) keeps the release's state machine,
the decoder and the output, and drives the source through `s3_live_t`:
open, close and quit go into a mailbox that the fiber reads between
waits, and the source's verdicts come back as `player_event_t`s, as the
release's queue carried them. The player gathers 12 KiB before it
starts and again after an underrun, as the sound task did, and skips
tags and garbage by the release's rules.

* A plain `http://` station is a TCP handle polled as the release
  polled its socket: it holds none of the room's TLS connections. An
  `https://` stream takes the room's connection, waiting in its line,
  and keeps it while it plays. The fiber reads only when
  `svc_conn_ready` says data or buffered plaintext is there, so it never
  sits in a read while the mailbox has news. That check is the one hook
  this added to the seam.
* The stream does not use the job layer's `interrupted()`: its 60 s
  belong to one request, not to a radio. The player's own stop ends a
  wait at once.
* The ring and the parser state are one lease on the page the open app
  lends. A recall when the app closes cancels the fiber, which gives
  everything back within a step and reports no memory. Before that,
  `s3_app_close` calls `play_end_app()` beside `connect_end_app()` and
  `chat_end_app()`, so the player stops the stream and Radio's
  speaker falls silent instead of breaking. A list of files on the card
  plays on. Unlike the release, a stream does not outlive its app.
* The services board registers the stream source in
  `svc_board_start` (`svc_play_start()`), so `os_play`, `os_play_album`
  and Nami's `play_*` calls reach it as in the release.
* `music_command` ([`music.c`](music.c)) is the release's, on the
  `play_*` calls of [`player.c`](player.c): Nami's paired browser plays
  a Subsonic album as the list of `"nami"`, with the compact ring. As in
  the release, a stream that ends is retried, so a track does not move
  on by itself.
* Album pictures ([`album_fetch.c`](album_fetch.c)) follow the
  release: one MusicBrainz search for the station's "Artist - Title"
  (built by the release's `album.c` from words only), the Cover Art
  Archive thumbnail through one redirect to archive.org, 4.5 s per wait
  and 20 s in all, a retry after a minute and then nothing until the
  title changes. The request names the release's User-Agent, which
  `svc_request_t.agent` now allows. The request and the picture are
  leases of the album fiber; the decoded 76 by 76 pixels (11,552 bytes)
  are held for the stream fiber (`svc_play_hold`) and go with the
  stream. A secure station keeps the one connection, so its titles get
  no picture.

What fits on the lent page, with the stream on the static task stack
(Xtensa sizes; the host build's leases are 16 bytes larger):

| App | Page lent | Ring | Stream lease | Left |
|---|---:|---:|---:|---|
| Radio | 60,288 | 16 KiB | 18,768 | 41,520: the album task's stack (10,240), its request (2,032), the pixels (11,552) and a picture of up to 17,696 bytes |
| Nami | 25,184 | 16 KiB | 18,768 | 6,416 |

While Nami's track streams, no Nami job fits beside it: a job needs the
borrowed stack (10,240) and the accounts block (4,896) on top of the
6,416 left, so the Portal's play controls and Nami's own requests fail
with `OS_FAILED_REQUEST` until the track stops. Nami's keys still pause
and step its list, as those calls need no job.

The release's 32 KiB ring (a 35,152-byte lease) fits above Radio, but
then no picture does: a station takes the largest ring that leaves
`SVC_PLAY_SPARE` (40,960) free, and the smallest, 8 KiB, where none
does. The host test plays an 8 KiB ring at 128 and 320 kbit/s with the
server's start-up burst and then exactly the stream's rate: no underrun
in 12 s at either.

Static memory: `play.c` 108 bytes (the mailbox, the ring's place and
the counters), `album_fetch.c` 156; the player's own buffers are
`playback.c`'s as before.

[`test_svc_play.c`](../tests/test_svc_play.c) runs the stream player
and the native player on host fibers under AddressSanitizer and UBSan
against a local server that paces the repository's test MP3s
(`tests/data/mp3`) by the client's virtual clock, plain and over TLS
1.3 with a per-run CA. The clock steps only when the server has read
all the client sent, has nothing due at that moment and all it wrote
has reached the client's socket, and a close by either side has been
seen, so a slow or busy host gets the same run. The speaker's samples are hashed and compared
with a reference decode. Cases: ICY names every 1,000 bytes written in
777-byte pieces, so names split across reads; no names, close-delimited;
chunked with names inside odd chunks; a relative redirect to an `.m3u`
list and on to the station; 404; a drop that plays out and reconnects;
a slow server (underruns, one connection); garbage (the player gives
up after 32 KiB); HTTPS; stop and a recall in the middle of a stream;
the 8 KiB ring at 128 and 320 kbit/s; nothing lent; Nami's album
through `music_command` (state, pause, resume, next, previous, stop,
and Radio's list not Nami's to control); and an album picture beside
the stream, with one too large for the page.

The QEMU test plays Nami's chosen track over TLS from the runner's
HTTPS server, with the signed Subsonic request checked, and a station
over plain HTTP from the runner's ICY server on port 80: six seconds of
the speaker's samples match the reference decode of the same stream on
the host, and the title is parsed. The QEMU image lends a 48 KiB page,
less than Radio's, so its station takes the 8 KiB ring. Radio, open as
the app that called `os_play`, then closes the way `s3_app_close` closes
it (`play_end_app()` and the recall): the stream fiber leaves, no lease
stays on the page and the player is silent. The stream fiber's
peak is 2,432 bytes of its 10,240. With `S3_QEMU_ICOUNT=4`, guest time
counts instructions: per second of 128 kbit/s audio the player
(decoding and resampling) runs 8.4 M instructions, about 3.5 % of a
240 MHz core at one instruction a cycle, and the service task with TCP
and the stream fiber 0.39 M, 0.16 %.

## GitHub and Docker

GitHub and Docker are the release
[`api.c`](../../../components/system/src/direct/api.c) behind
`direct.c`, compiled unchanged with the other direct files. They needed
no native code of their own: `fetch_url` in [`network.c`](network.c)
already sends GitHub's token and makes Docker's mutual TLS, and every
block they ask for is a lease.

* GitHub reads the inbox (open issues and pull requests, then the
  failed workflow runs with `actions=1`), an issue with its comments, a
  pull request's files and a run's jobs from `api.github.com`. The
  token goes in `Authorization: Bearer`, built on the worker's stack and
  wiped once sent. api.github.com chains to Sectigo Public Server
  Authentication Root E46, cross-signed by USERTrust ECC, both in the
  built-in roots.
* Docker lists containers, reads a container's last 60 log lines
  (multiplexed frames or a terminal's raw stream) and starts, stops or
  restarts one with an empty POST, on port 2376 or the profile's own.
  Only the CA in `dockN.ca` is trusted, by name or by IP address, and
  the client certificate in `dockN.crt` with its RSA or P-256 key in
  `dockN.key` is shown to the daemon.
* The release reads each Docker file into 3,072 bytes. An RSA-4096 key
  in PEM is about 3,270 bytes, so it is unconfigured there and here.
  RSA-2048 and RSA-3072 keys fit.
* A response head is read line by line through the connection's 2,048
  bytes ([The seam](#the-seam)) and has at most 32,768 bytes. Of a longer
  line only the start is kept. The release had no such limit.

What one job takes of the page the app lends, with `sizeof` on Xtensa:

| App | Own memory | Lent | Leases at once | Left |
|---|---:|---:|---|---:|
| GitHub (`hub_t`) | 15,208 | 50,320 | the job with an 8 KiB answer, the accounts (4,896), the reader with two 4 KiB strings (9,600): about 22,800 | about 27,500 |
| Docker (`docker_t`) | 13,864 | 51,664 | the job with a 6 KiB answer, the accounts, the reader with two 512-byte strings (2,432), the PEM files (9,216): about 22,800 | about 28,800 |

Both leave room for a borrowed task stack. Nothing of either is static.

[`test_svc_github.c`](../tests/test_svc_github.c) runs both on host
fibers under AddressSanitizer and UBSan, each in the page its app
leaves, against two local OpenSSL servers: one for the GitHub REST API
with a CA made for each run, and a Docker daemon with a CA of its own
that refuses a client without a certificate it signed. GitHub: the
inbox with a pull request and a failed run, a second profile without a
token or actions, the index wrapping over profiles, runs failing while
issues load, 25 of a page of 30, rows left out when the answer is
full, an issue with comments, a title for an empty body, a body
clipped to the reader's 4 KiB and to the answer, a diff and an empty
one, a run's jobs, refused kinds and ids, 401, 403, 404, 409, 410, 422,
500 and 503, a redirect not followed, a wrong and a missing token,
broken, cut and HTML bodies, a length over 2 MiB, 2 MiB without a
length, a head like the API's and one over 2,048 bytes, a stall on
virtual time, cancellation, offline and bad account files. Docker: the
list over TLS 1.3 with an RSA-3072 client and over TLS 1.2 with a P-256
client from `dock2.*` to a dotted address on another port, 28 of 30
containers, a short id skipped, rows left out when the answer is full,
multiplexed and chunked logs, raw logs, logs over the limit, start,
stop and restart with 204, 304, 401, 403, 404, 409 and 500, refused
controls and ids, each file missing or not PEM, an encrypted key, the
key of another certificate, an RSA-4096 key, a daemon from another CA,
a client from another CA, a name the daemon's certificate lacks, a
public host, broken and oversized lists, cancellation, offline and bad
account files. With nothing lent both fail before any connection. The
client's clock runs in lockstep with the servers, as in the mail test,
and each case ends once the server has finished with every connection,
so the counts of one case never carry into the next. A client with
64 KiB or more still to read does not wait for the rest, as with the
2 MiB of padding.

The QEMU test runs both after the radio stream through `os_request` and
`os_response`, each with 48 KiB lent, less than either app leaves.
GitHub reads the inbox, an issue with comments, a diff and a run's
jobs from the runner's HTTPS server as `api.github.com`. Docker lists,
reads logs and restarts a container on a daemon at the forward address,
port 2376, with a certificate for that address from a CA made for each
build. The daemon is Python's `ssl` with `CERT_REQUIRED`, and the card
holds the build's `dock1.ca`, `dock1.crt` and an RSA-3072 `dock1.key`.
The runner checks every request line, the token, the client's name on
each Docker connection, the empty POST, the answers and close_notify.

| Fiber | QEMU peak |
|---|---:|
| GitHub inbox, issue, diff and jobs | 4,768 |
| Docker list, with the RSA-3072 signature | 5,312 |
| Docker logs and restart | 5,280 |

All are below two thirds of the 10,240-byte slot. The release asks
14,336 for the direct services.

## SSH

[`ssh.c`](ssh.c) is the release `ssh_request` on SumiOS's own client in
[`../ssh`](../ssh), with no libssh. Same checks, results and answer as the
release: one exec channel, the command at most 512 bytes on one line, no
agent, forwarding or shell. It logs in with a password or an Ed25519 key.
The host key must match the profile's OpenSSH `SHA256:` pin before either
is used.

* **Transport.** Written from RFC 4253, 4252, 4254, 8731, 8709, 8332
  and 5656 and OpenSSH's notes on chacha20-poly1305 and AES-GCM.
  Offered: `curve25519-sha256`, `curve25519-sha256@libssh.org` and
  `ecdh-sha2-nistp256`; `ssh-ed25519`, `ecdsa-sha2-nistp256`,
  `rsa-sha2-512` and `rsa-sha2-256` host keys (RSA 2048 to 4096 bits);
  `chacha20-poly1305@openssh.com`, `aes128-gcm@openssh.com` and
  `aes256-gcm@openssh.com`; no compression. Anything else is refused,
  and so is a server without strict kex (`kex-strict-s-v00@openssh.com`,
  against Terrapin): before NEWKEYS only kex messages pass, and both
  sequence numbers restart at zero after it.
* **Host key.** The server's signature on the exchange hash is always
  verified, then the fingerprint is compared with the pin, as libssh
  does in connect. A bad signature fails the request, a wrong pin
  denies it. Ed25519 verification ([`ed25519.c`](../ssh/ed25519.c)) runs
  on the X25519 field arithmetic of the TLS client, cofactorless as in
  OpenSSH, and refuses S at or above L and non-canonical keys.
* **Login key.** `publickey` with `ssh-ed25519`, signed in the first
  request, as there is one key to try. A profile with a key never sends its
  password: when the server refuses the key, or the file is missing, the
  request is denied. The key is in the room's lease for the length of the
  connection and wiped after it. Signing works the public key out of the seed
  and refuses a file whose halves do not belong together.
* **Constant time.** Signing doubles and adds for every bit and selects with
  masks. [`ssh_time.py`](../tests/ssh_time.py) runs the code compiled for the
  chip and compares every instruction and address for 16 keys. The compiler had
  made branches of the 64-bit carries in the X25519 field and in SHA-512, which
  TLS and WireGuard share, so both now add in 32 bits. It counts 54 million
  instructions for a signature. Nobody has measured the time on a device.
* **Sizes.** A packet up to 4,096 bytes, length and tag included, is
  accepted. OpenSSH's largest before the channel is its KEXINIT, about
  1,700 bytes; a KEX reply with a 4096-bit RSA key is about 1,150. RFC
  4253 asks for 35,000: a server that sends more, such as a login banner
  over about 4 KiB, is refused. Sent packets are at most 1,536 bytes, so
  a user and password over about 1.4 KiB are denied. The channel's
  window is the room left in the answer and its maximum packet 2,048,
  so the server never sends more than fits.
* **Messages.** IGNORE, DEBUG, ext-info and banners are skipped; global
  and channel requests that want a reply are refused; window adjusts,
  exit-status, exit-signal, EOF and close are read. A rekey, an unknown
  message or data past the window ends the request.
* **Time.** Up to the command, each wait has the release's 9 s. Then the
  output is awaited until the job's 60 s are up, checked every second,
  as the release polls. Key exchange and signatures yield between
  budgets, so other tasks run.
* **Memory.** The client's state, 7,336 bytes with both packet buffers,
  and the login key's 64 are one lease on the page the app lends; with
  none lent the request fails before any connection. The connection is the room's. No new
  static buffer: the pin adds 224 bytes of `civil.c` notices to the
  packaged board's BSS and nothing else. Text: `ssh/ssh.c` 8,493,
  `ssh/ed25519.c` 4,375, `ssh/packet.c` 939, `ssh/key.c` 355,
  `ssh/keyfile.c` 1,147, `svc/ssh.c` 789. The whole SSH fiber peaked at
  2,336 bytes in QEMU before the login with a key was added.

Tests:

* [`test_ssh_crypto.c`](../tests/test_ssh_crypto.c): RFC 8032 and RFC
  8439 vectors, fresh keys and messages both ways against OpenSSL, and
  flipped bits refused.
* [`test_ssh.c`](../tests/test_ssh.c) runs the client against a
  scripted server on OpenSSL: 36 kex, host key and cipher sets, packets
  byte for byte against OpenSSL, the fingerprint against `ssh-keygen`,
  logins, answer limits, a failing command, the extra messages OpenSSH
  sends, and one break at a time: a flipped signature byte, a changed
  exchange hash, `ssh-rsa` named for `rsa-sha2-512`, a 1024-bit RSA key,
  a flipped ciphertext byte, sequence numbers kept across NEWKEYS, a
  skipped GCM nonce, no strict kex, IGNORE before or inside the key
  exchange, no common algorithm, a guessed kex packet, a packet over the
  limit, a rekey, an unknown message and data past the window. Each is
  refused before any password unless it comes after the login.
* [`test_svc_ssh.c`](../tests/test_svc_ssh.c) runs the release
  `direct.c` and `ssh.c` on host fibers: results, a wrong pin with no
  password sent, a wrong password, refusals, 20 s of silence, a cancel
  in the middle of the output and no page lent.
* `make test-s3-ssh-interop` runs the client against OpenSSH's `sshd`
  started unprivileged on 127.0.0.1 with its own keys: every host key
  with every cipher, all three kex, a wrong pin, a wrong password, an
  unknown user, output over the limit on stdout and stderr, and a
  command that exits 3 or is killed. An unprivileged `sshd` logs in only
  the user who runs it and checks no password, so logins that must
  succeed use a key: one made from a seed as on the device, and one that
  `ssh-keygen` wrote and the client imported. Passwords are checked as
  refusals. A key that the server does not know is refused with no password
  after it, and files of `ssh-keygen` with RSA, ECDSA or a password are
  refused with their reason.
* [`test_ssh_key.c`](../tests/test_ssh_key.c): the names of keys against
  OpenSSL's base64, and key files that are cut or changed at every byte.
* `make test-s3-ssh-time` is the check of constant time above. It skips without
  the Xtensa compiler.
* The [QEMU test](../../../tests/device/svc_qemu/run.py) runs SSH jobs
  through `os_request` and `os_response` against the same kind of
  `sshd` through the hub: a command, an answer cut at 4,096, a failing
  command, a wrong pin and a wrong password, with `sshd`'s log checked.

## VPN

[`vpn.c`](vpn.c) is the release `vpn.h` on SumiOS's own WireGuard in
[`../wg`](../wg). The release's `components/system/src/vpn.c` (the
`os_vpn_*` calls), `wg_profile.c`, `wg_transport.c` and `openvpn.c`
compile unchanged; only the session underneath is new.

* **Profile.** The system reads `/vpn/wg0.conf` itself: the card's
  private mode now sees the folder `vpn` under its own three letters,
  never under a short alias or with trailing dots, and apps still see
  none of it. At most 4,096 bytes, parsed by the release's `wg_parse`
  on the task's stack, then wiped. Keys are decoded only for
  `wg_start`, which copies them; every other copy is wiped before the
  task ends. The app never sees the file or a key.
* **Start.** A service task holds Wi-Fi until the attempt or the session
  ends, waits for the link and the SNTP clock (TAI64N needs the date),
  resolves the endpoint through the port's
  resolver, refuses AllowedIPs that overlap the service link's network,
  an interface address on it and an endpoint inside AllowedIPs
  (`wg_route_ok`, as the release),
  then attaches a tunnel link with the interface address. The task then
  ends: the session runs in the network step, so it lives on after the
  app closes, until `os_vpn_disconnect`.
* **Packets.** The tunnel is a layer-3 link of the [IP stack](../ip/README.md)
  with an MTU of 1,420 (TCP MSS 1,380). Packets to AllowedIPs are sealed
  in place in the driver's frame and sent with `ip_udp_commit`;
  received data is opened in place, then its source must be inside
  AllowedIPs and its destination our address before `ip_deliver`.
  Packets sent before there is a session are dropped and start a
  handshake; TCP resends them.
* **Engine.** Noise_IKpsk2 in both roles, mac1, mac2 with a cookie from
  a cookie reply (XChaCha20-Poly1305), TAI64N that only grows, a 128-
  counter replay window, and the timers of the whitepaper's section 6:
  Rekey-Timeout retries with jitter for Rekey-Attempt-Time, passive and
  persistent keepalives, a new handshake after unanswered data,
  rekeying, Reject-After-Time and the key wipe. X25519 is the TLS client's
  stepped ladder, 32 of 510 steps a scheduler turn, so a handshake
  (four multiplications as initiator) never holds the network.
* **Status.** The release's states: starting, connected with the
  interface address and one peer, a timeout 30 s without a session (the
  release's `wg_progress`), no network when the link drops, an invalid
  profile, unsupported routes.
* **Pause.** An app that takes the memory of the services
  ([arena.h](../arena.h)) has the tunnel paused and resumed
  ([vpn.h](vpn.h)). `svc_vpn_pause` remembers the mode of a tunnel that
  is up or starting and closes it. `svc_vpn_resume` starts it again,
  which reads the profile from the card again, and holds the task pool
  for every function but the VPN's own, so that no new task sends a
  request beside the tunnel. The hold ends when the tunnel is connected,
  when the user disconnects, when the start or the session ends with an
  error, or when the start is refused at once. After an error the pool is
  open without a tunnel, and requests go out as they do after a lost
  tunnel.
* **OpenVPN** gets the release's profile check (`vpn_openvpn_profile`)
  on a 16 KiB lease of the page the app lends, then reports that the
  protocol is not supported, as the release does. With no page lent it
  reports no memory.
* **Memory.** One static block of 1,240 bytes (`v`: the 1,112-byte
  engine with three keypairs, the handshake and the cookie, the tunnel
  link and the outer socket) in the services image. It cannot be a
  lease: the tunnel must outlive the app that started it, and the room
  belongs to the open app. The packaged board does not link the VPN yet
  (no pinned app imports it), so its BSS grows by 16 bytes (the network
  hook and the tunnel pointer, aligned) and its text by 192. Text:
  `wg/wg.c` 6,652, `wg/blake2s.c` 2,065, `svc/vpn.c` 2,854, the
  release's `wg_profile.c` 1,707, `openvpn.c` 2,586, `vpn.c` 330 and
  `wg_transport.c` 122. Stack: `setup`'s frame is 5,200 bytes (the
  profile text) on a 10,240-byte service task, `wg_tick`'s 384 in the
  network step.

Differences from the release, which runs microlink's WireGuard on lwIP:
Tailscale reports unsupported; nothing is queued before the first
session; the replay window is 128 counters; as a
client it never sends cookie replies itself; the start waits for SNTP;
the disconnect is immediate.

Tailscale would need its control client (Noise over HTTPS, the
`ts2021` protocol, node and machine keys kept in the system), the
network map parser, many peers with per-peer AllowedIPs, DERP relays
over TLS, disco and STUN for direct paths, and tens of KiB of RAM for
peers and buffers: a separate project.

Tests:

* [`test_wg.c`](../tests/test_wg.c): BLAKE2s against RFC 7693
  appendices B and E and OpenSSL, HMAC and the KDF against OpenSSL,
  HChaCha20 against draft-irtf-cfrg-xchacha-03, then both roles against
  [`wg_peer.c`](../tests/wg_peer.c), a peer written on OpenSSL 3 alone:
  every byte of each handshake message flipped (also with mac1 made
  valid again), wrong static and pre-shared keys, a replayed
  initiation, an old timestamp, a flood, a low-order point, data
  replayed, behind the window or truncated, the cookie reply and mac2,
  and the timers. No public Noise_IKpsk2 vector for this suite was
  found, so the handshake is checked against that independent peer.
* [`wg_interop.py`](../tests/wg_interop.py) (`make test-s3-wg-interop`)
  runs the unchanged engine, behind one UDP socket in
  [`wg_try.c`](../tests/wg_try.c), against a WireGuard we did not write.
  The peer is the Linux kernel's, in a network namespace of its own. That
  needs root, `wg` and Python 3.12, and the test skips without them; on
  GitHub it runs in `wireguard.yml`, where a missing part is a failure. `--peer COMMAND` takes a peer in user space instead.
  Fresh keys every run, and these cases:
  * either side starts, with and without a pre-shared key; ping and UDP
    echo both ways with 0, 1, 15, 16, 17 and 1,392 bytes;
  * a wrong key on either side and a wrong pre-shared key: no session
    and no data, whoever starts;
  * data sent twice arrives once; truncated and damaged data is dropped,
    both ways, and the session goes on;
  * our UDP port changes and the peer follows;
  * each handshake message and the first data message lost once, in both
    roles;
  * a cookie reply from a peer under load, and the mac2 made from it:
    only with `--peer`, or with `--load` against the kernel. Whether a
    flood fills the kernel's queue every time is not shown yet, so GitHub
    runs without it;
  * a session of each role kept busy past 120 s: a new handshake and no
    echo lost. `--quick` leaves this one out.

  It does not cover the Xtensa build, [`vpn.c`](vpn.c) (the profile, the
  routes, the status) or the [IP stack](../ip/README.md): `wg_try` has its
  own few lines of IPv4 and runs on the host. Nor does it cover a real
  network between the two sides, or a session that ages past 180 s.
* [`test_ip_core.c`](../tests/test_ip_core.c) checks the tunnel link,
  [`test_files.c`](../tests/test_files.c) the profile reader.
* The [QEMU test](../../../tests/device/svc_qemu/run.py) brings the
  tunnel up through the hub against a server built from the same kind of
  OpenSSL code: no profile, the handshake, the first keepalive, the
  server's ping answered, a UDP echo through the tunnel and a disconnect
  that removes the link, with the server's log checked.

## Porting the other services

Stack is the service's own deepest path from `-fstack-usage` of the
release build, plus the native seam above. These are static sums. Calls
through function pointers are added by hand. Measure the peak on the
chip before fixing a size.

| Service | Release task | Needs beyond the seam | Stack | What to change |
|---|---|---|---:|---|
| `direct.c` and `connect.c` | services, 14,336 | `xTaskCreatePinnedToCore`, `vTaskDelete`, `vTaskDelay`, critical sections, `esp_timer` deadline, `esp_random`, atomics, `wifi_*`, `radio_room`, calloc of 4,896 and 4,096 | 112 before a service, 3,360 for a Portal save | Shim `esp_timer_get_time` with fiber time. A static allocator for the job and profile buffers. |
| `api.c` | services | calloc 1,404 plus up to 8 KiB, malloc 16,384 for covers, `play_*` through `music_command`, `album_jpeg` | 1,984 + 4,880 = 6,900; 6,272 in QEMU | Ported for Nami, GitHub and Docker (see above). `music_command` is [`music.c`](music.c) on the native player. Moving `url[1100]` out of `nami` saves 1 KiB. |
| `feeds.c` | services | none | 1,568 + 4,880 = 6,450; 5,856 in QEMU | Ported (see above). `feed_t` (1,412) can leave the stack. |
| `ftp.c` | services | `transfer_nonce`, card `file_*` on FAT, a second connection | 5,008 under `command`, 3,104 + 3,070 at the upgrade; 5,552 in QEMU | Ported (see [Mail and FTP](#mail-and-ftp)). The data connection is a lease. `buf[2048]` stays on the stack. |
| `mail.c` | services | malloc 3,073 or 12,289, `strtol` | 4,864 + 2,910 = 7,780, recursion in `mime` to depth 5; 5,264 in QEMU | Ported (see [Mail and FTP](#mail-and-ftp)). The block is a lease and holds `meta` too. `inbox_t` stays on the stack. |
| `card.c` | services or callers | FatFs, `files_*`, calloc 760, `localtime_r` in `get_fattime` | 3,250 plus the SD driver | FTP's part is [`card.c`](card.c) on the native FAT. The rest stays with the release. |
| `ssh.c` | services, 20,480 | libssh: sockets, `poll`, `getaddrinfo`, pthread mutexes, `fopen`/`stat`, time, about 100 mbedTLS symbols, heap | 2,336 in QEMU | Done: [our own client](#ssh), its state a lease, key exchange yielding. |
| `chat.c` | chat, 9,216 | `esp_http_client` POST with a body, Content-Type and Authorization, plain `http://` for local servers, short read timeouts, `esp_timer`, atomics, calloc 5,608 | 784 + 3,400 = 4,200; 3,648 in QEMU | Ported as [`chat.c`](chat.c) on `svc_http_open` (see above). |
| `play.c` | stream, 7,168 | non-blocking lwIP sockets, `select`, async DNS through `tcpip_api_call`, `esp_tls` on an fd, static queues, `heap_caps` for 22,448 plus a 16 or 32 KiB ring | 1,776 own, about 4,700 with a stream; 2,432 in QEMU | Done: [`play.c`](#radio-and-nami-streams) with the sound task's part in `../playback.c`. |
| `album_fetch.c` | album, 9,216 | `esp_http_client` with a header callback for Location, manual redirects, `radio_room`, image buffer of 32 KiB | 976 + 4,080 = 5,060; about 3,700 native | Done: [`album_fetch.c`](#radio-and-nami-streams) on `svc_http_open` and `svc_http_redirect`. |
| `web_store.c` and `store.c` | portal 3,072, store 8,192 | `download`, FatFs in `store.c` | 2,144 own, 224 + 4,080 at `download` | Done: [`app_store.c`](#store) and the [installer](../card/install.h) that it shares with the Portal. |
| `update.c` | update, 8,192 | `download` three times, NVS, `esp_ota_*`, `esp_partition_*`, `esp_app_get_description`, PSA SHA-256 and P-256, `heap_caps` 9,504, `vTaskDelay`, battery, `play_stop` | 944 + 4,080 + 160, about 5,200; verification about 3,600 | Done online: [`system_update.c`](#store-and-system-updates), 6,672 measured. Card updates stay in the [native update](../update/README.md) reader. |
| `download.c` (radio) | caller's task | `esp_http_client`, certificate bundle, `radio_room` | 4,080 | Replaced by [`download.c`](download.c). |

Long computations that never park starve the other tasks: P-256
verification, update hashing, JPEG decoding and long FAT loops. Add yields there before relying on audio.
