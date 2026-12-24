# Espressif's closed radio drivers

The parts that let Espressif's own Wi-Fi and Bluetooth libraries run in this
system, without ESP-IDF and without FreeRTOS. So far the Wi-Fi driver starts,
looks for networks once without sending and stops. The Bluetooth controller has
run in a CPU model only. Nothing of it is in the product: `S3_VENDOR_ON` in
`on.h` is 0, and the system's own radio code has other switches.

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
| `abi_check.c` | stops the build if Espressif's headers say something else than `wifi_abi.h` |
| `libs.json`, `fetch.py` | the libraries by commit and SHA-256 |

What the library logs is dropped unread, and it gets no storage. `station.h`
gives a channel and a level for each network, never a name or an address.

## The modem's clocks

ESP-IDF opens every clock of the modem as it starts the chip, in
`esp_system`, and its drivers count on that without a word. A reset of the
chip leaves some of them closed. Then the MAC takes no write, and the library
waits for it in `hal_init` for ever, with no time limit and no message. The
Bluetooth controller's own registers are behind such a clock too. So `vr_supply`
opens them all, for either driver, before anything else touches the modem.

## Bluetooth

Espressif's library is the controller, the part below HCI. Above it stays our
own host in `ble/`, on CPU0, so keys and pairing never leave it.

| File | What it does |
|---|---|
| `bluetooth.c` | start and stop of the controller on CPU1, and its end of the rings |
| `ble_osi.c`, `ble_abi.h` | the table of functions that this library calls |
| `ring.c` | whole packets from one CPU to the other, without a lock |
| `hci.c` | turns what the host calls into HCI, and events and data into its callbacks |
| `ble_parts.c` | what the library prints, dropped |
| `watch.c` | the only way in for the rest of the system: start, stop, and CPU0's time limits on both |
| `data.c` | the library's static data as the link made it, and the ROM's half of the controller as the chip's start leaves it, before every start |
| `ble_mute.c` | a build that keeps off the air: the call that hands an event to the radio ends here |
| `ble_abi_check.c` | stops the build if Espressif's files say something else than `ble_abi.h` |

It runs Bluetooth LE with one link and one advertiser, without modem sleep and
without scanning. Wi-Fi and Bluetooth share the modem, so one runs at a time.

`hci.c` sends one command at a time and keeps to the controller's buffers, as
the controller keeps to ours. A command without an answer within a second, a
refusal that must not be, a packet of a wrong length or a lost one ends in
`VH_BROKEN` with its reason.

The library itself waits for its hardware without any limit. So `watch.c` gives
the start and the stop two seconds each, and the adapter one to every command.
Then CPU0 puts CPU1 into its reset, takes the modem's supply away and wipes the
memory. The next start loads the library's data anew and finds nothing of the
one before. That includes variables that the ROM's functions keep between
0x3fcef174 and 0x3fceffac: with those left as they were, the library refuses
every start after a cut. No other code may put anything there. A controller that
hangs while nobody asks it for anything is noticed within 11 seconds.

In the CPU model the controller takes 20.1 KB of heap, 1.9 KB more while the PHY
calibrates and 0.1 KB more with a link, and gives all of it back. Linked by
itself it is 246 KB of code and constants in flash and 18 KB of RAM, with the
kernel, the PHY and the adapter.

## The libraries

They are not in this repository. `make s3-vendor` and `make s3-vendor-ble` fetch
them from Espressif's public repositories into `build/vendor`, take only files
with the right SHA-256, and link each driver by itself. `S3_VENDOR_FROM=folder`
copies them from an ESP-IDF 6.1.1 checkout instead. They come under Apache 2.0,
and its text is fetched with them. An image that holds them needs that text
among its notices.

## Tests

| Command | What it shows |
|---|---|
| `make test` | the kernel, the heap, both tables of functions and the modem's clocks on the host, the Bluetooth start and stop, the rings and the adapter against a controller written from the specification, and that the product holds nothing of this folder |
| `make test-s3-ble` | our host with pairing and the keyboard, also through the adapter and that controller |
| `make test-s3-vendor-mutants` | that these tests fail when a rule is broken |
| `make test-s3-vendor-ble-mutants` | the same for the Bluetooth parts, with the order of memory accesses between the CPUs |
| `make test-s3-vendor-port` | the task switch as compiled, in a model of the CPU, with interrupts after every few instructions |
| `make test-s3-vendor-port-mutants` | that this test fails when a line of the switch is missing |
| `make s3-vendor` | that the driver links, and that this image cannot send, join a network or write to the flash |
| `make s3-vendor-ble` | that the controller links, and that this image cannot advertise or write to the flash |

`tests/vendor_quiet.py` guards the switch. The boot ROM's radio code stays
forbidden to all of our own code. In the driver's link only an object of the
pinned libraries may use it.

## Still missing

- Bluetooth on the board. In the CPU model the library has served whole links
  with our host: connecting, longer packets, the MTU, discovery, encryption with
  a bond's key, key presses, and an end by the other side or by its silence.
  The model takes a packet that is due for one that arrives, so reception, the
  radio's timing and its power are open.
- A signal from CPU1 to CPU0 that something came. CPU0 looks by itself.
- Joining a network, and the frames between the driver and `ip/`.
- The keys: WPA2 and WPA3 behind the library's hooks (`wa_hooks_t`).
- The handshake that parks CPU1 while CPU0 writes to the flash.
- A lock on the analog bus between CPU1 and the battery's converter.
- Its place in the RAM plan.
