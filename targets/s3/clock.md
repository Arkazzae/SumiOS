# CPU clock

What the ESP32-S3 needs to run the CPU at 240 MHz and the APB bus at
80 MHz, what it starts from, and who notices the change.

Evidence tags: `[measured]` read on a Cardputer ADV, with the lab run;
`[header]` open ESP-IDF v6.1.1 C or header, retold; `[external]` a
document, TRM is the ESP32-S3 technical reference manual v1.8 and DS the
datasheet v2.2; `[static]` disassembly of the revision 0 mask ROM or of
our own code; `[hypothesis]` our inference.

## Registers

| Register | Fields |
| --- | --- |
| `SYSCLK_CONF` `0x600C0060` | 9:0 divider less one (reset 1), 11:10 source (0 crystal, 1 PLL, 2 RC), 18:12 crystal MHz, read only |
| `CPU_PER_CONF` `0x600C0010` | 1:0 CPU speed from the PLL (0, 1, 2: 80, 160, 240 MHz), 2 the PLL runs at 480 MHz (reset 1), 3 keep the clock gate open in WAITI (reset 1) |
| `RTC_OPTIONS0` `0x60008000` | 6, 8, 10 force the analog bus, the PLL's bus and the PLL off; 7, 9, 11 force them on |
| `ANA_CONF0` `0x6000E040` | 3 PLL calibration may run, 2 it is held stopped, 24 it is done |
| `RTC_DATE` `0x600081FC` | 18:13 the six LDO slaves, a set bit is a slave off |

The first two are [external: TRM 7.2 and 17.5], the others [header].

The divider applies to the crystal and the RC clock only. From the PLL
the APB clock is 80 MHz and the clock of the AES and SHA engines
160 MHz, at every CPU speed. From the crystal both equal the CPU clock
[external: TRM tables 7.2-1 to 7.2-5].

## What the chip starts from

| Start | Source | CPU and APB | Evidence |
| --- | --- | --- | --- |
| ROM download mode (USB) | crystal, divided by 1 | 40 MHz | `SYSCLK_CONF` `000a8000`, `CPU_PER_CONF` `0000000c` [measured: 20261222-025036] |
| ROM boot from flash | crystal, divided by 2 | 20 MHz | [static], below |
| QEMU | says PLL, 80 MHz | not modelled | `000a8401`, `00000000`; writes are ignored |

The boot from flash is not a PLL state. The only store to `SYSCLK_CONF`
in the ROM sits in `ets_set_xtal_div`. Its only caller is
`usb_download_init`, which sets the divider to 1 and multiplies the
frequency it was given by the divider it found. `boot_prepare` only reads
the divider, for the ROM's delay function; it sets UART0 up for the bare
40 MHz of the crystal. Nothing in the ROM writes `CPU_PER_CONF`
[static]. So the reset value stays: the crystal divided by 2, 20 MHz
[external: TRM 7.2.4.1 and register 17.20]. A watchdog, a software system reset and the USB
reset are core resets, which reset these registers too [external: TRM
table 7.1-1]. A reset of the CPU alone keeps them, so the PLL can still
be the source then.

`s3_clock_mhz` knows no 20 MHz, so a system that only looked at the registers
would stop at `!clock` after a boot from flash, as the loader starts at 20 MHz.
On a Cardputer ADV the system starts from flash and passes this point.

## PLL

