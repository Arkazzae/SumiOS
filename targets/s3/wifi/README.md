# Native Wi-Fi station

This folder holds the hardware-independent half of a Wi-Fi client for
the native ESP32-S3 build. It joins open, WPA2-PSK and WPA3-Personal
networks on 2.4 GHz. The packaged board links it with the receive driver
([mac.c](mac.c)), which a lab image has run on a device, and shows nothing
of it yet. The transmit driver
([mac_tx.c](mac_tx.c)) has run only against a model on the host. It is
off at compile time, so a normal build cannot transmit.

It is written from IEEE 802.11-2020, FIPS 180-4, FIPS 197 and RFCs
2104, 3394, 3610, 4493, 5869, 8018 and 9380. It uses no Espressif library or ROM routine.

## Files

| File | Contents |
| --- | --- |
| [crypto.c](crypto.c) | SHA-1, HMAC-SHA1, PBKDF2, the 802.11 PRF, AES-128, key wrap and CCM |
| [wpa3.c](wpa3.c) | HMAC-SHA256, the SHA-256 KDF, AES-CMAC and the BIP check |
| [sae.c](sae.c) | The SAE handshake as a job in steps, on P-256 from [../crypto](../crypto/ec_map.h) |
| [frame.c](frame.c) | Beacon, probe, authentication, SAE, association, deauthentication and SA Query frames, the RSN elements, 802.11 and Ethernet II data |
| [ccmp.c](ccmp.c) | CCMP for data and unicast management frames, nonce and AAD, packet numbers and replay counters |
| [eapol.c](eapol.c) | The 4-way and group key handshakes as a supplicant |
| [station.c](station.c) | The state machine |
| [manager.c](manager.c), [manager.h](manager.h) | Known networks, search, reconnection, address, time, and when the radio is on |
| [driver.h](driver.h) | The interface a MAC/PHY driver implements |
| [mac.c](mac.c), [mac.h](mac.h) | Receive side of the ESP32-S3 MAC: RX ring, sniffer mode, polling |
| [mac_tx.c](mac_tx.c), [mac_tx.h](mac_tx.h) | Transmit side: one queue, retries, automatic ACK. Empty without `WIFI_MAC_TRANSMIT` |
| [on.h](on.h) | The product's one switch, `S3_WIFI_ON` |
| [radio.c](radio.c), [radio.h](radio.h) | The radio for the manager: PHY and both drivers, started in slices, and the runs of the product |
| [system.c](system.c), [system.h](system.h) | Wi-Fi in the running system: memory, clock, random source, address, one task |
| [mac_io.h](mac_io.h) | Register access for both halves |

## Station

The station runs on three inputs: received frames, `wifi_tick()` and
user calls (`wifi_scan`, `wifi_connect`, `wifi_disconnect`, `wifi_send`).
It reads time from the driver and compares only differences, so the
millisecond counter may wrap. It never allocates memory.

1. `wifi_connect` checks the passphrase (8 to 63 printable ASCII
   characters) and starts PBKDF2. Each tick runs 64 iterations.
2. The scan listens on each enabled channel for 120 ms. With
   `active` set, it also sends a probe request for the SSID. It keeps
   up to `WIFI_SCAN_MAX` networks (16 by default) and replaces the weakest when full. While
   connecting it keeps only networks with the wanted SSID.
3. It picks an access point with the SSID and the expected security: the
   strongest with SAE, or the strongest with PSK if none has SAE. It
   authenticates with open system or SAE and associates. The association
   request carries the AP's rates and an RSN element for CCMP and PSK, or
   for CCMP, SAE, the PMKID and management frame protection.
4. The supplicant answers message 1 and installs keys after message 3.
   Then data flows. Received frames become Ethernet II for the IP stack.
5. Every wait has a deadline. Authentication and association each send
   three times, 300 ms apart. Each handshake message has 2 s, and the
   whole handshake at most 6 s, because unauthenticated repeats of
   message 1 must not hold the station. Ten seconds without a beacon
   count as a lost link.
6. A failed attempt waits 1 s, then 2, 4 and up to 32 s, and scans
   again. After six failed attempts the station stops. A deauthentication
   while connected is reported and restarts the count. After SAE the
   station does not come back by itself, see below.
7. If the AP does not answer message 2, or refuses our SAE confirm, in two
   attempts, the station reports a likely wrong passphrase and stops.

