# SNES core

The [SNES app](../../apps/snes) links this C core directly into its package.
It uses the 65C816 and video implementations in Sol OS
(`emu/snes/src/cpu.rs` and `emu/snes/src/ppu.rs`) as references. Building the
app requires no Rust toolchain, external emulator, BIOS or game download.

## Interface and memory

Call `snes_init` with a zero-based ROM page reader and caller-owned memory.
Pass the size of the cartridge after removing any copier header. A page is
256 bytes. The core works on two of them, one with code and one with data, and names
them in `code_page` and `data_page`: keep their bytes in place while it asks for others.
ROM reads wrap according to the populated address lines.

The block holds 128 KiB of work RAM, 64 KiB of video RAM and up to 32 KiB of
cartridge RAM. The system guarantees a 200 KiB block for this app. With 8 KiB of
cartridge RAM that leaves no space for extra ROM pages. The app keeps four pages in
its state and uses any spare block space for more, up to 255 pages in total. Pages in
frequent use stay longest. A frame that reads more than 96 KiB from the card stops the
game. Sky Post reads from flash.

Call `snes_frame` with the first controller's bits and an optional scanline callback.
The callback gets each of 224 lines as 256 colours in 32-bit words, spread so that two
can be mixed in one step (see `snes_line_t`), and may write over them. Passing NULL skips
rasterization while CPU execution, DMA and interrupts continue. The app filters the
lines to a 180 × 135 RGB565 picture. There is no full-size framebuffer.

## Scope

- 65C816 instruction interpreter with native and emulation modes, decimal arithmetic,
  interrupt vectors, WAI, controller reads, multiplication and division.
- LoROM and HiROM in 32 KiB multiples through 4 MiB, with optional RAM and battery.
  No enhancement chips, extended mappings, multitap or special controllers.
- 262 or 312 scanlines, nominal instruction costs, approximate IRQ and DMA timing.
  Register writes take effect by scanline. There is no dot-level scheduling.
- Tiled backgrounds, sprites, affine Mode 7, main and sub screens, windows,
  colour math, brightness, DMA and HDMA. Offset-per-tile effects, direct colour,
  interlace and overscan are unsupported. High-resolution modes are reduced.
- The sound ports acknowledge boot transfers only. There is no SPC700 or DSP.
  Programs requiring a response from uploaded audio code may stop making progress.

## Tests

Run `make build/host/app_snes && build/host/app_snes`. The tests cover mapping,
RAM, arithmetic, input, video registers, DMA, HDMA, the app and card saves.
They also replay 60 frames of [Sky Post](../../games) with scripted input and
check cumulative pixel hashes against the Rust implementation in Sol OS.
The S3 arena session starts Sky Post and a separate LoROM program on a virtual card.
