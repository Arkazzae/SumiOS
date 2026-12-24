# Espressif's closed radio drivers

The parts that let Espressif's own Wi-Fi library run in this system, without
ESP-IDF and without FreeRTOS. It joins WPA2, WPA3 and open networks, see
[wpa/README.md](wpa/README.md), and stands under the system's one Wi-Fi manager.

`make s3-apps` builds the system with it, as `S3_VENDOR_PRODUCT` in `on.h` says
and nothing else does. `S3_VENDOR_ON=0 make s3-apps` builds one without Wi-Fi,
which holds nothing of this folder and fetches nothing. The images for the
emulator are built so. Our own radio code has other switches, which need this
one at 0: an image has one radio or the other.

`make s3-vendor` builds the driver alone. That image starts it, looks for
networks once without sending and stops.

Both have run on a board. The system joined a WPA2 network in 2.0 s, and in 0.5 s
on the channel of last time. It had an address 0.1 s later, set its clock and
opened TLS connections in 0.8 to 1.0 s each.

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
| `across.c` | what the two CPUs must not do at once: the flash and the analog bus |
| `ram.list` | what of this folder stays in internal RAM |
| `osi.c`, `wifi_abi.h` | the table of functions that the library calls |
| `radio.c` | the modem's supply and clocks, the start of the PHY, the lock on the transmitter |
| `parts.c` | empty functions in place of the parts left out: access point, Wi-Fi Aware, distance measurement |
| `station.c` | start, a search with or without sending, stop |
| `network.c` | CPU1's side of the system: one task that takes requests and hands back results and frames |
| `air.c` | CPU0's side: a driver for `wifi/manager.c`, and the time limits on CPU1 |
| `ring.c` | the two rings between them |
| `cut.c`, `data.c` | the modem without supply, and the driver's static data as new, after CPU1 has stopped anywhere |
| `mute.c` | this stage only listens: the call that starts a transmission ends here |
| `wpa/` | the keys of WPA2 and WPA3: Espressif's wpa_supplicant on our cryptography |
| `ram_plan.json`, `ram_plan.py` | what the RAM plan of an image with the driver has different |
| `objects.sh`, `system.ld` | how the driver gets into the system's image |
| `text/`, `texts.py` | the sentences of Settings that only this driver needs |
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

## Beside the system

The driver runs from flash, through the caches that both CPUs share. They are
off while CPU0 erases, writes or reads the flash directly and while it changes
the flash map. All of that goes through `flash.c` and `boot/mapper.h`, and with
the switch on both call `vx_hold` first. It asks CPU1 by an interrupt of level
1, so never inside a critical section or a handler of the driver. CPU1 answers
from RAM and stands there until `vx_release`. A CPU1 in reset is not asked, one
that a fault has halted counts as standing. One that does not answer for 20 ms
is given up: it and the modem go into reset, the write goes on, and
`vp_fault.kind` is `VP_DEAF`.

The PHY calibrates as its radio turns on, 31 to 35 ms on the board, with test
tones. A CPU1 that stands in the middle of one could stretch it. So `vx_hold`
first waits until the radio has turned on or off, for 60 ms at most. A
calibration that takes longer is waited for once, not at every hold. Nothing
here ends it: that is for whoever started the driver, with a limit of its own.

The PHY library, the battery and the random source share the analog bus and the
SAR converters behind it. `vx_bus_*` is one lock for all of them. CPU1 holds it
for one command of the library at a time, CPU0 for the settings of a battery
reading, and for up to 2.3 ms for random numbers while the radio is off. A
reading that does not get it within 50 us is left out, and the last one stays.
While the radio is on, random numbers come from its noise and the converters
are not touched. CPU0 must not change the flash while it holds the bus. If it
did, CPU1 would still answer while it waits.

Some registers have no lock, so only one CPU writes them: `0x600c0018` and
`0x600c0020` belong to CPU0. A new writer of the modem's clocks, `0x60026014`,
has to hold the bus.

`ramcheck.py` looks at the linked image. It fails when a function turns a cache
off before `vx_hold`, or when CPU1's vectors or anything of `ram.list` reach
flash. The library's own `.iram1`, `.phyiram` and `.coexiram` stay in RAM as
well. The rest of the driver can wait for the caches.

## Under the system

Known networks, choosing, waiting, DHCP, the clock and what Settings shows are
`wifi/manager.c`, one implementation for this driver and for our own radio.
`air.c` stands in for `wifi/station.c`. CPU0 never waits for CPU1, and no lock
is shared: requests and answers go through two rings of 2 KB, each with one
writer.

The library copies each frame once, and nobody else does:

| Way | Copied | Freed |
|---|---|---|
| received | by the library, from its DMA buffer into a buffer of its heap | CPU0 reads it there and sends the pointer back, CPU1 frees it |
| sent | by the library, from the place where `ip/` built it | CPU1 frees the place, one of four |

