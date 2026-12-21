# Network services on fibers

The release services are blocking C code that runs in FreeRTOS tasks.
This folder lets the same code run on the native build. Each service
gets a [fiber](../fiber.h) with its own stack. A blocking network call
parks the fiber. The scheduler resumes it when the connection is ready,
a deadline passes or the fiber is cancelled. The service files compile
unchanged or nearly so.

**Nothing here is linked into a native image yet.** `make s3` compiles
every file for Xtensa as objects only. The host tests run the whole path
against a local server. There is no Wi-Fi or Internet route on the
device, so no service can reach a server from it today.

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
table to 127.0.0.1. The native stack provides a small adapter.

## The seam

[`network.c`](network.c) and [`download.c`](download.c) implement
`fetch_url`, `stream_open`, `stream_secure`, `stream_read`,
`stream_write`, `stream_close`, `subsonic_token`, `transfer_nonce` and
`download` with the release signatures and results.

* [`conn.c`](conn.c) runs TCP and the [TLS client](../tls/README.md)
  from the fiber. Key exchange, signatures and path checks yield between
  budgets. The TLS data callback only
  records where the plaintext is. The HTTP parser and the service's sink
  run after `tls_read` returns. A TLS stream ends cleanly only with
  close_notify. A bare TCP close is an error.
* Every wait parks, even when data is already there. A long transfer
  lets the other tasks run once per piece.
