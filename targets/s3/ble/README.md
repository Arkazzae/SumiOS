# Native Bluetooth LE

This folder holds the hardware-independent part of Bluetooth LE for the
native ESP32-S3 build, the host and the link layer: a peripheral that is
a keyboard, a mouse and media keys over HID over GATT.
On a board only the [passive receiver](#passive-receiver) has run. The
[driver for the link](#peripheral-driver) has run against a model of the
registers. It is empty unless it is built with `S3_BLE_TX=1`, and the link
layer refuses to advertise without `BLE_TRANSMIT=1`. Host tests set either.
A product gets both from one switch, `S3_BLE_ON` in [on.h](on.h), which is
off. Without it no file of this folder is in an image.

With Espressif's closed controller, `S3_VENDOR_BLE` in
[vendor/on.h](../vendor/on.h), an image takes the host, the task and its
messages from here, and nothing that drives a radio.

It is written from the Bluetooth Core Specification 5.4 (Vol 3 Parts A,
C, F, G and H, Vol 4 Part E, Vol 6 Part B), HOGP 1.0, HIDS 1.0, DIS 1.1,
BAS 1.0 and RFC 4493. It uses no Espressif library, ROM routine or other
Bluetooth stack.

## Files

| File | Contents |
| --- | --- |
| [controller.h](controller.h) | The interface a link layer implements |
| [host.h](host.h) | The API, the facts for the shell and all state |
| [l2cap.c](l2cap.c) | Reassembly, fragmentation, flow control and the signaling channel |
| [att.c](att.c) | The ATT server |
| [gatt.c](gatt.c) | The attribute table, the report map and the database hash |
| [smp.c](smp.c) | The Security Manager as responder |
| [host.c](host.c) | GAP, bonds, the stored record and the API |
| [crypto.c](crypto.c) | AES-CMAC and the functions e, ah, c1, s1, f4, f5, f6 and g2 |
| [p256.h](p256.h), [p256.c](p256.c) | P-256 for Secure Connections on the shared curve code |
| [ll.h](ll.h), [ll.c](ll.c) | The [link layer](#link-layer) |
| [channel.c](channel.c) | Channel selection algorithms 1 and 2 |
| [ccm.c](ccm.c) | AES-CCM for data PDUs |
| [radio.h](radio.h) | The interface a register driver implements |
| [core.h](core.h), [core.c](core.c) | The [passive receiver](#passive-receiver) on the real core's registers |
| [scan.h](scan.h), [scan.c](scan.c) | A [passive scan](#passive-receiver) over the three channels, with what the front end needs |
| [peripheral.h](peripheral.h), [peripheral.c](peripheral.c) | The [driver](#peripheral-driver) for advertising and connections, off at compile time |
| [on.h](on.h) | The product's switch |
| [interrupt.h](interrupt.h), [interrupt.c](interrupt.c) | The core's interrupt, with [idle.S](../idle.S) |
| [system.h](system.h), [system.c](system.c) | [The task](#the-task): the switch, who has the radio, the shell's requests, the Keyboard app |
| [words.h](words.h), [words.c](words.c) | Its four messages, in every language |
| [board.h](board.h), [board.c](board.c) | [The radio on the board](#on-the-board): the PHY's start in slices, then the driver |
| [txdata.h](txdata.h), [txdata.c](txdata.c) | What has to be measured before anything may be sent. It is empty |
| [txpath.h](txpath.h), [txpath.c](txpath.c) | [Holds and releases the transmitter](#the-transmitter), and says how much leaves |
| [silence.h](silence.h) | Takes the core off the air in a fault. [guard.c](../guard.c) does not call it yet |
| [native.c](native.c) | The bond record in the native store and the board's random source |

AES-128 is the software cipher in [../wifi/crypto.c](../wifi/crypto.c).
P-256 is the constant-time curve code in [../crypto/ec.c](../crypto/ec.c)
that the TLS client also uses.

## Behaviour

The host behaves like this:

1. One connection. Advertising stops while connected and starts again
   when the link ends.
2. Outside the pairing window advertising is connectable but not
   discoverable. A host without a bond is disconnected when it connects.
3. `ble_pair` opens the window. Advertising becomes general
   discoverable and the current link ends. The window stays open until
   a pairing succeeds or `ble_stop_pairing` closes it.
4. A bonded host that comes back with its old key while the window is
   open is disconnected, so the window stays free for the new host.
5. The host sends a Security Request (bonding, MITM, Secure
   Connections) on every connection.
6. Reports flow only over encryption with an authenticated bond and a
   16-octet key.
7. Four bonds at most. When four hosts are paired, `ble_pair` is refused
   and `facts.full` is set. Nothing is evicted. A host pairing again
   replaces its own bond.
8. `ble_forget` removes a bond and ends its link.

Advertising carries the flags, the keyboard appearance, the HID service
UUID and the name `Cardputer`. It runs at 30 to 50 ms for 30 s after it
starts, and during the whole window, then at 1 to 1.25 s. The
advertising address is a static random identity address. It is drawn
once from the random source and kept with the bonds, together with our
IRK.

A link that is not online within 60 s is ended unless a pairing is
running. Two seconds after a link comes online, the host asks for 11.25
to 30 ms, latency 4 and a 4 s timeout if the interval lies outside that
range. It asks the controller first, if it has `connection_update`, then
over L2CAP if the controller has no such call or reports a failure.

### Pairing

The Cardputer states IO capability DisplayOnly.
Against a host with a keyboard (KeyboardOnly or KeyboardDisplay) that
gives Passkey Entry: the Cardputer shows six digits in `facts.code` and
the host's user types them. Any other host would get Just Works, which
cannot authenticate, so the pairing is refused with Authentication
Requirements. Bonding and a 16-octet key are required.

| Method | Use |
| --- | --- |
| LE Secure Connections Passkey Entry | Preferred |
| LE legacy Passkey Entry | Hosts without Secure Connections |
| Just Works, Numeric Comparison, OOB | Refused |

Legacy Passkey Entry is weak. Its TK is the 20-bit passkey, so anyone who
records the pairing can try a million values offline against the confirm
values and then decrypt the distributed LTK. It is kept for older hosts
only. Secure Connections does not have this weakness.

The passkey is drawn without modulo bias for each attempt. Each Secure
Connections attempt also gets a new P-256 key pair. A peer key that is
invalid or equal to ours ends the pairing with DHKey Check Failed.

After a failed pairing the next one is refused with Repeated Attempts
for 1 s. The wait doubles with each further failure up to 64 s and
resets after a success. The count is not tied to an address, because
private addresses change. A link that drops during a pairing counts as
a failure. Requests refused outright (window closed, Just Works, short
key) do not count. An SMP exchange that stalls for 30 s ends the link.

Key distribution: the Cardputer sends its IRK and identity address, and
under legacy pairing an LTK with EDIV and Rand. It accepts the host's
IRK, identity address and CSRK. The bond keeps the LTK, EDIV, Rand, the
IRK, the CSRK, the peer identity address, the subscriptions and the
database hash the host saw.

### Privacy

Resolvable private addresses of bonded hosts are resolved in software
with `ah` for every connection. When the controller has a resolving list,
the host also loads every bond's IRK into it and enables resolution. A
connection the controller has already resolved carries the identity.

### GATT

| Handles | Service | Characteristics |
| --- | --- | --- |
| 1–7 | GAP | Device Name, Appearance (keyboard), Peripheral Preferred Connection Parameters |
| 8–13 | GATT | Service Changed (indicate), Database Hash |
| 14–16 | Device Information | PnP ID |
| 17–20 | Battery | Battery Level (read, notify) |
| 21–44 | HID | HID Information, Report Map, HID Control Point, Protocol Mode, input reports 1, 2 and 3, output report 1 |

Every HID characteristic and descriptor needs authenticated encryption.
Without encryption a read gets Insufficient Encryption when the peer has
a bond, otherwise Insufficient Authentication (Vol 3 Part C 10.3.1). The
report map is that of 0.1.0-alpha.6, byte for byte. Each input report has a
Report Reference and a CCCD that takes notifications only.

The output report (ID 1, LEDs) is there, but the report map
declares no output item, so report-protocol hosts will not write it
until the map gains the five LED bits that the [USB descriptor](../usb/hid.c)
already has. The Protocol Mode characteristic reads report protocol.
Boot protocol writes are stored but change nothing: there are no boot
reports. Each connection starts in report protocol, not suspended.
Computers, phones and tablets use report protocol; boot protocol is for
BIOS-level hosts, which rarely have Bluetooth LE.

The database hash follows Vol 3 Part G 7.3. Service Changed is indicated
for the whole range only to a bonded host that subscribed and saw a
different hash. The hash in the bond is updated when the host confirms.

The ATT MTU goes up to 247, so a 251-octet LL payload carries any reply.
Prepared writes, Read Multiple and signed writes are not supported.

### P-256

[p256.c](p256.c) puts the three operations of [p256.h](p256.h) on
[../crypto/ec.c](../crypto/ec.c). Secret scalars go through its
constant-time ladder. A peer key must have both coordinates below p and
lie on the curve; the 64-octet form cannot encode the point at
infinity. A scalar must satisfy 1 ≤ k < n.

A scalar multiplication is about 918,000 32-bit multiply-adds: 256
ladder bits of 3,328 and an inversion of 65,536. One pairing needs two,
our key pair and the DHKey. The host runs on one cooperative task with
everything else, and it asks hosts for connection intervals of 11.25
to 30 ms, so the work cannot run in one call. The Security Manager
drives it as a job instead: after the peer's Public Key, each
`ble_poll` spends `BLE_P256_BUDGET` (40,000 multiply-adds, the TLS
client's `TLS_BUDGET`) and returns 0 until the job is done. Both
multiplications take 44 polls. Then the host sends its Public Key. The
peer waits for that reply under the 30 s SMP timeout, so 44 polls do not
matter to it.

The steps are:

1. Check the peer's key. An invalid key fails with DHKey Check Failed
   before any long work.
2. Draw a scalar and compute our public key.
3. Refuse a peer key equal to ours, then compute the DHKey.
4. Send our Public Key.

A Pairing Request or any command the pairing does not expect during the
work fails it, and Pairing Failed ends it. Keypress and Security Request
are ignored, as in every state, and other traffic goes on. A failure, a
disconnection and the SMP timeout wipe the job and its scalar.
`ble_off` and any other disconnect only close the link: the work stops,
and the scalar goes with the Disconnection Complete or the timeout.

The emulator test in [tests/device/ble_p256](../../../tests/device/ble_p256/native.c)
runs the debug key pair through the Xtensa build and reports CCOUNT.
QEMU's CCOUNT follows host time, not the chip's clock: five runs gave
600,000 to 1,130,000 cycles for our public key, 560,000 to 1,020,000
for the DHKey, 9,000 to 16,000 to check a key, 1.1 to 2.4 million for
the whole job and 27,000 to 94,000 for the longest poll. They are not
timings for the Cardputer, where the code has not run yet. Only the
poll count, 44, is exact.

## Controller interface

[controller.h](controller.h) defines `ble_controller_t`. Commands are
calls that complete before they return. The controller reports with
`ble_controller_event()` and `ble_controller_acl()`. Everything runs on
one task.

A controller must provide:

* `acl_size` and `acl_count` from LE Read Buffer Size;
* `acl_send` of ACL fragments of at most `acl_size` octets;
* LE Set Random Address, Advertising Parameters, Advertising Data, Scan
  Response Data and Advertising Enable. Advertising ends when a
  connection is made, as HCI specifies;
* LE Long Term Key Request Reply and Negative Reply, and Disconnect;
* the events Connection Complete (or Enhanced), Disconnection Complete,
  LE Long Term Key Request, Encryption Change, Encryption Key Refresh
  Complete and Number Of Completed Packets;
* in the link layer: CRC, whitening, AES-CCM link encryption with the
  key from the LTK reply, the encryption start procedure and its
  pause, and the connection itself.

These are optional and may be NULL: LE Connection Update with its
Connection Update Complete event, LE Add Device To Resolving List, Clear
Resolving List and Set Address Resolution Enable, and LE Set Data
Length. Advertising reports and Data Length Change are accepted and
ignored. The ESP32-S3 controller does CRC, whitening, CCM and address
resolution in hardware, according to the
[controller notes](../radio/notes/ble.md). [ll.c](ll.c) leaves all the
optional calls NULL.

`ble_system_t` gives milliseconds, random octets, the stored record and
a change callback. [native.c](native.c) keeps the record as the system
value `bluetooth` in the [native store](../store.c) and takes random
octets from [vault_random](../vault_random.c).

## Link layer

[ll.c](ll.c) is a peripheral with one connection, from Core Vol 6 Parts
B and E. It implements [controller.h](controller.h) for the host above
and drives [radio.h](radio.h) below. It has run only on a computer,
against a model of the radio core.

It runs in two places:

* `ble_ll_done()` runs in the radio interrupt. It keeps the link up:
  timing, channels, acknowledgements, control PDUs and instants.
* `ble_ll_poll()` runs on the host's task, before `ble_poll()`. It
  reports events, delivers data, draws random numbers and computes the
  session key. A task that stalls for seconds slows the link down but
  does not lose it.

### Radio interface

The driver runs one event at a time: one advertising PDU with its
response window, or one connection event with all its packets. 150 µs
separate two packets, so software cannot act inside an event. An event
names its start, window, channel, access address, CRC init, the PDUs to
send in order, free receive buffers and the link's sequence numbers and
encryption state.

The interface leaves these jobs to the core. The tags are those of the
[controller notes](../radio/notes/ble.md).

| Job | Evidence |
| --- | --- |
| CRC, whitening, access address match | `[static]`: the CRC init and the address go into the control structure, and the library has no routine for the rest |
| Buffers read and written in place | `[static]`: exchange memory is mapped onto SRAM in 1 KiB steps of its own addresses |
| Holding T_IFS, exchanging packets inside an event | `[static]` for the missing software path, `[hypothesis]` for the rest |
| SN, NESN, resending, MD, refusing a PDU when no buffer is free | `[external]`: names of bits in public headers of other chips |
| CCM with its packet counters | `[static]`: a key, an IV and two enable bits are written and a range is zeroed. `[hypothesis]`: that the core counts and checks |
| Answering a scan request | `[hypothesis]` |

Two jobs the core may also do stay in software. Hopping: only the names
of hop fields are known, and nothing shows algorithm 2 or how a channel
map changes at an instant. The driver gets a channel index for each
event. Window widening: the driver gets a start and a length, and may put
them into the core's own window fields.

If the core cannot encrypt, a driver cannot fall back to
[ccm.c](ccm.c) inside an event: a 27-octet PDU takes seven AES blocks and
must be ready in 150 µs. The tests use it as the model's cipher.

### What it does

* Connectable, scannable advertising (ADV_IND) on channels 37 to 39 with
  a scan response. The channels are 1.5 ms apart and each event moves by
  a random 0 to 10 ms.
* A CONNECT_IND must name our address and carry a legal hop, interval,
  latency, timeout, window and channel map. Others are ignored.
* Channel selection algorithm 2 if the central offers it, else 1.
* The receive window grows with the time since the last anchor and the
  clock error of both sides, plus 16 µs on each side.
* The link ends when no good packet comes for the supervision timeout,
  when none comes in the first six events, or when the window would fill
  the interval.
* Peripheral latency. It is used only when nothing waits to be sent or
  delivered and no procedure or instant is near. A new PDU enters the
  programmed event, or wakes the link at the next one.
* Connection updates and channel maps at their instant, across the wrap
  of the counter. A past instant ends the link with 0x28, a second
  change before the first one's instant with 0x2A.
* Answers to feature, version, ping, length and PHY requests. The PHY
  answer allows 1M only. Everything else gets LL_UNKNOWN_RSP.
* Encryption start, pause and refresh. Data waits while the key changes.
  An unexpected PDU in between or a wrong MIC ends the link with 0x3D. A
  missing key is refused with LL_REJECT_IND, in a refresh the link ends.
* A procedure that stalls for 40 s ends the link with 0x22. Our own
  LL_TERMINATE_IND has a buffer of its own and gives up after the
  supervision timeout.
* A flood of requests stops at the receive buffers: they are not freed
  while no answer can be queued, so the core refuses new PDUs.

### Left out

The host does not use or need these:

* Directed and filtered advertising, the filter accept list, the
  resolving list and private addresses of our own. A bonded host
  reconnects to ordinary advertising, and the [host](#privacy) resolves
  its address and disconnects strangers.
* Procedures that we start: parameter request (L2CAP asks instead),
  feature, version, length, ping and PHY.
* Sending PDUs above 27 octets. Receiving goes up to
  `BLE_RADIO_OCTETS`, 27 by default and 251 at most.
* The authenticated payload timeout, which needs LE Ping from our side.
* 2M and Coded PHY, extended and periodic advertising, scanning, the
  central role, a second connection, subrating, isochronous channels,
  direction finding, power control, sleep clock accuracy updates and
  channel classification.

### What a driver has to know

The [notes](../radio/notes/ble.md#answers-for-the-link-layer) answer these
questions from the library, and name the measurement for what is left.
What the driver assumes where nothing is measured is in
[Peripheral driver](../radio/notes/ble.md#peripheral-driver).

1. FORMAT codes of the advertising and the peripheral connection event.
2. Whether the core answers a SCAN_REQ by itself, and only one to our
   address, and whether it reports a CONNECT_IND in the same event.
3. The layout of TX and RX descriptors: data pointer, length, done bits,
   and which acknowledgement bit frees a TX descriptor.
4. Whether NESN, SN and LASTEMPTY live in the control structure across
   events, and whether a PDU that was sent but not acknowledged is sent
   again first.
5. What the core does with no receive buffer free: keep NESN, or end the
   event.
6. Whether MD comes from the descriptor list or must be set.
7. Byte order of key and IV, layout of both packet counters, who counts
   and sets the direction bit, and that empty PDUs stay plain.
8. Whether a received MIC is removed or stored, so whether a buffer needs
   4 more octets (it has them), and how a wrong MIC is reported.
9. Which point of a packet the timestamp marks and its delay. The anchor
   is the start of the first preamble; after a CONNECT_IND the time is
   the end of its CRC.
10. Units, limits and centre of the receive window (RXWINSZ, RXWIDE).
11. Whether the event duration (MAXEVTIME) stops packets in time for the
    next event.
12. Channel index or RF channel in CH_IDX (question Q5 of the notes).
13. The lead: prefetch time plus the longest interrupt delay, also while
    flash is written. `ble_ll_done()` and what it calls must then be in
    IRAM.
14. How to cancel a programmed event, how to tell that it had begun, and
    how to stop a running one.
15. The worst error of the board's clock in ppm, with light sleep if it
    is ever used.
16. Conversion of the half-slot and half-microsecond counters to one
    microsecond clock that wraps at 2^32.
17. Radio delays that give a T_IFS of 150 ± 2 µs, and the TX power index.
18. Alignment the core wants for buffers in mapped memory, and whether
    the CPU may write a control structure between events.

## Peripheral driver

[peripheral.c](peripheral.c) implements [radio.h](radio.h) on the core's
registers. It has never run on a board and nothing it sends has been on the
air. Two things must come together before it sends:

* the build has `S3_BLE_TX=1`. Without it the object file is that of an empty
  source, which [ble_quiet.py](../tests/ble_quiet.py) checks for the computer and the
  device;
* the PHY vouches for the output power. `ble_peripheral_start()` holds the
  transmitter off, has the channels stored, asks for a new statement and then
  for the power at each of the 40 channels. Every event asks again for its own. The
  order is the driver's, because storing the channels ends any earlier
  statement. [txpath.c](txpath.c) answers, and without data it always says no.

The transmit timing words are not known either, and it refuses to start
without them.

An event waits in software until 200 µs and the longest interrupt delay
before its start. So most can be cancelled without the core. Once the core
has it, only its end, its own time limit or a reset ends it. `ble_peripheral_stop()` is
for the shell: it holds the transmitter off first, then resets the core and
clears the key. It works at any moment, also in the middle of a packet.

The driver takes 5.9 KB of code, 176 octets of state and 3,404 octets that the
core reads and writes. The [notes](../radio/notes/ble.md#peripheral-driver)
have the assumptions behind it.

Tests: [test_ble_peripheral.c](../tests/test_ble_peripheral.c) and the
central of [test_ble_air.py](../tests/test_ble_air.py), both on a
[model of the registers](../tests/ble_registers.h). [ble_tx_mutants.py](../tests/ble_tx_mutants.py)
breaks the driver in one place at a time and expects a failure.

## On the board

[board.c](board.c) starts the PHY on a fiber, in turns of about 2 ms, and then
the driver. It refuses before the first register while [txdata.c](txdata.c) is
empty, and that is its state today.

### The transmitter

[txdata.c](txdata.c) wants, all from one of our own runs:

* the transmit half of the timing words;
* the PHY's sequencer programs, output tuning and gain;
* the power measured with exactly these on 2402, 2426 and 2480 MHz and on at least
  one data channel, how it was measured, and the chip's temperature then.

[txpath.c](txpath.c) follows the rules of Wi-Fi's [txpower.c](../radio/phy/txpower.c) and
lets that file do the set-up, so an image with Bluetooth needs `S3_WIFI_ON` as well.
The transmitter is held from the first write on. It is released only if the data is
complete and belongs together, all 40 channels stay below 8 dBm with margin,
6 dB for another board and the drift of the temperature on top, and what can
be read back is as it was written. Every fault holds it. Every 30 s, on a turn that the
task takes anyway, the temperature is read again. Out of bounds, the radio
stops and starts anew, three times at most.

It has run against a model only. The [notes](../radio/notes/ble.md#holding-and-releasing-the-transmitter)
list what nobody has seen yet. [test_ble_txpath.c](../tests/test_ble_txpath.c) runs it with
the real set-up, and `ble_tx_mutants.py` breaks it too. As soon as the data block is not
empty, [ble_quiet.py](../tests/ble_quiet.py) fails until `guard.c` calls `s3_ble_silence()`
first in a fault and in a restart.

### Memory and the interrupt

Everything lies in the 11,984 bytes of `ram_ble` in the [RAM plan](../../../tools/ram/README.md),
beside Wi-Fi's memory:

| Bytes | What |
| --- | --- |
| 96 | Registers of the interrupted code |
| 4,096 | Stack of the calibration, then of the interrupt |
| 3,404 | What the core reads and writes |
| 2,880 | Host |
| 864 | Link layer |
| 628 | Driver, PHY, transmitter, fiber, the task's timers and padding |

The interrupt runs from flash. It is 7.6 KB of code, and internal RAM has no
room for that. Resident are the entry in [idle.S](../idle.S) and the holds
around the code that switches the caches off, 380 bytes together. That is
possible because nothing in the driver has to answer within an event: it sets the
next one up ahead of time, by `BLE_TX_LATENCY`, 1 ms. With none of the code in the
cache and the highest price of a miss measured, 973 cycles, all 7.6 KB take
0.97 ms, and no event runs all of it. While a flash sector is
erased the interrupt waits, and the events of that time are missed. How long it really takes
has not been measured.

[test_ble_entry.py](../tests/test_ble_entry.py) interrupts a program at each of its
instructions on a model of the register windows, and [ramcheck.py](../ramcheck.py)
holds every function that turns a cache off to the rule.

## The task

[system.c](system.c) runs the stack in the product. The switch in Settings lends
it `ram_ble` and reads the bonds, and that is all: the radio runs on demand, while
Keyboard or Sushi uses Bluetooth or a pairing window is open, and 30 s
longer. With the switch off nothing runs. In the dark only a connection that
somebody types over stays, and that one keeps the display on, as USB does.
When the screen locks, the reports that still wait are dropped, all keys go up and
the app has to ask again. The controller can still send up to eight packets
it already has. Sushi uses two packets per character, one to press the key
and one to release it.

Wi-Fi and Bluetooth share one PHY, and one of them has it at a time:

| Who has it | Who wants it | What happens |
| --- | --- | --- |
| Wi-Fi, held by a service, searching or joining | Bluetooth | Refused. The app looks again every second, a pairing window closes |
| Wi-Fi, lingering | Bluetooth | Wi-Fi goes off the air, Bluetooth starts |
| Bluetooth, with a connection in use or a pairing under way | Wi-Fi | Refused with `LINK_RADIO_BUSY`. Wi-Fi tries again later |
| Bluetooth, advertising or lingering | Wi-Fi | Bluetooth goes off the air, and is back when Wi-Fi lets go |

The owner reads about it in the shell's dialog, or over the app that is open.
The shell's dictionary has no such lines, so [words.c](words.c) has them.
Only one PHY setting is live at a time. Both at once would need the core's
arbiter and a schedule that retunes between them.

An app that takes the arena gets the memory at once, from any state. The bonds
are in the store, so nothing is lost. Every start of the radio reads them again.

## Passive receiver

[core.c](core.c) is the first step of the register driver. It listens on
channel 37, 38 or 39 and hands on advertising PDUs with a good CRC. It
cannot advertise, scan actively or answer. The
[notes](../radio/notes/ble.md#passive-receiver) give the sequence, the
reason why no step transmits, and the device runs. In a lab image on one
board it has received advertising PDUs on all three channels.

The caller gives it a piece of internal RAM, the set-up of the
Bluetooth baseband and five radio timing words. The core tunes itself, from
the entries that `phy_hop_fill()` in the [PHY](../radio/phy) has stored.

[scan.c](scan.c) is that caller. It holds the timing words and the few
baseband words that reception needs, takes the front end from Wi-Fi and
gives it back, and steps through the channels.
With the receive [PHY](../radio/phy) nothing else is needed. The
[notes](../radio/notes/ble.md#what-a-passive-scan-needs) have the
measurements. On one board, with nothing but this repository's code, it heard
734 good PDUs in 30 s and started again after each of five stops.

A keyboard does not scan, so no firmware links these two files. They prove the
receiver and are the base of the register driver for [radio.h](radio.h). The
notes list [the steps to a connection](../radio/notes/ble.md#from-the-receiver-to-a-connection).

A buffer holds 255 octets although most advertising PDUs have at most 37:
extended ones may be longer, and a damaged PDU can claim any length
before its CRC is known. Eight of them bridge a poll that comes late.

## API

```c
bool ble_init(ble_host_t *, const ble_controller_t *, const ble_system_t *);
bool ble_on(ble_host_t *);
void ble_off(ble_host_t *);
bool ble_pair(ble_host_t *);
void ble_stop_pairing(ble_host_t *);
bool ble_forget(ble_host_t *, unsigned index);
bool ble_send(ble_host_t *, unsigned report, const uint8_t *bytes, size_t size);
void ble_drop(ble_host_t *, bool keep_releases);
void ble_battery(ble_host_t *, unsigned percent);
void ble_facts(const ble_host_t *, ble_facts_t *);
uint32_t ble_poll(ble_host_t *);
```

`ble_send` takes the [Keyboard and Mouse app](../../../apps/keyboard/app.c)'s
USB reports: 1 keyboard (8 octets), 2 mouse (4) and 3 media keys (2, one
16-bit usage, which USB does not have yet). A report that releases keys may use
room kept back in the queue, so a full queue never swallows it.
`ble_drop` takes back the reports that the controller does not have yet, as
when the screen locks in the middle of a text. If the keyboard already
closed, `keep_releases` lets the queued releases through.
`ble_facts` gives the state, the window, the code, the bonds, the LEDs
and the last failure, as a `bt_facts_t` of
[radio.h](../../../components/radio/include/radio/radio.h).
`ble_poll` runs the timers and the P-256 work and returns how long it
may sleep: 0 while P-256 work is left, so the run loop calls it again
at once.

## Memory

Sizes come from `xtensa-esp32s3-elf-gcc` 15.2 with `-Os`
(`make s3-ble`).

| Item | Bytes |
| --- | --- |
| `ble_ll_t`, the link layer's whole state | 864 |
| `ble_host_t`, all state of the host | 2,880 |
| of which the outgoing queue | 1,024 |
| of which the link, with a 251-octet reassembly buffer | 312 |
| of which the pairing in progress, with the P-256 job | 1,088 |
| of which four bonds, 4 × 86 | 344 |
| Stored record, four bonds | 374 |
| AES S-box, shared with Wi-Fi | 512 |
| Code and constants of the host, seven files | 15,016 |
| Code and constants of the link layer: ll.c, channel.c, ccm.c | 7,091 |
| Curve code shared with TLS: ec.c, bn.c, bn_soft.c | 6,760 |
| Native store glue | 111 |
| Code and constants of the passive receiver | 2,859 |
| `ble_core_t`, its state | 84 |
| Code and constants of the scan | 896 |
| `ble_scan_t`, its state with `ble_core_t` | 128 |
| Its memory shared with the core, from the caller | 2,756 |
| of which eight receive buffers of 272 octets | 2,176 |
| Deepest stack: a P-256 step from `ble_poll` | about 1,450 |

The link layer's 864 bytes are:

| Part of `ble_ll_t` | Bytes | For |
| --- | --- | --- |
| Receive buffers, 4 × 40 | 160 | PDUs until the task takes them. A longest PDU of 251 octets makes them 4 × 260 |
| Data to send, 8 × 32 | 256 | One ACL fragment each, until it is acknowledged |
| Control PDUs to send, 3 × 16 | 48 | Two answers and one LL_TERMINATE_IND |
| ADV_IND and SCAN_RSP, 2 × 40 | 80 | Kept while connected, as the host sets them once |
| The programmed event | 96 | The driver reads it during the event |
| Sequence numbers, session key, IV and packet counters | 48 | The driver advances them |
| Everything else | 176 | Timing, channels, procedures and the key exchange |

The AES key schedule and encryption it shares with Wi-Fi in
[../wifi/crypto.c](../wifi/crypto.c) are about 0.7 KB of code.

## Not done yet

* The register driver for [radio.h](radio.h) with transmission. Until then the host and
  the link layer only run in tests.
* P-256 on the chip. The emulator runs it, but its time on the S3 is
  not measured yet. The RSA accelerator could take over `bn_mont`.
* The LED bits in the report map.
* Numeric Comparison, OOB, signed writes, prepared writes, the central
  role, LE Audio, extended advertising and more than one connection.

## Tests

`make test` runs nine suites under ASan and UBSan:

* [test_ble_crypto.c](../tests/test_ble_crypto.c): RFC 4493 for AES-CMAC,
  the c1 and s1 examples of Core Vol 3 Part H 2.2.3 and 2.2.4, Appendix
  D for f4, f5, f6, g2 and ah, and the debug key pair of 2.3.5.6.1
  through the P-256 adapter.
* [test_ble_p256.c](../tests/test_ble_p256.c): the adapter against
  OpenSSL. It covers 500 random scalars for public keys and shared X,
  scalars 0 to 3, n − 1, n, n + 1 and all ones, short scalars, and
  coordinates equal to p. It tries valid points with p added to X or
  Y, the negated points, 600 random or damaged keys for validity, and
  the job form at budgets from 0 to 2^30. OpenSSL is only the oracle
  here: [ble_p256_openssl.c](../tests/ble_p256_openssl.c) is included
  under other names, and no other test or firmware links it.
* [test_ble_host.c](../tests/test_ble_host.c): snapshots of the host in
  twelve states of Secure Connections and legacy pairing, two of them
  inside the P-256 work. Each state gets
  6,000 random or exact-size PDUs on every channel, cut into random
  fragments, and every prefix of the commands it expects. Then 60,000
  events, API calls, clock jumps and failing random and store calls in
  random order, 20,000 damaged stored records, and 36,000 runs of raw ACL
  fragments with any header, any boundary flags, oversized fragments
  and lengths near 0xFFFF. In the work states it also sends other
  traffic, a new Pairing Request, another command, a disconnection,
  `ble_off` and the timeout. It sends an invalid key and fails the
  random source, and it checks that only running work holds a scalar.
* [test_ble.py](../tests/test_ble.py) drives the host through
  [an HCI pipe](../tests/ble_bridge.c). A central written in Python from
  the specifications, with its own AES, CMAC and P-256, checks every
  command and fragment. It covers advertising, discovery, the report
  map against a fixture, protected reads before and after
  bonding, Secure Connections and legacy pairing with the LTK checked at
  the LTK request, key distribution, notifications, LEDs, reconnection
  with a private address resolved in software or by the controller,
  Service Changed after a database change, forgetting, a wrong passkey, a
  wrong DHKey check, repeated attempts, the closed window, Just Works and
  short keys, a fifth bond, an old bond during the window, an invalid
  public key, timeouts, a failing store, parameter updates, flow control
  with two buffers, malformed ATT, L2CAP and SMP PDUs and random traffic.
* [test_ble_ll.c](../tests/test_ble_ll.c): the sample data of Core Vol 6
  Part C for channel selection, whitening, CRC and encryption, the last
  also through the link layer itself. Then 600,000 rounds with a radio
  that reports anything: random PDUs and lengths, missed events, wrong
  counts, a random source that fails, and calls in any order. It checks
  the programmed event and the queues after every round. It is built with
  27 and 251 receive octets, and once without `BLE_TRANSMIT` to check that
  no event ever starts.
* [test_ble_air.py](../tests/test_ble_air.py): a second central in
  Python with a link layer of its own, packet by packet. The air loses
  and damages packets, both clocks drift and time is virtual. It covers
  advertising, connection checks, both algorithms, timing, latency,
  updates, instants, every answer, termination, encryption with replayed,
  plain and damaged PDUs, refresh, and random control PDUs. The pairing
  and report tests of test_ble.py run again on top, on a clean and a bad
  channel. The [model of the core](../tests/ble_core.c) between them does
  what radio.h expects of the hardware. It is an assumption, not evidence.
* [test_ble_core.c](../tests/test_ble_core.c): the passive receiver
  against a model of the core's registers, mapping unit, event table and
  receive ring, written from the notes. It covers all three channels, the
  clock's wrap, damaged PDUs, a full ring, a missed, a hanging and a
  stopped event, and every failure of the start. The model counts
  anything that could transmit. It shares the notes' mistakes, if any.
  The scan runs on the same model, which hears only 2 MHz above the channel
  and only while the coexistence, the receive path and the ladder are set.
* [test_ble_system.c](../tests/test_ble_system.c): the task on the real host and
  link layer, with stand-ins for the board and Wi-Fi: the switch, pairing,
  every case of the table above, the dark, failed starts and the arena.
* [ble_quiet.py](../tests/ble_quiet.py): core.c needs no function from
  outside and scan.c only core.c. 39 copies of the two, broken on
  purpose, fail the test above.
  Twelve of them would transmit or could.

Some checks run separately:

* `make test-s3-ble-mutants` breaks 51 checks and rules of the host and
  the link layer in a copy of the sources and expects a test to fail for
  each.
* `make s3-ble` compiles every file for Xtensa with the native flags and
  `-Werror`, together with the curve code.
* `make test-s3` boots the P-256 test image in QEMU.
* `make test-s3-isolated` builds the native images and these objects
  again in `sandbox-exec` with the network denied and `~/esp/esp-idf`
  unreadable, and compares the outputs with a normal build (macOS only).

```sh
make build/host/test_s3_ble_crypto build/host/test_s3_ble_host build/host/test_s3_ble_p256
build/host/test_s3_ble_crypto && build/host/test_s3_ble_host && build/host/test_s3_ble_p256
make build/host/test_s3_ble_ll && build/host/test_s3_ble_ll
make build/host/test_s3_ble_core && build/host/test_s3_ble_core
make test-s3-ble
```
