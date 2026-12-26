# P8 core

An independent PICO-8 cartridge player for the [SumiOS app](../../apps/p8).
The caller owns one [p8_t](include/p8/p8.h). There are no allocations or file
operations in the core. The cartridge readers follow the text and compressed
formats used by [SolOS](https://github.com/Arkazzae/SolOS/tree/main/cores/pico8).
The [PICO-8 manual](https://www.lexaloffle.com/dl/docs/pico-8_manual.html)
describes the console API.

## Running a cartridge

Read at most `P8_CART_MAX` bytes into `p->cart`, then pass that buffer, its exact
length and optional 256-byte save to `p8_load`. It accepts a text cartridge with
a version and a Lua section, or a 160 × 205 noninterlaced RGBA8 cartridge PNG.
The PNG reader checks chunk CRCs and the zlib checksum, reverses the scanline
filters and extracts each byte from the low two bits of four channels. It supports
plain, legacy and PXA programs.

Call `p8_frame` with the six buttons in bits 0 through 5. The first call runs the
chunk and `_init`. Each tick runs `_update60` or `_update`, then `_draw`.
A call to `flip()` suspends execution until the next tick. Read `p->fps` after the
first tick. The picture occupies 8 KiB from address 0x6000. `p8_pixel` applies
the display palette. The optional audio output holds up to 368 mono samples at
11,025 Hz. Persistent data starts at 0x5e00 and survives a restart if the host
passes it back. Errors are sticky until the next load.

## Limits

The 200 KiB block holds the console's first 32 KiB of RAM and a workspace shared
by file input, decoding, compilation and execution. Text source occupies the
future heap while the compiler emits up to 12,288 four-byte instructions. PNG
decoding uses a 32 KiB sliding window and two rows. Neither input buffer is
needed after loading. Calls use a 512-value stack and up to 48 return records.
There are 383 tables, 2,749 field slots and 128 temporary strings of up to
95 bytes each. A nonrecursive collector follows globals, active calls and table
keys and values between frames. Each tick has a work limit, including the first
run of the program. The native stack has a separate parser nesting limit.

The interpreter implements 16.16 arithmetic, named and anonymous functions,
outer chunk locals, tables, numeric loops, `all`, `foreach`, conditionals, compound
assignment, button glyphs and common PICO-8 shorthand. [api.h](src/api.h) lists
the available built-in functions.
Drawing includes sprites, maps, flags, clipping, palettes, camera, primitives
and a small ASCII font. Audio mixes four channels. Waveforms, effects, pattern
timing, text and rasterization are approximate.

Unsupported features include arbitrary closures over function locals, multiple
return values, metatables, coroutines, extended memory, full P8SCII, custom
instruments, includes and loading another cartridge. Host logging and custom
menu items are ignored. A game using unsupported features may stop or behave
differently.

Run `make build/host/app_p8 && build/host/app_p8` for the core and app tests.
[tests/p8_carts.py](../../tests/p8_carts.py) generates the miniature PNG inputs.
The S3 arena test also starts the built-in game and loads a separate program from
a virtual FAT16 card.
