# Game Boy core

An emulator of the original Game Boy (DMG) and Game Boy Color (CGB) with a single public
header, [gb.h](include/gb/gb.h).
Nothing here allocates, does I/O or uses floating point. It needs `memcpy` and `memset`. No game,
no boot ROM and no test ROM comes with it. Game Boy is a trademark of Nintendo, named here only to
say what the core is compatible with.

It is a port of the Game Boy core in [SolOS](https://github.com/Arkazzae/SolOS), rebuilt around
events and lines for a small in-order processor.

## Memory

| | Bytes |
| --- | --- |
| `gb_t` on the ESP32-S3, with 8 KiB of work RAM and 8 KiB of video RAM | 17,080 |
| `gb_color_t` for CGB, including 24 KiB of extra work RAM and 8 KiB of extra video RAM | 32,902 |
| Cartridge RAM, from the caller | 0 to 131,072 |
| Code and constants, `-O2` | about 22,100 |

A game with 32 KiB of RAM needs 49,848 bytes on DMG or 82,750 bytes on CGB. The
[Game Boy app](../../apps/gameboy) requests a 200 KiB block with `OS_LARGE` for the
console, cartridge RAM, clock and cache of ROM banks. It can use a larger block if available.

The ROM comes in banks of 16 KiB through a callback. Two are in use at a time, so it can be flash
mapped as a whole or two pages read from a card.

## How it runs

Give `gb_init` a `gb_host_t.color` buffer to enable Color. The high bit of header byte
`0x143` selects CGB mode. A DMG cartridge leaves the extra buffer untouched. With no buffer,
dual-mode cartridges run in DMG mode and CGB-only cartridges return `GB_COLOR_ONLY`.

The CPU compares elapsed time with the next display, timer or serial event. HALT goes
straight to the next event. Each CPU machine cycle advances the display by four dots or,
after a CGB speed switch, two dots. The audio and cartridge clock keep their normal rates.
General and HBlank DMA copy 16 bytes at a time through the selected memory banks.

A line is drawn in one go as mode 3 starts, from the registers at that moment. Changes in the
middle of a line do not show. The line callback receives DMG shades 0–3, or CGB indices
0–31 for background and window pixels and 32–63 for sprites. Decode the current palette
as little-endian 15-bit colours, red in the low five bits. Index 64 is a blank white pixel.
Callers caching converted colours can clear `palette_dirty` after refreshing that cache.

The sound is worked out in integers at the rate the caller asks for. Each sample is the average of
the channels over its time, and a high-pass filter stands for the console's output capacitor. There
is no other low-pass filter: at 11,025 Hz the highest notes and the noise alias a little.

Functions marked `GB_HOT` run for every instruction, line or sample. The macro is empty. A build
can define it to put them in RAM.

## What is not there

- Save states. The state has pointers only in `gb->link`.
- The OAM corruption bug, MBC1 multicarts, link and infrared peers, and controllers other
  than MBC1, MBC2, MBC3 and MBC5.

`tests/test_gb.c` runs the core on programs written in the test.