All limits are in `wifi_config_t`. `wifi_default_config` has the values
above.

### Security

| Network | Result |
| --- | --- |
| No privacy bit, no RSN element | Open, supported |
| RSN with PSK, CCMP pairwise and CCMP group | WPA2-PSK, supported |
| SAE, CCMP, BIP-CMAC-128 and management protection at least capable | WPA3-Personal, supported |
| The same with PSK next to SAE (transition) | WPA3-Personal; PSK is not used |
| SAE without management protection, with PSK | WPA2-PSK, supported |
| SAE without management protection, or with another group management cipher | Refused |
| PSK alone with management protection required | Refused |
| No PSK AKM, including 802.1X | Enterprise, refused |
| TKIP pairwise only, or a TKIP group cipher | Refused |
| Privacy bit without an RSN element | WEP or WPA1, refused |
| Malformed RSN element or version other than 1 | Refused |

An RSN element that ends early takes the defaults of 9.4.2.24: CCMP
and 802.1X. A version-only element is therefore enterprise. Refused
networks are reported with `WIFI_EVENT_UNSUPPORTED` and the reasons.

The station ignores a message 1 or 3 whose replay counter is not
greater than the last one with a valid MIC. A repeated message 3 with a
new counter gets message 4 again in the clear, without reinstalling the
PTK or resetting packet numbers. A GTK that is already installed with
the same key ID and octets is not reinstalled, after a group rekey or a
PTK rekey. Its receive counter keeps running, so old broadcasts stay
replays. The station keeps a copy of the installed GTK for this check,
also when the hardware holds the key. Message 3 must carry exactly the AP's RSN element
from its beacon. Otherwise the station leaves with reason 17.

### WPA3-Personal

**The handshake.** SAE runs with group 19, P-256 and SHA-256. If the
beacon offers hash-to-element (RSNXE), or demands it (rate selector 123),
the station uses it. Otherwise it uses hunting and pecking. An AP that
asks for a token gets the same commit again with the token, at most three
times per attempt. A lost commit or confirm is repeated after 1 s, three
sends in all. Each confirm has a new counter.

A commit is dropped if its status does not match the method, its group is
not 19, its scalar is not between 2 and n - 1, its coordinates are not
below p, its point is not on the curve, or its scalar or element is our
own. Nothing is computed from it, and the wait for a good one goes on.

**Keys.** The key frames use descriptor version 0: AES-CMAC and the
SHA-256 KDF. Message 3 must carry an IGTK and repeat both the RSN element
and the RSNXE of the beacon. If somebody has taken hash-to-element out of
the beacon, message 3 shows it and the station leaves with reason 17.

**Which security.** Where any AP of the network offers SAE, SAE is used,
at any signal strength. **A failed SAE never falls back to PSK**, whether
the password is wrong or the AP's SAE is broken. The frames that say "no"
to SAE have no signature. If they could start a fallback, anybody nearby
could send them, answer as a WPA2 copy of the network, and guess the
password offline from our message 2. A network whose SAE is broken is
therefore out of reach until its owner repairs it or turns WPA3 off.

This choice is made anew in each scan. The station does not remember that a
network had SAE. If only a WPA2 copy is heard, because the real AP is away
or jammed, it joins the copy as any WPA2 station would, and message 2
can be attacked offline. A long password is the only help there.

**What a failure means.**

| What happens | Reported as |
| --- | --- |
| Status 15 for our confirm, in two attempts | Wrong password |
| No answer to three confirms while the AP still beacons, in two attempts | Wrong password |
| Status 77 or 13: no group 19, or no SAE at all | Unsupported, after all attempts |
| No commit, no more beacons, or any other status | Failed, after all attempts |
| The 4-way handshake fails after SAE | Failed: the password was right |

Status 15 has no signature either. An attacker nearby can cause a false
"wrong password", as with WPA2, but cannot learn anything from it.

**Management frame protection** is required with SAE. Once connected:

* deauthentication and disassociation to us must be encrypted with the
  pairwise key. They have a replay counter of their own;
* those to everybody must carry a valid BIP element: right key ID, a
  higher packet number, the right MIC under the IGTK. A new IGTK comes with
  message 3 or a group rekey. The same IGTK again keeps its number;
* one in the clear is ignored. If its reason is 6 or 7, the AP may have
  restarted and lost our keys. The station then sends up to five protected
  SA Queries in one second. Without a protected answer the link is lost;
