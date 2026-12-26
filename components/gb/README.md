# Game Boy core

An emulator of the original Game Boy (DMG) as a library: [gb.h](include/gb/gb.h) is all of it.
Nothing here allocates, does I/O or uses floating point. It needs `memcpy` and `memset`. No game,
no boot ROM and no test ROM comes with it. Game Boy is a trademark of Nintendo, named here only to
say what the core is compatible with.

It is a port of the Game Boy core in [SolOS](https://github.com/Arkazzae/SolOS), rebuilt around
events and lines for a small in-order processor.

## Memory

| | Bytes |
| --- | --- |
| `gb_t` on the ESP32-S3, with 8 KiB of work RAM and 8 KiB of video RAM | 17,040 |
| Cartridge RAM, from the caller | 0 to 131,072 |
| Code and constants, `-O2` | about 18,700 |
| Code and constants, `-Os` | about 14,200 |

A game with 32 KiB of RAM needs 49,808 bytes with the console. The
[Game Boy app](../../apps/gameboy) requests a 200 KiB block with `OS_LARGE` for the
console, cartridge RAM, clock and cache of ROM banks.

The ROM comes in banks of 16 KiB through a callback. Two are in use at a time, so it can be flash
mapped as a whole or two pages read from a card.

## How it runs

The CPU counts machine cycles and compares them with the time of the next event: a point of the
line where the picture unit changes, an overflow of the timer, a bit on the link port. The timer
and the sound are brought up to date when a game looks at them. HALT goes straight to the next
event.

A line is drawn in one go as mode 3 starts, from the registers at that moment. Changes in the
middle of a line do not show.

The sound is worked out in integers at the rate the caller asks for. Each sample is the average of
the channels over its time, and a high-pass filter stands for the console's output capacitor. There
is no other low-pass filter: at 11,025 Hz the highest notes and the noise alias a little.

Functions marked `GB_HOT` run for every instruction, line or sample. The macro is empty. A build
can define it to put them in RAM.

## What is not there

- The Game Boy Color. A cartridge that runs only on it is refused with `GB_COLOR_ONLY`.
- Save states. The state has pointers only in `gb->link`.
- The OAM corruption bug, MBC1 multicarts, a second console on the link port, and controllers other
  than MBC1, MBC2, MBC3 and MBC5.

`tests/test_gb.c` runs the core on programs written in the test.
