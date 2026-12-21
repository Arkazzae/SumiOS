# Native Wi-Fi station

This folder holds the hardware-independent half of a Wi-Fi client for
the native ESP32-S3 build. It joins open and WPA2-PSK networks on
2.4 GHz. The code is not linked into any firmware image. A lab image has
run the receive driver ([mac.c](mac.c)) on a device. The transmit driver
([mac_tx.c](mac_tx.c)) has run only against a model on the host. It is
off at compile time, so a normal build cannot transmit.

It is written from IEEE 802.11-2020, FIPS 180-4, FIPS 197 and RFCs
2104, 3394, 3610 and 8018. It uses no Espressif library or ROM routine.

## Files

| File | Contents |
| --- | --- |
| [crypto.c](crypto.c) | SHA-1, HMAC-SHA1, PBKDF2, the 802.11 PRF, AES-128, key wrap and CCM |
| [frame.c](frame.c) | Beacon, probe, authentication, association and deauthentication frames, the RSN element, 802.11 and Ethernet II data |
| [ccmp.c](ccmp.c) | CCMP encryption, nonce and AAD, packet numbers and replay counters |
| [eapol.c](eapol.c) | The 4-way and group key handshakes as a supplicant |
| [station.c](station.c) | The state machine |
| [manager.c](manager.c), [manager.h](manager.h) | Known networks, search, reconnection, address, time, and when the radio is on |
| [driver.h](driver.h) | The interface a MAC/PHY driver implements |
| [mac.c](mac.c), [mac.h](mac.h) | Receive side of the ESP32-S3 MAC: RX ring, sniffer mode, polling |
| [mac_tx.c](mac_tx.c), [mac_tx.h](mac_tx.h) | Transmit side: one queue, retries, automatic ACK. Empty without `WIFI_MAC_TRANSMIT` |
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
3. It picks the strongest network with the SSID and the expected
   security. It authenticates with open system and associates. The
   association request carries the AP's rates and an RSN element
   for CCMP and PSK.
4. The supplicant answers message 1 and installs keys after message 3.
   Then data flows. Received frames become Ethernet II for the IP stack.
5. Every wait has a deadline. Authentication and association each send
   three times, 300 ms apart. Each handshake message has 2 s, and the
   whole handshake at most 6 s, because unauthenticated repeats of
   message 1 must not hold the station. Ten seconds without a beacon
   count as a lost link.
6. A failed attempt waits 1 s, then 2, 4 and up to 32 s, and scans
   again. After six failed attempts the station stops. A deauthentication
   while connected is reported and restarts the count.
7. If the AP does not answer message 2 in two attempts, the station
   reports a likely wrong passphrase and stops.

All limits are in `wifi_config_t`. `wifi_default_config` has the values
above.

### Security

| Network | Result |
| --- | --- |
| No privacy bit, no RSN element | Open, supported |
| RSN with PSK, CCMP pairwise and CCMP group | WPA2-PSK, supported |
| PSK and SAE, management protection capable but not required | WPA2-PSK, supported |
| SAE only, or SAE with management protection required | WPA3, refused |
| PSK with management protection required | Refused: no BIP yet |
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
greater than the last one accepted for that key and TID. The hardware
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

| Limit | Ceiling |
| --- | --- |
| Attempts per run, repeats included | 2,000 |
| Attempts in any 1,000 ms, across runs too | 50 |
| Length of a run | 10 minutes |
| Power cap | 8 dBm |
| Channels | 1 to 13 |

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
last 50 attempts. Each buffer takes 1,560 bytes and a 12-byte descriptor,
all from the caller. A build without the switch grows by 0 bytes.

## Manager

[manager.c](manager.c) goes from a saved network to a link that the
services can use. It follows the release's radio component: the same
store keys and bytes, limits, states and texts. It needs `S3_WIFI`, the
service room in [../svc](../svc/README.md) and a radio described by
`s3_wifi_radio_t`. No such radio exists yet, so only host tests run it.