* a protected SA Query from the AP gets a protected answer;
* our own goodbye is encrypted.

Before the keys are installed, and on WPA2 networks, a deauthentication in
the clear is obeyed as before.

**After the link is lost** the station reports it and is idle. It would
need the password for a new SAE handshake, and the password is wiped once
connected. The manager takes it from the store and joins again. PBKDF2
still runs first in every join, because the network may turn out to be
WPA2. On a WPA3-only network that work is wasted.

### Constant time

What does not depend on the password or on our secrets:

* Hunting and pecking always runs 40 rounds and picks the first point with
  masks. Hash-to-element has no search. Square roots and inversions raise
  to a public exponent. No branch and no table index in
  [ec_map.c](../crypto/ec_map.c) and [sae.c](sae.c) depends on a secret.
* [ec.c](../crypto/ec.c) multiplies with a ladder of one complete addition
  and one doubling for every bit, and selects with masks.
  [bn.c](../crypto/bn.c) and [bn_soft.c](../crypto/bn_soft.c) use loops
  of fixed length and masked selection.
* MICs and tags are compared without an early exit.

This was checked in the compiled code, not only in the source. An
instruction simulator ran the Xtensa objects at `-Os` from the password to
our commit, with two passwords of eight letters and two pairs of secrets
for each method. Every instruction and every address read was the same. The
first such run was not: the compiler had turned the carries of 64-bit sums
into branches, in code that TLS and Bluetooth share. `bn.h` now adds in a
way that needs none. The check is not part of the tests, and another
compiler or option can bring the branches back.

What does:

* The length of the password, in the number of hash blocks.
* AES uses S-box tables. That concerns CCMP, CMAC and key unwrap, not the
  password element.
* All of this counts instructions and addresses. It assumes that the chip's
  multiplier takes the same time for every value. Nobody has measured time
  or power on a device.
* If no round finds a point, the attempt fails. That is one password and
  address pair in about 2^40.

## Driver interface

[driver.h](driver.h) defines `wifi_driver_t`. A driver provides:

* `send`: queue one MPDU without FCS. The driver adds the FCS and handles
  acknowledgements and retries. The `encrypt` flag asks the hardware to
  encrypt the frame with the pairwise key installed at that moment.
  Without it the frame goes out as given, even while a hardware key is
  installed. A repeated message 4 uses this;
* `set_channel`: tune to channels 1 to 13;
* `set_filter`: our MAC address, and a BSSID or none during scans;
* `install_key`: pairwise and group CCMP keys with the receive counter.
  Return true to take over encryption. The station then exchanges
  plaintext frames with the driver and keeps no receive counters for
  that key;
* `milliseconds`: a monotonic time source;
* `random`: random octets for the SNonce.

The driver hands every received frame to `wifi_receive()` with the
RSSI, the channel and a `decrypted` flag. Everything runs on one task.
Group frames that the AP relays back from our own address are dropped.