CPU0 holds at most four received frames. More of them are dropped on CPU1, so a
busy system costs the library nothing. With all four places for sending full,
`ip/` waits, and so does what it receives.

A stop has 600 ms. CPU1 takes back every frame, says goodbye to the router and
stops the library in order. CPU0 cuts it off when a start takes over 3 s, when
CPU1 has faulted, when nothing was heard from it for 3 s, or when a stop takes
too long: CPU1 into reset, the modem without supply, the lent memory and the
driver's static data cleared. That can happen at any instruction, so the next
start trusts nothing of the last one. Half of the library is in the boot ROM,
with variables that only the chip's start sets: `vd_load()` in `data.c` sets them
too. Without that, a start after a cut faults or hangs. The user reads that Wi-Fi did not start,
and the manager tries again with growing pauses.

The library does not tell a wrong password from a router that falls silent
during the key exchange. So nothing here claims a wrong password after a
refusal: it is a wrong password or a weak signal.

A router that says no before it has asked for the password is told apart from
that. DHCP asks after 0, 1, 3, 7 and 15 s, and gives up after 20 s.
ESP-IDF tells the library about the address with
`esp_wifi_internal_set_sta_ip()`. That sets a flag which nothing in the linked
image was found to read, so it is left out here.

A name that is typed without a search before it is joined through the strongest
access point that has it. After a search the manager knows whether one of them
has WPA3, and then takes nothing less.

## What it sends

