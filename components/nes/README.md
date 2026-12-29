# NES core

The [interface](include/nes/nes.h) reads iNES and [NES 2.0](https://www.nesdev.org/wiki/NES_2.0)
headers. Call `nes_init` with a contiguous file, or `nes_init_paged` with the header, optional
trainer, total file size and a callback for mapped ROM windows. On success, the caller can load
`NES_SRAM` bytes of battery RAM into `sram`. Each `nes_frame` receives the first controller's
button mask. The host can collect 240 lines of 256 palette indices and up to 184 mono PCM
samples at 11,025 Hz. Without a line callback the frame takes less than half the time and runs
the same: of the picture only the hit of sprite 0 and the overflow flag are worked out. A CPU
stop opcode sets `jam` and ends the frame.

The [app](../../apps/nes) keeps the console and 160 KiB of ROM in its 200 KiB block. Larger
games share this space between two caches for 8 KiB program pages and 1 KiB pattern pages.
Each mapped slot pins its page until the next successful mapping. A failed read sets
`page_error` and stops the CPU. The line callback filters the picture to 180 × 135. When the
app is late it runs two frames and draws the second one.
The core itself allocates nothing and requires no boot image.

## Hardware model

- A 2A03 interpreter implements the official 6502 instruction set, binary arithmetic, stack
  and interrupt vectors, common unofficial instructions, indexed page penalties and OAM DMA.
  A short loop that only waits for an interrupt is passed over to the end of its line.
  The controller port shifts A, B, Select, Start, Up, Down, Left and Right.
- The PPU renders by scanline with scroll and name table mirroring, CHR ROM or RAM, palettes,
  8 × 8 and 8 × 16 sprites, priority and a timed sprite-zero hit. Each CPU cycle advances the
  schedule by three picture dots. Mid-line graphics changes, exact sprite overflow behaviour,
  colour emphasis, dummy bus accesses and exact interrupt races are approximated or omitted.
- The APU models two pulse channels, triangle and noise with envelopes, length counters,
  pulse sweep, the triangle linear counter and frame IRQ. Sound is sampled at the device
  rate. Mixing and filter response are approximate. There is no DMC or expansion audio.
- Supported boards are NROM (0), basic MMC1 (1), UxROM (2), CNROM (3), [MMC3](https://www.nesdev.org/wiki/MMC3)
  (4), AxROM (7) and GxROM (66). Bank selections stay within the supplied image. MMC3
  models the PRG and CHR modes, mirroring, RAM protection and scanline IRQs. The counter
  uses the pattern table transitions during sprite and background fetches, including
  8 × 16 sprites. CPU-driven A12 edges and exact edge filtering are outside this model.
  The NES 2.0 reader handles standard submapper 0, whole ROM banks, zero or 8 KiB RAM
  fields and NTSC or dual timing. Game-only PlayChoice images run without arcade hardware.

## Tests

Run `make build/host/app_nes && build/host/app_nes`. The [tests](../../apps/nes/test.c)
assemble tiny cartridges in memory and exercise CPU arithmetic and control flow, mapping,
controller reads, picture output, audio, battery saves, malformed inputs and card removal.
They also start the built-in game without a card.