The driver sets `decrypted` only for a frame that arrived protected and
that it decrypted with an installed key. Before that it checks the MIC,
that the key matches the address (pairwise for unicast, group with the
frame's key ID for group addresses) and that the packet number is
greater than the last one accepted for that key and TID. Management frames
have one more counter. After SAE, hardware that takes the pairwise key must
also handle unicast deauthentication, disassociation and action frames.
BIP stays in the station. The hardware
or the driver must do the replay check; the station cannot. Frames
that fail a check are dropped.

On a protected network the station drops data frames that arrive
without the Protected bit and without `decrypted`. Anyone can send
such a frame with the AP's address. EAPOL frames are the exception:
their MIC protects them.

## Receive driver

[mac.c](mac.c) drives the receive half of the ESP32-S3 Wi-Fi MAC at
`0x60033000`. The register facts come from
[../radio/notes/wifi-mac.md](../radio/notes/wifi-mac.md). It does not
bring up the PHY. The caller powers and calibrates the PHY and passes a
`tune()` hook for channel changes.

What it does:

* `wifi_mac_start` resets the MAC through the caller's `reset()` hook,
  wakes it, masks and clears its interrupts and turns off the address
  filter in all four slots. It then sets the RX fields, enters sniffer
  mode, links the descriptor ring with canaries and turns RX on.
* `wifi_mac_poll` takes finished descriptors in ring order. A
  descriptor is finished when the hardware has set `eof`. The hardware
  leaves the owner bit set, so the driver does not wait for it. Each
  buffer goes back to the hardware at once, behind the old tail, with
  the reload handshake. If the hardware ran out, the driver writes the
  ring base again.
* Frames are checked before delivery: `rx_state` 0, a length from 14
  bytes to the buffer size, and an intact trailing canary. A frame that
  spans several descriptors is dropped and counted.
* `wifi_mac_filter` keeps frames from one BSSID in software.
* `wifi_mac_driver` fills a `wifi_driver_t`. `send()` refuses every
  frame and `install_key` is NULL. `set_filter` ignores our own address:
  it is never loaded into an address slot.

What it never does:

* Transmit. It writes no TX queue, TX configuration or response
  register.
* Enable an address filter slot (bit 16 of `0x60033064 + 8i`). That
  bit also makes the hardware acknowledge frames sent to the address.
  `wifi_mac_quiet()` reads all four slots and the start fails with
  `WIFI_MAC_ACK_ON` if one is still enabled.

Size with the Xtensa toolchain at `-Os`: 2,048 bytes, of which 300
are read-only tables, no data. `wifi_mac_t` holds the state. The
caller provides the descriptors (12 bytes each) and the buffers
(`WIFI_MAC_BUFFERS(count, size)`, 1604 bytes per 1600-byte buffer).

The driver is polled and uses no interrupt.

## Transmit driver

[mac_tx.c](mac_tx.c) adds sending to a started receive driver. **It has
never run on a device.** The facts behind it come from reading code, not
from measurements; the
[notes](../radio/notes/wifi-mac.md) mark each one and list the steps for
a first transmission in section 13.

Three things must happen before a frame leaves:

1. The build sets `-DWIFI_MAC_TRANSMIT=1`. Without it `mac_tx.c` compiles
   to nothing.
2. `wifi_tx_arm` opens a run with a limit on frames, on frames per second
   and on time. Before that no transmit register is written and automatic
   ACK stays off. When a limit is reached, the run closes, waiting frames
   are dropped and automatic ACK goes off.
3. The PHY's `power()` hook names its output power for the channel and
   rate, and the power is within the caller's cap. There is no default
   hook, so by default every frame is refused. A cap left at zero means
   0 dBm.

| Limit | Lab build | Product (`-DWIFI_TX_PRODUCT=1`) |
| --- | --- | --- |
| Attempts per run, repeats included | 2,000 | 4,000 |
| Attempts in any 1,000 ms, across runs too | 50 | 400 |
| Time on the air in any 1,000 ms | not limited | 200 ms |
| Length of a run | 10 minutes | 10 seconds |
| Power cap | 8 dBm | 8 dBm |
| Channels | 1 to 13 | 1 to 13 |

The product needs a run for as long as Wi-Fi is on, so it renews a short one
with `wifi_tx_renew`. When nobody renews it, sending ends within 10 seconds.
The time on the air is worked out from the size and the rate of each attempt:
at 1 Mbit/s the 200 ms are 16 frames of 1,500 bytes, at 6 Mbit/s 98.

These limits do not count acknowledgements, because the hardware sends
those by itself. They are bounded in time only: automatic ACK is on
while a run is open, the station has a BSSID and the PHY vouches for its
power. Software turns it off, so it needs `wifi_tx_poll` to keep running.

How it works:

* `send()` copies the frame into one of up to four buffers, so the caller
  may reuse its own at once. It takes only management and data frames
  from our own address, and refuses `encrypt`.
* One frame at a time goes to hardware queue 0. The driver fills in the
  duration, draws the backoff and writes the start bits last. The
  hardware adds the FCS and waits for the ACK.
* Without an ACK the frame is repeated with the Retry bit and a doubled
  window, up to `tries` attempts. The second half of the attempts uses the
  basic rate. Group frames are sent once.
* A frame older than 200 ms is dropped. If the hardware reports nothing
  for 60 ms, the driver takes the frame back. If the frame had already
  left and the report still does not come, the driver closes the run and
  refuses another until the MAC is reset.
* The station changes channel and filter right after a frame. Each frame
  keeps the channel and the ACK setting it was queued with.
* `set_filter` with a BSSID loads our address into address filter 0, which
  turns automatic ACK on. During a scan it is off.
* `install_key` is NULL. CCMP and its replay checks stay in software; the
  notes give the reasons in section 8.

Call `wifi_tx_poll` in place of `wifi_mac_poll`. A late poll loses no
completion, only time. The receive ring sets the real deadline: a frame
that was acknowledged and then found no buffer is not sent again.

Size with the Xtensa toolchain at `-Os`: 3,314 bytes of code and constants,
no data. `wifi_tx_t` takes 364 bytes, of which 200 are the times of the
last 50 attempts, and 256 with the limits of the product. Each buffer takes 1,560 bytes and a 12-byte descriptor,
all from the caller. A build without the switch grows by 0 bytes.

## Manager

[manager.c](manager.c) goes from a saved network to a link that the
services can use. Its store keys and bytes are those of 0.1.0-alpha.6,
and so are its limits, states and texts. It needs `S3_WIFI`, the
service room in [../svc](../svc/README.md) and a radio described by
`s3_wifi_radio_t`, which [radio.c](radio.c) provides.

**When the radio is on.** A service holds the radio while it uses the
network. A search, a join from settings and the daily clock connection
hold it too. It goes off 30 seconds after the last user. Turning Wi-Fi
off ends everything at once. The USB link is a separate, private link
and never carries services.

**Which network.** The last network is tried first, on its last channel.
If it does not answer, the manager listens on all channels, 120 ms each,
and joins the strongest known network. A known name without a password is not joined if ours has one, and the
other way round. Of several access points with one name, WPA3 goes before
WPA2. Known networks that were not heard are
then asked for by name on the channels where a hidden network sends.

**The list from outside.** The [USB Portal](../net/README.md#networks) reads it with
`s3_wifi_known` and changes it with `s3_wifi_remember` and `s3_wifi_forget`.
Flash comes first, and the list in memory changes only after it. A name that
is there gets the new password in its place and is tried again. The network
in use ends when it is forgotten. Neither call starts the radio.

**What can go wrong.** A wrong password is told apart from an absent
network. Other known networks are still tried, and a wrong password is not
tried again until a service asks anew. After other failures the manager
tries again while a service waits, after 2 seconds, then 4 and up to 64.
Lost beacons and a deauthentication end the address and every connection,
then the same steps run again. The manager moves to another access point
only after the link is lost.

**The link.** After the handshake the manager attaches the link to the
service stack, waits up to 10 seconds for DHCP and then reports it
online. The clock is asked for when it is unset or a day old, or on
"sync now". A search while online leaves the channel for about 1.6 seconds.

**Passwords.** They stay in the store. One is copied into the borrowed
memory for a join and wiped once the network is joined or given up. The
station holds a copy until it is connected. After WPA2 it keeps the
derived key until it disconnects, after WPA3 nothing that could join
again. The PMK is not
stored: it opens the same network as the password, and deriving it takes
about half a second at one tick every 2 ms.

**Borrowed memory.** `s3_wifi_need()` bytes hold the station and the
driver's ring. `s3_wifi_recall()` takes them back at once: a connection
says goodbye and ends, and every key is wiped. Without the memory a
request ends with "No memory for Wi-Fi". When memory is lent again,
a service that still waits gets its connection.

### What the manager tells

`s3_wifi_joined` tells the network it is joined to, with a signal that follows
its beacons, a quarter of the way with each. `s3_wifi_near` tells each
name that the last search heard, with the channel, signal and security of its
strongest access point, and `s3_wifi_loudest` the strongest signal of any on a
channel, with a name or without. The security is what the beacon says, also
for a network that this station cannot join. A search that did not end tells
nothing, and what it heard goes with the borrowed memory. `s3_wifi_searching`
and `s3_wifi_searched` say when to look. This takes 733 bytes of code and 64
of the borrowed ones. [Toolkit](../svc/README.md#toolkit) uses it.

## Radio

[radio.c](radio.c) powers and calibrates the PHY in slices of 2 ms, one on
each turn, then starts the receive driver. `stop()` leaves the MAC in
reset, so that nothing writes to the borrowed memory. It is polled. Without
`-DS3_WIFI_TX=1` it only listens: a search works, a join does not. On a
device it found the one strong network in 60 of 60 searches. The
measurements and choices are in
[../radio/notes/wifi-driver.md](../radio/notes/wifi-driver.md).

## In the system

[system.c](system.c) is what the runtime and the shell call. It owns the
driver, runs the manager as one task and gives both what they need. The
runtime arms the task, tells it when the display goes dark and logs its
lines. The shell's requests go through it. The rows for Wi-Fi stay hidden
without `S3_WIFI_ON`. While they are hidden the radio stays off, also if settings converted from 0.1.0-alpha.6 have Wi-Fi on, for
nobody could switch it off. The stored switches and networks are not changed.

**The switch.** `S3_WIFI_ON` in [on.h](on.h) is the one switch of the
product, and it is off. `S3_WIFI_ON=1 sh build.sh --apps` turns on the
manager, the rows, sending in `radio.c`, `mac_tx.c` and `txpower.c` together. It
shows Wi-Fi and what needs it, the Store and the [Portal over
Wi-Fi](../net/README.md#over-wi-fi). Bluetooth has a flag of its own. A build for the chip with only some
of the parts stops with an error, and `wifi_quiet.py` checks the linked image.

**Memory.** A buffer of its own, 31,792 bytes, that the radio's DMA reaches.
The app page is not touched: an app, the card, a file transfer or the Portal
can start at any time and Wi-Fi goes on. The radio has the buffer while the
Wi-Fi switch is on. A build of all these files needs `WIFI_SCAN_MAX=4`.

**One owner.** The PHY serves Wi-Fi or Bluetooth.
[../radio/owner.h](../radio/owner.h) gives it to the first that asks. Wi-Fi
takes it with the first turn of a start and gives it back when the radio is
off. The CPU clock may change only while nobody has it.

**Off, from any state.** Each of these works at once, also in the middle of
a start:

| What happens | What it does |
| --- | --- |
| Wi-Fi is switched off | Radio off, memory zeroed and free |
| `s3_wifi_close`, for an app that gets the memory or for a sleep that stops the clocks | The same, until `s3_wifi_open`. On a service fiber it takes effect on the next turn |
| The display goes dark | Radio off if no service holds it and nothing is joining. Otherwise as soon as that ends, without the 30 seconds |

**When it does not start**, the user reads why: Bluetooth has the radio, the
CPU runs from the crystal, there is no memory, or it did not start. Then,
and after a start that needed a second attempt, `s3_wifi_line` has the
numbers for the log. They stay in `s3_wifi_radio_facts` for a status page.

## Memory

Sizes come from `xtensa-esp32s3-elf-gcc` 15.2 with `-Os`.

| Item | Bytes |
| --- | --- |
| `wifi_station_t`, all state | 7,600 |
| of which the scan table, 16 × 192 | 3,072 |
| of which the frame buffer | 1,554 |
| of which the Ethernet buffer, also for PBKDF2 (168) and SAE (1,476) | 1,520 |
| of which two CCMP keys, 2 × 336 | 672 |
| of which the supplicant | 352 |
| of which the installed GTK copy | 16 |
| of which the password and the PMK of WPA2 | 96 |
| AES S-box and inverse, built on first use | 512 |
| Code, seven files: `crypto.c`, `wpa3.c`, `sae.c`, `frame.c`, `ccmp.c`, `eapol.c`, `station.c` | 22,718 |
| Code, `../crypto/ec_map.c`. The curve and SHA-256 are shared with TLS | 2,143 |
| Deepest stack: receive, EAPOL, key unwrap, or an SAE step | about 1,800 |

Each entry removed from `WIFI_SCAN_MAX` saves 192 bytes. The macro must
have the same value in every file. The manager only scans for one named
network with the station, so four entries are enough. Then:

| Item | Bytes |
| --- | --- |
| `manager.c`, code | 7,460 |
| `manager.c`, static | 140 |
| Borrowed: station, target and signal table | 5,504 |
| `radio.c`, code | 1,931 |
| `system.c` and `owner.c`, code | 1,350 |
| `system.c` and `owner.c`, static, with the 80 of `s3_radio_t` | 220 |
| Borrowed: the driver's ring of 16 buffers and state, `radio->memory` | 26,288 |

## PBKDF2 cost

The PMK takes 4096 iterations for each of two 20-byte blocks. That is
16,384 SHA-1 compressions plus eight for the setup.

* Host, Apple M5, `-O2`: 2.24 ms (best of 20 runs).
* Xtensa object at `-Os`, counted by an instruction simulator: 8,845
  instructions per iteration for both blocks, 72.5 million in all.
* ESP32-S3 at 240 MHz, estimated: about 0.3 s. The `-O2` compression
  loop executes about 50 instructions per round. Assuming about 55 cycles
  per round from internal RAM, one compression takes about 4,400
  cycles. Code running through the flash cache will be slower. This has not been measured.

At 64 iterations per tick, each tick costs about 2.4 ms, spread over 128 ticks.
`wifi_sha1_compress` points to the software compression function. The
chip's SHA engine can continue from a saved state (see
[vault_engine.c](../vault_engine.c)), so a hardware version can replace it
without changing PBKDF2.

## SAE cost

One tick spends 40,000 multiply-adds of 32 bits, as TLS and Bluetooth do.
Counted by the same instruction simulator, on the Xtensa objects at `-Os`:

| | Hash-to-element | Hunting and pecking |
| --- | --- | --- |
| Our commit | 54 ticks, 53.9 million instructions | 102 ticks, 56.4 million |
| Shared secret and keys, after the AP's commit | 45 ticks, 48.8 million | 45 ticks, 48.8 million |
| Longest tick | 1.18 million | 1.18 million |

At one instruction per cycle and 240 MHz the longest tick takes about 5 ms,
twice as long as one of PBKDF2, and the whole handshake 0.43 s of work.
Real code waits for memory too, so expect more. This has not been measured
on a device. `sae_budget` in `wifi_config_t` makes the ticks shorter: a bit
of the ladder, 3,328 multiply-adds, is the least a tick can do.

## Not done yet

* Transmission on a device. The transmit driver has run only against a
  model, and its PHY power hook does not exist yet.
* HT rates, A-MPDU, RTS/CTS, more than one queue, rate control and
  hardware CCMP in the transmit driver.
* The CPU on the PLL ([notes](../radio/notes/wifi-driver.md)). While the
  product's switch is off the build only listens, and the shell must not offer
  Wi-Fi: every join would end with "The network is out of reach".
* WPA3 on a device or against a real access point. Only the simulated one
  has seen it.
* SAE with other groups than 19, password identifiers, SAE-PK, the 192-bit
  mode, GCMP and other group management ciphers than BIP-CMAC-128.
* Management frame protection with WPA2-PSK, beacon protection, and a
  memory of networks that had WPA3 (transition disable).
* Enterprise, TKIP and WEP.
* Fragmentation, A-MSDU, power save, roaming, PMKSA caching, HT and WMM
  association, 5 GHz and regional channel rules.

## Tests

`make test` runs these suites. The C code runs under ASan and UBSan:

* [test_wifi_crypto.c](../tests/test_wifi_crypto.c): published vectors.
  These are FIPS 180-4 and RFC 2202 for SHA-1 and HMAC, and RFC 6070
  for PBKDF2, except the 16,777,216-iteration case. They also cover the
  J.4 passphrase vectors including "password"/"IEEE", PRF test case 1
  from J.3, FIPS 197, RFC 3394 4.1, RFC 3610 packet 1 and the CCMP
  vector from J.6.4.
* [test_wifi_frames.c](../tests/test_wifi_frames.c): beacons, every
  security case above, frame builders, data conversion, every prefix
  of a beacon and 200,000 random or mutated frames.
* [test_wifi_station.c](../tests/test_wifi_station.c): PBKDF2 over ticks,
  a failing random source, beacon loss, a scan among 20 stronger
  networks and random frames in every state. It also feeds the
  supplicant and CCMP exact-size random frames, and messages 3 and
  group messages whose wrapped key data is random but whose MIC is valid.
* [test_wifi_radio.c](../tests/test_wifi_radio.c): the radio on models of the
  PHY and the MAC. A failed start, a stop in the middle of one, a ring that
  overflows, a frame while stopping and a retune with frames in the ring.
  Built a second time with the transmit driver.
* [test_wifi_system.c](../tests/test_wifi_system.c): the manager and the
  radio under `system.c`, on the same models. Every way to turn Wi-Fi off,
  after every turn of a start and through a search, with and without a
  service that waits. Then the PHY is free, nothing reaches the memory, and
  the next search works. Also the owner, and the reason for each refusal.
* [test_wifi_mac.c](../tests/test_wifi_mac.c): the receive driver
  against a model register file and a model DMA engine. It checks the
  start sequence, that no TX register and no address filter enable bit
  is ever written, 1000 frames over several ring laps with and without
  overruns, rejected frames (bad state, bad length, split frames,
  overwritten canaries) and 20,000 random frames.
* [test_wifi.py](../tests/test_wifi.py) drives the station through
  [a pipe](../tests/wifi_bridge.c). An access point and authenticator
  in Python run the scan, authentication, association and 4-way
  handshake. They then exchange CCMP data both ways, including QoS and
  group frames. The test covers replays, bad MICs, a lost message 4,
  group rekeying, PTK rekeying with the same and a new GTK,
  deauthentication, a wrong passphrase, an RSN mismatch, repeated
  message 1, key offload to the driver, legacy networks
  and active probing. With offload it checks that injected plaintext
  without the `decrypted` flag is dropped, and that a repeated
  message 4 is sent with encryption off. The Python side
  computes keys with `hashlib` and its own AES, CCM and key wrap.
* [test_wifi_sae.c](../tests/test_wifi_sae.c): the point map against RFC
  9380 J.1.1, AES-CMAC against RFC 4493, and SAE against the values that
  hostapd's unit tests quote as "IEEE Std 802.11-2020, Annex J.10". They
  were copied from there, not from the standard, which was not at hand.
  Then bad scalars, bad points, reflections and unusable secrets, and that
  every password takes the same number of steps.
* [test_wifi_wpa3.py](../tests/test_wifi_wpa3.py): an access point with
  SAE, management frame protection and SA Query. Its arithmetic is
  [its own](../tests/wifi_wpa3.py), written with plain integers. It covers
  both methods, WPA3-only and transition networks, WPA2 copies, tokens, bad
  and replayed commits, lost frames, a wrong password, refusals, bad key
  messages, forged and genuine deauthentication, replays, rekeying of
  every key and hardware keys.
  [wifi_wpa3_mutants.py](../tests/wifi_wpa3_mutants.py) takes one check
  out at a time and expects a test to fail for each.
* [test_wifi_tx.c](../tests/test_wifi_tx.c): the transmit driver against
  [a model](../tests/wifi_tx_model.h) of the registers, descriptors, queue
  and clock. The model checks the order of register writes, every field
  of a started frame and that nothing is written outside a run. Attempts
  can end with an ACK, no ACK, a collision, a busy medium, a stuck queue,
  a late or missing report, an error or a report in the same poll. The
  tests cover all limits, repeats, channel and filter changes, closing a
  run at any moment, and 300 random runs.
* [test_wifi_tx.py](../tests/test_wifi_tx.py): the station on the transmit
  driver on that model, against the access point of `test_wifi.py`. The
  handshake tests, except key offload, run on a clean medium and four bad
  ones. There a key recorder stands in for `install_key` and the station
  runs on the access point's clock. One more association with data both
  ways uses the driver exactly as `wifi_tx_driver` fills it in.
* [wifi_quiet.py](../tests/wifi_quiet.py): a build without the switch
  holds no transmit code. With the Xtensa toolchain installed it also
  compares the linked images octet for octet. It fails if anything but
  the host tests turns the switch on.
* [test_wifi_manager.py](../tests/test_wifi_manager.py) runs the manager,
  station, IP stack, service room, HTTP client and store in
  [one process](../tests/wifi_manager_bridge.c) with virtual time. Python
  plays the access points with DHCP, DNS, NTP and HTTP servers behind
  them. Access points go away, move to another channel, change their
  password, send garbage or stay silent. The test also checks that the
  stored bytes are in the form that 0.1.0-alpha.6 wrote. `make test-s3-wifi-mutants` breaks
  the manager and the WPA3 code in a copy, one fault at a time, and expects a
  failure for each.

The transmit model is written from the notes. It shows that the driver
follows them, not that they are right.

[wifi_tx_mutants.py](../tests/wifi_tx_mutants.py) breaks the driver in
56 ways and expects a test to fail for each. It takes five minutes or
more and is not part of `make test`.

```sh
make build/host/test_s3_wifi_crypto build/host/test_s3_wifi_sae build/host/test_s3_wifi_frames build/host/test_s3_wifi_station build/host/test_s3_wifi_mac build/host/test_s3_wifi_tx
build/host/test_s3_wifi_crypto && build/host/test_s3_wifi_sae && build/host/test_s3_wifi_frames && build/host/test_s3_wifi_station && build/host/test_s3_wifi_mac && build/host/test_s3_wifi_tx
make test-s3-wifi
python3 targets/s3/tests/wifi_tx_mutants.py
```
