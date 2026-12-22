# The radio under the network manager

[../../wifi/radio.c](../../wifi/radio.c) joins the PHY
([phy.md](phy.md)) and the receive driver ([wifi-mac.md](wifi-mac.md)) into
the `s3_wifi_radio_t` of [../../wifi/manager.h](../../wifi/manager.h). This
file holds the choices and the numbers behind them. The tags are those of
wifi-mac.md: [measured] on a device, with the run's folder in the lab,
[static] from code or a toolchain, [hypothesis] not yet seen on a device.
Numbers from the host's register model or a calculation are hypotheses and
say so.

## On the device

Two runs of 30 searches, one every 4 s, with the manager, the scheduler and
this driver as they ship, from RAM, receive only [measured,
20261222-052419-wifi-scan-1 and 20261222-052917-wifi-scan-2]:

* The one network the computer beside it heard above -75 dBm was found in 60
  of 60 searches. In every second one the CPU was held for 33 ms out of 66.
* A search takes 1.6 to 1.7 s, a retune at most 1.3 ms.
* A start takes 36 to 44 ms in 9 to 11 slices, the longest 3.3 ms, and 752
  bytes of the stack.
* After each of the six stops the memory was watched for 500 ms. Nothing
  wrote to it. That is a sample, not a proof.
* The ring never ran empty. At most 8 frames waited in one turn.

The first run also found BSSID filter 0 open while the baseband came on. The
PHY code now closes that bank too, and the second run was clean.

## Start

| Step | Time |
| --- | --- |
| `phy_start`, with a wait of 92 ms for the temperature sensor | 126 ms [measured, 20261222-033842-ob-n1] |
| `phy_start` since that wait is fixed, of which the DC loop takes 24 | 34 ms [hypothesis, the difference] |
| `wifi_mac_start` | 58 us [measured, 20261222-033842-ob-n1] |

A turn of 34 ms would be seen on the screen and heard in the player, so the
start is cut into slices of 2 ms, one on each turn. The manager calls it
every 2 ms, so a start takes about ten turns [measured, 20261222-052917-wifi-scan-2].

If the first attempt fails, `phy_start` takes the power away for 5 ms and
begins again. The driver gives turns back during that wait too, so the
slices stay as short and the start takes about twice as long. No start on the
device has needed it yet.

The PHY code is not split into states. It runs on a fiber, and its 4 KiB
stack lies in the receive buffers, which nobody uses before the MAC starts.
The PHY code stays as it was measured, and the start costs no memory.

A slice may end only where no other user of a shared register can be hurt:

* in a delay of the PHY code;
* after 64 reads of one register in a row, which is a wait for the hardware.

The PHY code changes shared registers by reading them and writing them back,
and neither place lies between the two. A wait on the analog bus does not
count: a command is on its way there, and the battery reading and the random
source use the same bus.

## Stop

1. Baseband off.
2. Receiving off.
3. MAC into reset, where it stays. The end of a reset turns receiving on
   with an old ring base (wifi-mac.md, section 11), so the next PHY start ends this one.
4. PHY off.

That a MAC in reset writes nothing more to memory held in six stops
[measured, see above]. The Wi-Fi power domain stays on.

`stop()` in the middle of a start cancels the fiber. It must not be called
from a fiber. `s3_wifi_ask` with `LINK_WIFI` off leads there, and so does
`s3_wifi_recall`: call both from the scheduler's stack.

Before `phy_start` turns the baseband on, the driver turns receiving off. If
that does not hold, the baseband stays off and the start fails with
`S3_RADIO_NOT_QUIET`.

## Search

The manager's search was already passive: `LINK_SCAN` sends nothing, and the
station's own scan ignores a refused probe request and goes on listening. A
join that cannot send ends as out of reach.

* A dwell of 120 ms starts with the retune. A retune takes at most
  1.3 ms [measured, 20261222-052917-wifi-scan-2], so 118 ms are left for a beacon every 102.4 ms.
* Of the beacons sent during 21 dwells of 8 s, 99.5 % and 99.8 % arrived for
  two networks at -75 dBm, and 98.6 % and 96.4 % for two at -79 dBm
  [measured, 20261222-041114-left-1]. A search hears one or two beacons of a network, so it should
  miss one in reach in at most a few of 100 searches.
* A network without a name is not listed. The manager keeps the channel, and
  asks by name there when it joins, which needs a transmitter.