**When the radio is on.** A service holds the radio while it uses the
network. A search, a join from settings and the daily clock connection
hold it too. It goes off 30 seconds after the last user. Turning Wi-Fi
off ends everything at once. The USB link is a separate, private link
and never carries services.

**Which network.** The last network is tried first, on its last channel.
If it does not answer, the manager listens on all channels, 120 ms each,
and joins the strongest known network. A known name with other security
than the saved one is not joined. Known networks that were not heard are
then asked for by name on the channels where a hidden network sends.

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
station keeps the derived key until it disconnects. The PMK is not
stored: it opens the same network as the password, and deriving it takes
about half a second at one tick every 2 ms.

**Borrowed memory.** `s3_wifi_need()` bytes hold the station and the
driver's ring. `s3_wifi_recall()` takes them back at once: a connection
says goodbye and ends, and every key is wiped. Without the memory a
request ends with "Not enough memory for Wi-Fi". When memory is lent again,
a service that still waits gets its connection.

## Memory

Sizes come from `xtensa-esp32s3-elf-gcc` 15.2 with `-Os`.

| Item | Bytes |
| --- | --- |
| `wifi_station_t`, all state | 7,600 |
| of which the scan table, 16 × 188 | 3,008 |
| of which the frame buffer | 1,554 |
| of which the Ethernet buffer | 1,514 |
| of which two CCMP keys, 2 × 344 | 688 |
| of which the supplicant | 344 |
| of which the installed GTK copy | 16 |
| of which PBKDF2 | 168 |
| AES S-box and inverse, built on first use | 512 |
| Code, all five files | 15,357 |
| Deepest stack: receive, EAPOL, key unwrap | about 1,700 |

Each entry removed from `WIFI_SCAN_MAX` saves 188 bytes. The macro must
have the same value in every file. The manager only scans for one named
network with the station, so four entries are enough. Then:

| Item | Bytes |
| --- | --- |
| `manager.c`, code | 7,346 |
| `manager.c`, static | 140 |
| Borrowed: station, target and signal table | 5,480 |
| Borrowed: the driver's ring and state | `radio->memory` |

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

## Not done yet

* Transmission on a device. The transmit driver has run only against a
  model, and its PHY power hook does not exist yet.
* HT rates, A-MPDU, RTS/CTS, more than one queue, rate control and
  hardware CCMP in the transmit driver.
* The PHY on its own. A lab image still brings it up with Espressif's
  library.
* A radio for the manager: `start()`, `stop()` and `ready()` over the MAC
  driver and the PHY.
* WPA3 (SAE), management frame protection (BIP), enterprise, TKIP and WEP.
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
  message 1, key offload to the driver, WPA3-only and legacy networks
  and active probing. With offload it checks that injected plaintext
  without the `decrypted` flag is dropped, and that a repeated
  message 4 is sent with encryption off. The Python side
  computes keys with `hashlib` and its own AES, CCM and key wrap.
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
  password, send garbage or stay silent. The test also reads the stored
  bytes with the release's own check. `make test-s3-wifi-mutants` breaks
  the manager in a copy, one fault at a time, and expects a failure for each.

The transmit model is written from the notes. It shows that the driver
follows them, not that they are right.

[wifi_tx_mutants.py](../tests/wifi_tx_mutants.py) breaks the driver in
56 ways and expects a test to fail for each. It takes five minutes or
more and is not part of `make test`.

```sh
make build/host/test_s3_wifi_crypto build/host/test_s3_wifi_frames build/host/test_s3_wifi_station build/host/test_s3_wifi_mac build/host/test_s3_wifi_tx
build/host/test_s3_wifi_crypto && build/host/test_s3_wifi_frames && build/host/test_s3_wifi_station && build/host/test_s3_wifi_mac && build/host/test_s3_wifi_tx
make test-s3-wifi
python3 targets/s3/tests/wifi_tx_mutants.py
```
