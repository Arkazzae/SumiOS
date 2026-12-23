# Espressif's closed radio drivers

The parts that let Espressif's own Wi-Fi library run in this system, without
ESP-IDF and without FreeRTOS. So far the driver starts, looks for networks once
without sending and stops. A build with `S3_VENDOR_JOIN=1` also has what
joins a WPA2 or WPA3 network, tested on the host alone: see
[wpa/README.md](wpa/README.md). Nothing of it is in the product: `S3_VENDOR_ON`
in `on.h` is 0, and the system's own radio code has other switches.

## How it works

The library wants tasks that interrupt each other. The system has none: it is
one cooperative scheduler on CPU0. So the library gets CPU1 to itself, with a
small preemptive kernel, a heap of its own and its own vectors. The rest of the
system is never interrupted by it, and a fault on CPU1 stops CPU1 alone.

| File | What it does |
|---|---|
| `kernel.c` | tasks, queues, semaphores, mutexes, event groups, timers |
| `heap.c` | the driver's memory, which cannot grow |
| `port_s3.S`, `port_s3.c` | CPU1: start, stop, vectors, task switch, interrupts, faults, and its registers when CPU0 asks where it is |
| `osi.c`, `wifi_abi.h` | the table of functions that the library calls |
| `radio.c` | the modem's supply and clocks, the start of the PHY, the lock on the transmitter |
| `parts.c` | empty functions in place of the parts left out: access point, Wi-Fi Aware, distance measurement |
| `station.c` | start, one passive scan, stop |
| `mute.c` | this stage only listens: the call that starts a transmission ends here |
| `wpa/` | the keys of WPA2 and WPA3: Espressif's wpa_supplicant on our cryptography |
| `abi_check.c` | stops the build if Espressif's headers say something else than `wifi_abi.h` |
| `libs.json`, `fetch.py` | the libraries by commit and SHA-256 |

What the library logs is dropped unread, and it gets no storage. `station.h`
gives a channel and a level for each network, never a name or an address.

## The modem's clocks

ESP-IDF opens every clock of the modem as it starts the chip, in
`esp_system`, and its drivers count on that without a word. A reset of the
chip leaves some of them closed. Then the MAC takes no write, and the library
waits for it in `hal_init` for ever, with no time limit and no message. So
`vr_supply` opens them all before anything else touches the modem.

## The libraries

They are not in this repository. `make s3-vendor` fetches them from Espressif's
public repositories into `build/vendor`, takes only files with the right
SHA-256, and links the driver by itself. `S3_VENDOR_FROM=folder` copies them
from an ESP-IDF 6.1.1 checkout instead. They come under Apache 2.0, and its
text is fetched with them. An image that holds them needs that text among its
notices.

The sources of wpa_supplicant are fetched the same way, under the BSD licence in
their `README.txt`. An image that can join needs that text too.

What came from the network stays in `.cache/vendor`, by hash, so the next build
needs no network. `make clean` leaves it alone.

## Tests

| Command | What it shows |
|---|---|
| `make test` | the kernel, the heap, the table of functions and the modem's clocks on the host, and that the product holds nothing of this folder |
| `make test-s3-vendor-mutants` | that these tests fail when a rule is broken |
| `make test-s3-vendor-port` | the task switch as compiled, in a model of the CPU, with interrupts after every few instructions |
| `make test-s3-vendor-port-mutants` | that this test fails when a line of the switch is missing |
| `make s3-vendor` | that the driver links, and that this image cannot send, join a network or write to the flash |
| `make s3-vendor S3_VENDOR_JOIN=1` | the same with joining, and that this image cannot open a network, send a frame by hand or write to the flash |

`tests/vendor_quiet.py` guards the switch. The boot ROM's radio code stays
forbidden to all of our own code. In the driver's link only an object of the
pinned libraries may use it.

## Still missing

- The frames between the driver and `ip/`.
- The handshake that parks CPU1 while CPU0 writes to the flash.
- A lock on the analog bus between CPU1 and the battery's converter.
- Its place in the RAM plan.