* On the last turn of a dwell frames may still wait in the ring. The search
  now empties it, for at most 20 ms, before it leaves the channel. The MAC
  driver keeps the channel of frames that wait over a retune.
* Between searches nobody empties the ring. The next search begins with up to
  16 old frames, at most 30 s old, from the last channel.

## Interrupt or polling

Polling. The CPU is held for 13 ms by a picture sent as strips by DMA, for 26
ms by a whole picture from the CPU and for 33 ms by strips without DMA
(measured with the display driver, 2026-12-22). Loss in percent, for random arrivals, a CPU held half of the time
and 8 frames taken every 2 ms in the other half
[hypothesis, calculated]:

| Frames a second | Held | 8 buffers | 16 | 32 |
| --- | --- | --- | --- | --- |
| 60 | 33 ms | 0.0 | 0.0 | 0.0 |
| 240 | 13 ms | 0.4 | 0.0 | 0.0 |
| 240 | 33 ms | 9.0 | 0.1 | 0.0 |
| 500 | 13 ms | 7.9 | 0.0 | 0.0 |
| 500 | 26 ms | 23.2 | 2.8 | 0.0 |
| 500 | 33 ms | 29.6 | 8.1 | 0.0 |
| 1,000 | 13 ms | 29.1 | 5.3 | 0.0 |
| 1,000 | 33 ms | 41.7 | 29.6 | 6.7 |

Earlier runs heard 8 to 60 frames a second on a channel, with at most two
waiting [measured, 20261221-233743-nab-1]. 16 buffers lose nothing there. An interrupt would only
move frames from the ring to a second buffer, so it needs the memory of the
larger ring as well. Ask again when data flows: a download is a few hundred
frames a second, and its sender waits for our answers.

## Memory

Sizes from the Xtensa toolchain [static].

| Item | Bytes |
| --- | --- |
| `radio.memory` with 16 buffers | 26,288 |
| of which descriptors and buffers, 16 x (12 + 1,604) | 25,856 |
| with 8 buffers | 13,360 |
| with 32 buffers | 52,144 |
| `s3_wifi_need()`: the manager's 5,504 bytes and the radio's | 31,792 |
| `s3_radio_t`, static | 80 |
| `radio.c`, code | 1,931 |

The descriptors and buffers must be in internal RAM that DMA reaches,
0x3FC00000 to 0x3FCFFFFF, for the descriptor link is 20 bits wide. The other
432 bytes need not be, but lie in the same block. The block is aligned to 16.

## What the system must give

* **Clock.** The CPU must run from the PLL, or the start fails with
  `S3_RADIO_BAD_CLOCK`: only then is the APB clock 80 MHz. The native system
  switches to the PLL [at its start](../../clock.md). When that fails it runs
  at 40 MHz, without the radio. A start reads the clock once and counts its
  delays in cycles, so the clock may change only while the radio is off, that
  is while `s3_phy_owner()` says free.
* **Random.** `vault_random` fits the hook. It uses the PHY's own code for the
  analog bus, and no ROM routine
  ([phy.md, "Who uses the analog bus"](phy.md#who-uses-the-analog-bus)). It
  keeps the CPU for about 2.5 ms, so do not call it where a frame waits for its
  acknowledgement. A search needs no random source.
* **One owner.** The PHY serves Wi-Fi or Bluetooth, not both. Both take it
  through [../owner.h](../owner.h).
* **Address.** The station uses the factory's address: words 0x60007044
  (the last four octets, the first of them on top) and 0x60007048 (15:0, the
  first two) of the eFuse block's read-only copy [header, the field table of
  BLOCK1]. No eFuse command is needed to read them.
* **Memory.** 31,792 bytes with the manager's part, aligned to 16, in
  [../../wifi/system.c](../../wifi/system.c). It must lie from 0x3FC88000 to
  0x3FCF8000. The last 32 KB are free only while the data cache has 32 KB.
  With the cache off, a RAM image had the memory at 0x3FCF0000: all 16
  buffers were filled, nothing beside them changed, and nothing changed
  after a stop [measured, 20261222-065922-wifi-scan-3]. Beside a working
  cache it has not been tried.

## Transmitting

Without `S3_WIFI_TX`, `send()` returns false and `radio.o` names no function
of the transmit driver, which [../../tests/wifi_quiet.py](../../tests/wifi_quiet.py)
checks. With the switch the driver runs against a model only.