* [`http.c`](http.c) is an HTTP/1.1 client from
  [RFC 9110](https://www.rfc-editor.org/rfc/rfc9110.html) and
  [RFC 9112](https://www.rfc-editor.org/rfc/rfc9112.html). It sends GET or
  POST with Host, User-Agent, `Accept-Encoding: identity` and
  `Connection: close`. It reads Content-Length, chunked and
  close-delimited bodies, skips 1xx responses and drops trailers. The
  status line and fields must fit in 2,048 bytes. Line folding,
  conflicting lengths and codings other than chunked are refused.
* Redirects keep the scheme. Absolute, scheme-relative, absolute-path
  and relative Location values are resolved. A 303, and a 301 or 302
  after POST, becomes a GET. `download` follows up to five, all HTTPS,
  inside one deadline. `fetch_url` follows none, as in the release.
* Trust is one function, `svc_trust` in [`trust.c`](trust.c). Every
  host is checked against the built-in Mozilla roots with path building.
  A request that brings its own CA and client certificate trusts that CA
  alone. It refuses all hosts until the clock is set. The host tests add
  their per-run CA only in a build with `SVC_TEST_TRUST`.
* [`md5.c`](md5.c) is MD5 from [RFC 1321](https://www.rfc-editor.org/rfc/rfc1321.html)
  for the Subsonic token. The ROM's MD5 is not in the allowed ROM list.
* Docker uses mutual TLS. `fetch_url` loads `dockN.ca`, `dockN.crt`
  and `dockN.key` as the release does, decodes the PEM in place and
  trusts only that CA. A missing file gives `OS_UNCONFIGURED`. An
  encrypted key or broken PEM gives `OS_FAILED_REQUEST` before any
  connection. The three 3 KiB buffers are static, so one Docker request
  runs at a time. A request with a client certificate follows no
  redirect.
* [`tasks.c`](tasks.c) and [`compat/`](compat) map `xTaskCreatePinnedToCore`,
  `vTaskDelete`, `vTaskDelay`, critical sections and NVS onto fibers.
  Critical sections are empty, because nothing runs between two parks.
  The pool has two 10 KiB slots by default. A larger stack request fails.

Platform hooks: `svc_random`, `svc_utc` and `interrupted()`. Outside a
fiber every wait fails at once.

## Memory and size

Built with the native flags (`-Os`, Xtensa GCC 15.2). Sizes are from
`xtensa-esp32s3-elf-size`, text including literals and constants.

| File | Text | BSS |
|---|---:|---:|
| `fiber.c` | 927 | 12 |
| `fiber_s3.S` | 110 | 0 |
| `svc/conn.c` | 1,588 | 48,544 |
| `svc/http.c` | 4,261 | 0 |
| `svc/network.c` | 1,400 | 9,217 |
| `svc/download.c` | 371 | 0 |
| `svc/md5.c` | 799 | 0 |
| `svc/trust.c` | 81 | 0 |
| `svc/tasks.c` | 412 | 20,608 |

Each connection takes 24,272 bytes, mostly the TLS record buffer.
`network.c` keeps 9 KiB for the Docker PEM files. There
are two, for FTP's control and data connections. Set `SVC_CONNECTIONS`,
`SVC_TASKS` and `SVC_TASK_STACK` to change the pools.

Stack from `-fstack-usage` (see `build/s3/svc/*.su`), above the caller:

| Call | Deepest path | Bytes |
|---|---|---:|
| `download` | handshake, `tls_read` | 4,080 |
| `download` | body, `tls_read` | 3,950 |
| `fetch_url` | handshake, `tls_read` | 4,880 |
| `stream_open`, `stream_secure` | handshake, `tls_read` | 3,070 |
| `stream_read` | `tls_read` | 2,910 |
| any wait | `s3_fiber_park` and the spill chain | 370 |

These were measured with the TLS 1.3-only client, whose `tls_read`
took 2,848. The current client peaks lower, at 2,544 in `tls_poll` and
2,416 in `tls_read`, so the figures still bound it. Sinks run on top of the `download` frame
(688) or the `fetch_url` frame (1,488).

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
refused redirects to HTTP, a redirect loop, a 2,100-byte header field, a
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

On Xtensa the Weather files only compile. The shim provides tasks and
NVS. A device build still needs `malloc` (one 672-byte reader),
`strtod`, `lround` and `snprintf`, an NVS adapter on the native store and
the `wifi_*`, `settings_current` and `keyboard_wake` calls.

## Porting the other services

Stack is the service's own deepest path from `-fstack-usage` of the
release build, plus the native seam above. These are static sums. Calls
through function pointers are added by hand. Measure the peak on the
chip before fixing a size.

| Service | Release task | Needs beyond the seam | Stack | What to change |
|---|---|---|---:|---|
| `direct.c` and `connect.c` | services, 14,336 | `xTaskCreatePinnedToCore`, `vTaskDelete`, `vTaskDelay`, critical sections, `esp_timer` deadline, `esp_random`, atomics, `wifi_*`, `radio_room`, calloc of 4,896 and 4,096 | 112 before a service, 3,360 for a Portal save | Shim `esp_timer_get_time` with fiber time. A static allocator for the job and profile buffers. |
| `api.c` | services | calloc 1,404 plus up to 8 KiB, malloc 16,384 for covers, `play_*` through `music_command`, `album_jpeg` | 1,984 + 4,880 = 6,900 | Nothing structural. Moving `url[1100]` out of `nami` saves 1 KiB. |
| `feeds.c` | services | none | 1,568 + 4,880 = 6,450 | Nothing. `feed_t` (1,412) can leave the stack. |
| `ftp.c` | services | `transfer_nonce`, card `file_*` on FAT | 5,008 under `command`, 3,104 + 3,070 at the upgrade | Native FAT from `card/` behind `file_*`. `buf[2048]` can leave the stack. |
| `mail.c` | services | malloc 3,073 or 12,289, `strtol` | 4,864 + 2,910 = 7,780, recursion in `mime` to depth 5 | The deepest. Move `inbox_t` and `meta` to static memory or give it 10 KiB. |
| `card.c` | services or callers | FatFs, `files_*`, calloc 760, `localtime_r` in `get_fattime` | 3,250 plus the SD driver | No network. Map onto the native FAT and civil time. |
| `ssh.c` | services, 20,480 | libssh: sockets, `poll`, `getaddrinfo`, pthread mutexes, `fopen`/`stat`, time, about 100 mbedTLS symbols, heap | about 12,200 (ed25519 8,864 alone) | The largest job. A socket and poll shim over the transport, or a new client. 16 KiB at least. Key exchange runs long without yielding. |
| `chat.c` | chat, 9,216 | `esp_http_client` POST with a body, Content-Type and Authorization, plain `http://` for local servers, short read timeouts, `esp_timer`, atomics, calloc 5,608 | 784 + 3,400 = 4,200 | Call `svc_http_open` directly: it takes a body, fields and `http://`. Short waits become the request timeout. |
| `play.c` | stream, 7,168 | non-blocking lwIP sockets, `select`, async DNS through `tcpip_api_call`, `esp_tls` on an fd, static queues, `heap_caps` for 22,448 plus a 16 or 32 KiB ring | 1,776 own, about 4,700 with a stream | Keep the state machine. Use `stream_*` with a readiness check (`svc_tcp_status` and buffered plaintext). The queue becomes a fiber mailbox. |
| `album_fetch.c` | album, 9,216 | `esp_http_client` with a header callback for Location, manual redirects, `radio_room`, image buffer of 32 KiB | 976 + 4,080 = 5,060 | Use `svc_http_open` and `svc_http_redirect`, which expose the status and Location. |
| `web_store.c` and `store.c` | portal 3,072, store 8,192 | `download`, FatFs in `store.c` | 2,144 own, 224 + 4,080 at `download` | `store.c`'s worker becomes a fiber. `web_store.c` has no network. |
| `update.c` | update, 8,192 | `download` three times, NVS, `esp_ota_*`, `esp_partition_*`, `esp_app_get_description`, PSA SHA-256 and P-256, `heap_caps` 9,504, `vTaskDelay`, battery, `play_stop` | 944 + 4,080 + 160, about 5,200; verification about 3,600 | Native A/B slots and the [native update](../update/README.md) verifier. Yield during hashing. |
| `download.c` (radio) | caller's task | `esp_http_client`, certificate bundle, `radio_room` | 4,080 | Replaced by [`download.c`](download.c). |

Long computations that never park starve the other tasks: SSH key
exchange, P-256 verification, update hashing, JPEG decoding and long
FAT loops. Add yields there before relying on audio.