| When | What |
|---|---|
| a search in Settings, or for a known network | probe requests to everybody, 120 ms on each of the channels 1 to 13 |
| before a join | probe requests with the network's name, on the channel of last time or on all |
| the join | authentication (open system, or SAE's commit and confirm), an association request, the second and fourth message of the key handshake |
| while joined | data, block acknowledgements, answers to a new group key and to SA queries, and null frames that keep the link (not yet seen on the air) |
| at the end | a disassociation |

The hardware acknowledges what comes for the device. Nothing is sent while Wi-Fi
is off, and nothing but searches before a network is picked or known. Power
saving is off. The image cannot open an access point, send a raw frame, or end somebody
else's connection: `tests/vendor_quiet.py` looks for the functions.

`VENDOR_DBM` in `power.h` is the only place for the power, 17 dBm. It goes into
the PHY's table, the country and the library's limit, and the driver does not
start when the PHY then says that it would send with more. The channels 1 to 13
are set in `station.c`, as they are allowed in Europe. The United States allow
12 and 13 only with less power.

## The log

What the driver did goes over the USB port, a line for each step, for whoever
looks for a fault afterwards. `log.h` takes numbers only, so no name, address or
key can get into it. The last 40 steps wait for a reader, also after the driver
has stopped, and `missed lines` counts what went before them. The line starts
with milliseconds since the start of the system.

| Step | Numbers |
|---|---|
| `starts` `runs` | starts so far. ms until the driver ran |
| `power` | what the PHY sends with at most, and what it may, in quarter dBm |
| `search` | networks, 1 if a known one is among them, channels with a hidden one |
| `join` | channel or 0 for all, 0 open 1 WPA2 2 WPA3 at least, which try |
| `link` | why it ended (`VS_` in `wpa/join.h`), the library's reason (`wifi_err_reason_t`), how far it came |
| `answer` | in hexadecimal, the first octet of the last frame of the router (`b0` authentication, `10` association, `c0` and `a0` an end) and before it its status or reason. The last status of SAE |
| `signal` | channel and dBm of the router, 0 if it never answered |
| `up` | channel, dBm, and WPA 2 or 3 or 0 |
| `address` | `dhcp_state_t`, repeats, name servers |
| `clock` | 1 set, 0 not in time |
| `server` | 1 not asked, 2 connecting, 3 TLS. 0 or the error of `svc/transport.h`, or that of `svc/svc.h` less 10. ms |
| `failed` | `link_reason_t`, the library's reason if the router refused, seconds until the next round |
| `stops` `off` | the state it had. ms that it took |
| `cut` `error` | why, the state (`air.h`), the step (`station.h`). The library's error, cuts so far |
| `fault` `place` | `vp_fault`: kind, cause, program counter. Address, and the counter before |
| `heap` | bytes free now, at least, and requests refused |
| `stack` | bytes that the fullest stack never used, interrupts nobody asked for, the priority of the task with that stack: 23 the library's, 22 the timers', 5 `network.c`'s |
| `frames` | received ones dropped, ones to send that the library did not take |
| `flash` `bus` | `vx_facts` of `across.h`, in CPU cycles |

How far a try came: 0 nothing found, 1 found, 2 authentication asked, 3 and 4
SAE's two answers, 5 association asked, 6 admitted, 7 the first and 8 the third
message of the key handshake, 9 joined. So a wrong password ends at 7 with WPA2
and at 3 with WPA3.

The heap and what follows it come with every start and end of a link, every
minute between them, and when the driver stops.

## Memory

An image with the driver has a RAM plan of its own, the system's with the
changes of `ram_plan.json`. In numbers:

| Bytes | For |
|---:|---|
| 90,112 | the driver's heap, with 10,176 of it for the rings and four frames to send |
| 21,040 | the driver's static data |
| 13,696 | more code in RAM |
| 2,560 | CPU1's stack at its start and in interrupts |

The first two and the last are taken only while Wi-Fi is on. Bluetooth cannot be
on beside it, and the arena of games and large apps is 13,760 bytes smaller.
With Wi-Fi, the USB Portal, an app and a job at once, 3,623 bytes stay free.

The stacks do not grow. This is the deepest path in the linked code, with a task
switch on top and 32 bytes that must stay as they are:

| Stack of | Bytes | Deepest | Where |
|---|---:|---:|---|
| the library's task | 6,144 | 4,624 | SAE's confirm. A new group key takes less |
| `network.c` | 5,120 | 1,328 | the start of the supplicant |
| the timers | 3,072 | 1,216 | a change of the channel |
| the task that waits when nothing is due | 768 | 352 | always there |
| the interrupts | 2,560 | 448 | the MAC's |

The library also calls through pointers. A few of them could not be followed,
and the library's task has 3,808 bytes or more left where it uses them. The
start calibrates the PHY in that task, 1,536 bytes deep.

The ROM starts CPU1 with a stack in the middle of what the plan gives to the
driver's static data. So CPU1 itself fills that memory, as the first thing after
its start. The values come from the flash, behind the code of SRAM0.

## The libraries

They are not in this repository. The first build fetches them from Espressif's
public repositories into `build/vendor`, takes only files with the right
SHA-256. `make s3-vendor` links the driver by itself. `S3_VENDOR_FROM=folder` copies them
from an ESP-IDF 6.1.1 checkout instead. They come under Apache 2.0, and its
text is fetched with them.

The sources of wpa_supplicant are fetched the same way, under the BSD licence in
their `README.txt`. `make s3-bundle` and the release put both texts into
`licences.txt` when the image holds the driver, and refuse to pack it without
them. `notices` in `libs.json` says whose each file is and which text covers it.
A new library needs its line there: an image with one that no notice names is
not packed.

What came from the network stays in `.cache/vendor`, by hash, so the next build
needs no network. `make clean` leaves it alone.

## Tests

| Command | What it shows |
|---|---|
| `make test` | the kernel, the heap, the table of functions and the modem's clocks on the host, the flash and the analog bus between two real threads, and that one place turns the driver on. Also what `fetch.py` does when a server fails or a file differs |
| `make test-s3-vendor-mutants` | that these tests fail when a rule is broken |
| `make test-s3-vendor-port` | the task switch as compiled, in a model of the CPU, with interrupts after every few instructions, and what CPU1 executes while it stands still |
| `make test-s3-vendor-port-mutants` | that this test fails when a line of the switch is missing |
| `make test-s3-vendor-network` | the driver under the whole system, from a request of Settings to a download under TLS, with a model of the library |
| `make test-s3-vendor-network-mutants` | that this test fails when a rule between the two CPUs is broken |
| `make s3-apps` | that a fault, the hang guard and a restart stop CPU1 and then the modem before anything else, by running those paths of the linked system in the model of the CPU. Also that the image has nothing of our own radio and nothing of Bluetooth |
| the same build | that a connection's keys arrive in the MAC's registers in whole words, by running the library's own function in that model |
| `make s3-vendor` | that the driver links, and that this image cannot send, join a network or write to the flash. Also that what must stay in RAM does, and that `flash.c` turns no cache off under CPU1 |
| `make s3-vendor S3_VENDOR_JOIN=1` | the same with joining, and that this image cannot open a network, send a frame by hand or write to the flash |

`tests/vendor_quiet.py` guards the switch. The boot ROM's radio code stays
forbidden to all of our own code. In the driver's link only an object of the
pinned libraries may use it.

## Seen on a board

- Registers take whole words. With a `memcpy` that goes byte by byte a wrong key
  came to the MAC, and no address after the join. With the one in `memory.c`
  both keys read back right from the MAC's table.
- Of 60 frames sent none was lost. The driver's heap had 35,680 bytes free at
  least, after three TLS connections in a row.
- CPU1 leaves the flash to CPU0 within 37 us.
- After a restart it joins again without asking for the password.
- The radio goes off by itself when nobody needs it.

## Not yet seen on a board

- WPA3 and open networks.
- A new group key, a lease renewed, a router that goes away and comes back, and
  a search while joined.
- A start after CPU1 was cut off in the middle of its work. The model of the CPU
  has shown it.
- The time limits of `air.h` on a slow start or stop.
- Hours without a stop, and a system update from the card with Wi-Fi on.
- Bluetooth.