The analog block `0x66` on the internal bus holds the settings
([bus](radio/notes/phy.md#analog-blocks-regi2c)).

| Register | Value for 480 MHz from 40 MHz | |
| --- | --- | --- |
| 2, 3, 4, 5, 6 | `50 08 6b 80 73` | [measured] |
| 9, bits 1:0 | 3 | [measured] |
| 8 | `c3` or `c4` | read only: 7 locked, 6 calibration ended, 5 and 4 out of range, 3:0 the result [header] |

These were the same in all 47 lab dumps from 20261221-153522-a1-pre1 to
20261222-033842-ob-n1. All of them follow a boot of the installed release.

- Before that the release clears bits 6, 8 and 10 of `RTC_OPTIONS0`, opens
  the calibration (bit 2 clear, bit 3 set), writes the settings, waits
  for bit 24, waits 10 us more and holds the calibration stopped (bit 3
  clear, bit 2 set) [header].
- Core resets do not reset the block: the dumps in download mode show the
  settings. `ANA_CONF0` does go back: it reads `2100e408`, calibration
  open and done [measured].
- The USB serial port takes 48 MHz from this PLL. It works in download
  mode, where no code has set the PLL up, so the PLL must run from power
  on with settings of its own [hypothesis]. Those settings are unknown.
- Never switch the PLL off, also not on the way back to the crystal: the
  port would go with it.
- Never write its settings while the CPU runs from it.

## Supply

Two regulators, for the digital domain and for the RTC domain, take a
5-bit voltage code from the analog block `0x6D`. The digital code is in
register 6, the RTC code in register 4, and bit 7 selects them.

| | Registers 4 and 6 | Codes |
| --- | --- | --- |
| Our board at 240 MHz, all 47 dumps | `9f 9a` | RTC 31, digital 26 [measured] |

- The voltage at a code differs from chip to chip. Block 1 of the eFuse
  holds the factory's record, laid out in the table below: the voltage at
  code 20 and the voltage of one code more, for both regulators, each as the
  distance from a typical chip, and the digital code the chip passed with at
  240 MHz [external: ESP-IDF `soc/rtc.h`, `rtc_init.c`].
- The digital code for 240 MHz is the lowest one that gives 1.3 V, but at
  most three above the tested one. The RTC code is the lowest one that
  comes within 25 mV of the digital voltage. Both lie in 15 to 31, so no
  record gives more than 1.327 V [external: the same].
- We use the record of block versions 1.1 and later 1.x. A chip without it,
  without a band-gap trim or with a tested code below 12 stays at 80 MHz on
  the supply as it is. The reference takes a fixed pair there, we do not
  guess. Version 0.1 has a record too, but no trim: the reference has such a
  chip measure its own, which we have not built.
- The supply dips when the clock goes up and overshoots when it goes
  down. So on the way up the codes come first, then 40 us, then
  the LDO slaves, then the clock. On the way down it is the reverse:
  clock, codes, 40 us, slaves [header].
- The slaves share the load. The reference has three on up to 40 MHz, four
  at 80, five at 160 and all six at 240 [header].
- Every analog voltage follows the band gap, whose trim is in eFuse too.
  After a power-on the reference copies it to block `0x61` just before the
  regulator codes: register 6 takes it, then bit 6 of register 5 puts it in
  force [header]. We do so at every start, for the record holds only with the
  trim. Our board reads `47 49` in registers 5 and 6 [measured]. It survives
  a core reset, and the reference's radio code moves it with the temperature
  ([tracking](radio/notes/phy.md#periodic-tracking)).

| eFuse field | Address, bits | Unit | Typical chip |
| --- | --- | --- | --- |
| RTC, one code more | `0x60007054` 19:13 | 0.1 mV | 19.8 mV |
| digital, one code more | `0x60007054` 26:20 | 0.1 mV | 21.1 mV |
| RTC at code 20 | `0x60007054` 31:27 and `0x60007058` 2:0 above them | 2 mV | 1.0181 V |
| digital at code 20 | `0x60007058` 10:3 | 2 mV | 1.0841 V |
| tested digital code | `0x60007058` 15:11 | code | none |
| band-gap trim | `0x6000706C` 20:13 | code | none |
| block version, minor and major | `0x60007050` 26:24, `0x6000706C` 1:0 | | |

The top bit of the first four is a sign, the rest the size. On our board
the result must be 26 and 31.

## Order of the switch

It runs from RAM, before the first picture, with interrupts masked. A
call at 240 MHz changes nothing. The codes are worked out from eFuse just
before it, from flash: resident RAM is short.

1. Source to the crystal, then divider 1. Read back. If the source did
   not move (QEMU), stop here and report what runs.
2. Band-gap trim, regulator codes, 40 us, all LDO slaves on. Without a
   record, or when one of them does not read back, the speed will be 80 MHz.
3. PLL power, 480 MHz selected, calibration open. Write the settings.
   Wait for done and then for the lock, both with a limit. Hold the
   calibration stopped.
4. Speed 240 or 80 MHz, then the source to the PLL. Read back.

A failure in 3 or 4 leaves the crystal, divided by 1. The system starts
at 40 MHz with everything but the radio. The rescue does only
step 1: it must not depend on the PLL.

80 MHz needs no change of the supply: Espressif's boot loader runs every
ESP32-S3 at 80 MHz from the PLL before anything has written a regulator
code [header: `bootloader_clock_init.c`, `rtc_clk.c`; `rtc_init.c` runs later,
in the application]. That is how we know the highest clock for a chip
without a record.

`clock.c` reaches the analog bus with a few lines of its own. The radio's
`analog.c` reads a table from flash and calls through pointers. This code
changes the flash clock under itself, so it stays in RAM and reads no flash.

## Seen on a board

2026-12-22, a Cardputer ADV with 0.1.0-alpha.6 installed, everything from RAM
after a USB reset ([clock probe](../../tests/device/clock/README.md),
[display probe](../../tests/device/display/README.md)):

- 40 to 240 MHz in 320 us, with the band-gap trim in 363 us. The CPU at
  240.000 MHz by SYSTIMER and 240.003 by the host's frames, the APB at 80.000.
- 2882 rounds of pattern, memory and SHA-256 in 60 s, none wrong, each of
  exactly 4,995,630 cycles.
- 0.1.0-alpha.6 leaves the same PLL settings, regulator codes and band-gap trim
  as our start writes, register 13 of block `0x6D` included.
- Bus, card, flash and entropy give the same answers at both speeds. 512
  sectors of the card take 425 ms instead of 960, 256 KB of flash through the
  cache 121 ms instead of 243, and 61 ms at divider 2.
- A picture by DMA takes 13.1 ms, a real one composed on the way 13.1 to
  13.3 ms, of which composing is 8.5 ms. The CPU's way takes 27.7 ms.

## Only a power-on can show

Every run so far began with a USB reset after a running system, which keeps
the analog blocks. The [clock probe](../../tests/device/clock/README.md) with
`--fresh` prints these before it changes anything:

- the PLL block and `ANA_CONF0` before any calibration, and whether the first
  one locks as fast as the later ones,
- registers 4, 6 and 13 of block `0x6D`: the codes the hardware starts with,
  and whether bit 7 is set. With the bit clear we refuse the codes and stay at
  80 MHz,
- the LDO slaves and `RTC_OPTIONS0`,
- registers 5 and 6 of block `0x61`: the band gap without its trim.

Without a trim in force it then goes to 80 MHz at most. The first start of
the system itself, or `--fresh --trim`, is the first to write one there.

The start value of `SYSCLK_CONF` needs a boot from flash. The ROM's download
mode has set the divider before any code of ours can read it. The loader
could print it on UART0.

## Flash and cache

- The two flash controllers run at 80 MHz when the CPU runs from the PLL
  at 480 MHz [header]. In download mode they run at 40 MHz: a line of the
  cache fills in 1131 CPU cycles at divider 4, the time of 283 bits
  [measured: 20261222-025036]. Whether the divider by 2 of a flash start
  halves that too is open.
- Our loader's header asks for DIO and divider 2, and the ROM sets just
  that in the emulator. That gives 40 MHz on the wire from the PLL,
  20 MHz or less before.
- 0.1.0-alpha.6 reads the same chip at 80 MHz QIO, so 40 MHz DIO is inside
  what it does every day.
- The reference switches with the caches in use, from code in RAM, and
  adjusts the flash timing only for its tuned modes [header]. Ours is not
  one of them. A line fetch in flight sees the clock change between
  edges. No fetch is started by the switch itself [static].
- With the CPU at its speed the system reads the flash
  [faster than the header says](flash_speed.md), after a check.

## The loader

It runs before all this, and its time goes into software hashes. The ROM
hands over at 20 MHz, and the loader first sets the divider to 1.
Counted in the emulator, one instruction a nanosecond, with the loader's
flags: SHA-256 takes 115 instructions a byte, a P-256 signature 15 to 28
million. Each instruction takes at least one cycle, so these are the least
times:

| Start | Work | 20 MHz | 40 MHz |
| --- | --- | --- | --- |
| Factory system, 724,768 bytes | hashed once | 4.2 s | 2.1 s |
| Signed slot of 1.25 MB | hashed twice, by `intact` and by `s3_load_image` | 15.1 s | 7.5 s |
| Each slot with a signed header | one signature | 0.8 to 1.4 s | 0.4 to 0.7 s |

The flash adds some 290 clocks for 64 bytes, as DIO sends two bits a clock
after 24 clocks of command and address: for the slot 0.6 s at 20 MHz on the
wire, 1.2 s at 10. The clock probe measures the cycles of the same hash.

That is one register write. The wire then runs at 20 MHz at
most, half the crystal and half of what the header allows. UART0 does not
notice. The ROM's delay function would count short, but none of its flash
functions the loader calls uses it [static]. The PLL stays the system's work:
without the regulator codes it gives 80 MHz, and hashing the slot once
instead of twice saves just as much without its waits and failures.

## Who notices

"Rate" is what the block's own clock does when the CPU goes from 40 to
240 MHz and the APB from 40 to 80 MHz.

| Block | Clock source today | Rate | To change |
| --- | --- | --- | --- |
| Delays and deadlines on CCOUNT: `panel.c`, `display.c`, `show.c`, `bus.c`, `card/spi.c`, `card/blocks.c`, `ir.c`, `usb.h`, `usb/mmio.c`, `vault_random.c`, `guard.c`, `runtime.c` | CPU, scaled by `s3_ticks_us` | six times | the clock and `s3_ticks_us` in one step before `s3_panel_init`. `display.c` keeps deadlines in cycles between calls, so never inside a picture |
| `s3_ram_start` | none. A counted wait on its error path | shorter | nothing. It runs before the switch |
| Scheduler, `s3_idle_until` | CCOUNT and CCOMPARE1 | wraps after 17.9 s, not 107 s | nothing. Every wait is far shorter |
| SPI2, display by CPU | crystal, divided by 2, 20 MHz | same | nothing |
| SPI2, display by DMA | crystal undivided, 40 MHz | same | nothing. Runs without an error with the APB at 80 MHz [measured] |
| GDMA | AHB, follows the APB clock | twice | nothing. Feeds the display without an error at 80 MHz [measured] |
| LEDC, backlight | crystal | same | nothing |
| SPI3, card | crystal, 400 kHz and 20 MHz | same | nothing |
| I2C, keyboard and sensors | pins driven by software, 5 us half periods | same | nothing |
| I2S0, codec | crystal | same | nothing. The start polls 2000 times for a flag that needs a few sample clock cycles |
| RMT, infrared | crystal | same | nothing |
| UART0 | crystal | same | nothing |
| USB serial port | PLL, 48 MHz | same | keep the PLL on |
| USB OTG | PHY 48 MHz, bus AHB | bus twice | nothing. The turnaround of 6 PHY clocks covers a slower bus [hypothesis]. Never run at 80 MHz |
| MWDT0, trial of the loader | APB / 40000 | twice: 8 s, not the 16 s of the loader | nothing. A new system feeds it every 500 ms from its first picture on |
| MWDT0, guard | APB / 40000 | twice | nothing. `s3_guard_start` takes 2 ticks per ms unless the clock is 40 |
| RTC watchdog | RTC slow clock | same | nothing |
| TIMG0 and TIMG1 timers, SYSTIMER | not used. SYSTIMER counts 16 MHz from the crystal | same | nothing |
| AES and SHA engines | 160 MHz from the PLL, else the CPU clock | four times | nothing. The 4096 polls cover a block at any ratio |
| Digital ADC, `vault_random.c` | APB / 4 / 3 | 3.3 to 6.7 MHz, the limit is 5 MHz | divide the APB clock by 8 when it is 80 MHz |
| RTC ADC, battery | RTC fast clock | same | nothing |
| Temperature sensor | RTC fast clock by default | same | nothing. Read with the radio only |
| SPI0, flash and cache | see above | 40 to 80 MHz, the wire half of it | nothing. Right after, the system [takes the wire to 80 MHz](flash_speed.md) |
| SPI1, flash writes by the ROM | see above | same as SPI0 | nothing. No flash call of ours reaches the ROM's delay, which counts cycles |
| PHY, `analog_delay` | a loop of 8 instructions, 80 a microsecond | shorter, still 2.6 us per us | the comment, which claims less |
| Wi-Fi driver | reads the speed itself | runs at all | nothing. It refuses anything below 80 MHz |
| RAM images over USB | `s3_ticks_us` is the constant 40 | none | nothing. They do not switch |

SPI sources are bit `SPI_MST_CLK_SEL` (0 crystal), UART `SCLK_SEL` 3,
RMT `SCLK_SEL` 3, LEDC `APB_CLK_SEL` 3, I2S `TX_CLK_SEL` 0 and the digital
ADC `CLK_SEL` 2 (APB) [external: TRM register chapters]. MWDT takes the
APB clock [external: TRM 13.2.2.1], SYSTIMER the crystal divided by 2.5
[external: TRM 11.3], both ADC clocks end at 5 MHz [external: TRM 39.3].

## Power

Current of the chip alone in Modem-sleep, all peripheral clocks on
[external: DS table 5-9].

| CPU | Waiting in WAITI | One core loading 32-bit data |
| --- | --- | --- |
| 40 MHz | 18.8 mA | 21.8 mA |
| 80 MHz | 36.1 mA | 42.6 mA |
| 160 MHz | 42.3 mA | 54.6 mA |
| 240 MHz | 47.6 mA | 65.9 mA |

Waiting at 240 MHz costs 29 mA more than at 40 MHz. Most of it, 17 mA, is
the PLL and the 80 MHz bus, which 80 MHz has too.

Proposal, not built: go down to 80 MHz in `s3_idle_until` for waits longer
than about a millisecond. Only the speed field changes, so the PLL, the
APB clock and every block above stay as they are. It saves at most 11 mA
while waiting. It needs deadlines that do not count CPU cycles, so SYSTIMER
in place of CCOUNT in every row of the first line. The dip and
overshoot rules apply twice for each wait. Letting WAITI close the clock
gate (`CPU_PER_CONF` bit 3) has the same condition and may save more.
Measure both before choosing.

Whatever is built: the clock may change only while `s3_phy_owner()` is
`S3_PHY_FREE` ([owner.h](radio/owner.h)). The radio reads the clock once, at
its start, and counts its delays in cycles. The system's start changes the
clock before anything can own the PHY.
