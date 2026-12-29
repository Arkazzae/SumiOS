# Flash speed

The system runs from flash, and each miss of the caches waits for it. The
loader's header asks for DIO at 40 MHz, the slowest there is. At each start
[flash_speed.c](flash_speed.c) goes to QIO at 80 MHz, or to DIO at 80 MHz where
the chip has no quad lines on or fails its check with them. That holds for the
whole system, always. There is no setting for it. Only a start whose check fails
for DIO at 80 MHz too stays at DIO, 40 MHz.

Evidence tags are those of [clock.md](clock.md); GD is the datasheet of the
GD25Q64E, revision 1.6.

## Why not in the loader's header

There it would be one byte. But an update over the air does not replace the
loader, so a board that is already with its owner would never get it. The
loader also has no way back: if the ROM cannot read the chip at the speed of the
header, nothing starts any more. The system can try, check and go back,
and an update that gets it wrong still goes back to the other slot. So the
loader and its header stay as they are, byte for byte.

## The three settings

Only SPI0, the controller of the caches, changes.

| | As found | DIO, 80 MHz | QIO, 80 MHz |
| --- | --- | --- | --- |
| `CTRL` `0x60003008` | `00AC2008` | same | `012C2008` |
| `CLOCK` `0x60003014` | `00010001`, by 2 | `80000000`, undivided | `80000000` |
| `USER2` `0x60003020`, command | `BBh` | same | `EBh` |
| `USER1` `0x6000301C`, clocks before the data | 4 | same | 6 |
| Pads CS, CLK, Q, D | the drive of a reset, 2 | drive 1 | drive 1 |
| Pads HD and WP, GPIO27 and 28 | GPIO, pulled up | same | the controller's, past the GPIO matrix, drive 1 |

`USER` and `CACHE_FCTRL` are the same for both modes. The ROM's DIO setup turns
on the phases for command, address, dummy and data, and lets the caches use the
command of `USER2`; its QIO setup writes the same bits [static].

The registers and values are what the ROM and ESP-IDF v6.1.1 use [static]
[header]. The core clock of the controllers is 80 MHz from the PLL and
less from the crystal, so this runs right after
[the CPU clock](clock.md), and not at all without the PLL. At 80 MHz with one
edge the reference tunes nothing [header], and the flash in the package is
rated for 80 MHz [external: DS table 1-1, note 2]. The chip takes both commands
with these clocks up to 104 MHz [external: GD page 16].

**No read is continued.** After the address the controller sends the chip's mode
byte with all lines high. Only 1,0 in its bits 5:4 would let the next read go
without a command [external: GD page 26]. So nothing stays in the chip that a
reset of the CPU, a watchdog or the button could trip over, and the ROM sets
both controllers up anew at each start.

## The quad lines

Bit 1 of status register 2 (`35h`) turns IO2 and IO3 from write protect and hold
into data. It is not volatile. The system only reads it, and never writes a
status register: a failure there could take the chip's protection or its
start with it. Boards that ran an older system on ESP-IDF have it on, since that
system's loader set it.

QIO needs the bit, and a maker known to have it in that place: GigaDevice,
Winbond, Boya, TH, and XMC's `20 40xx`. Any other chip gets DIO at 80 MHz.

The ROM has a call that sets the mode, `esp_rom_spiflash_config_readmode`. **It
must not be used.** For quad modes it writes the status register if the bit is
clear, and for the others it can clear it [static].

## Reads, writes and erases by call

[flash.c](flash.c) goes through the ROM, and the ROM through SPI1, with registers
of its own. Those stay as the ROM left them, DIO at 40 MHz, so every such call
sends exactly what it always did. The caches are off meanwhile. With the quad
lines on, the chip still takes the commands for one and two lines.

## The check

Before the new setting stays, the caches read 36 to 38 lines of 32 bytes at the
old speed, then 128 times at the new one, from the chip each time. One wrong bit
takes everything back. If a round is faster than the wires allow, the cache
answered by itself, and that counts as a failure too. When QIO fails, all
registers go back first, and DIO at 80 MHz gets the whole check from there. If
two reads differ at the old speed already, nothing is tried.

- Four lines are a pattern: all data lines change together, any two against
  each other, one while the rest hold, and once after a long rest. That is what
  makes a line late or disturbs its neighbour.
- The others lie in the image where the offset has a single bit set, or
  all bits below one, and at its end. So each address line below the size of the
  image is seen at both levels.

It runs from internal RAM with the instruction cache off, before CPU1 and
before the first interrupt, so nothing wrong can stay in a cache.

A start needs that code once, so it is no resident code. It is linked in flash as
one piece, at the start of the image's code ([mapped.ld](boot/mapped.ld)). The
start copies it to its stack, which the instruction bus reaches too, compares the
copy and calls it there. [ramcheck.py](ramcheck.py) holds the image to that: each
way and each constant in the piece stays inside it or leads to the ROM.

It costs about 1.5 million cycles, 6 ms, at QIO and 10 ms at DIO [hypothesis:
from the clocks of a line]. The start reports the measured time.

It cannot see what comes later: a chip that gets slower when it is hot or the
battery is low, an error rarer than one in 1.2 million bits, and the flash
behind the image.

## What a start says

After the line `C` the system sends two more over USB serial, in hexadecimal:

| Line | First | Second | Third |
| --- | --- | --- | --- |
| `M` | a byte each: asked for, status register 2, reasons, setting | `CTRL` now | `CLOCK` now |
| `N` | maker, type and capacity | CPU cycles for a line, 16 bits as found and 16 bits now | CPU cycles for all of it |

A setting is 0 as found, 1 DIO at 80 MHz, 2 QIO at 80 MHz. The byte of reasons
has two digits. The second is for the last setting that was tried. The first is
why QIO was given up before it, or 0. So `0202 0002` is QIO, `0202 5001` DIO at
80 MHz after QIO read something else, and `0202 5500` neither.

| Reason | |
| --- | --- |
| 0 | the setting passed its check. With a first digit of 0 too, a 1 where 2 was asked for is a chip without quad lines, or an unknown one |
| 1 | the CPU does not run from the PLL |
| 2 | the flash is on other pads or has eight lines |
| 3 | the ROM left other registers than the table's |
| 4 | a register did not take its value |
| 5 | the check read something else |
| 6 | the check did not reach the flash |
| 7 | the switch could not be copied to RAM |
| 8 | two reads differ at the old speed already |

`S3_FLASH_SPEED=0`, `1` or `2` in the environment of the build asks for less, to
compare the three on a device. The product is built without it.

The rescue keeps what the loader left. So does every image that does not run
from flash. In the emulator the CPU never leaves its 40 MHz, so the reason is 1.

`make test-s3-flash-mutants` breaks the switch in a copy and expects its test to
fail each time.
