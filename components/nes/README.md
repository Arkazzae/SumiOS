# NES core

The [interface](include/nes/nes.h) expects a zero-copy, contiguous iNES file in memory.
Call `nes_init` once with a fresh `nes_t` and the file. On success, the caller can load
`NES_SRAM` bytes of battery RAM into `sram`. Each `nes_frame` receives the first controller's
button mask. The host can collect 240 lines of 256 palette indices and up to 184 mono PCM
samples at 11,025 Hz. A CPU stop opcode sets `jam` and ends the frame.

The [app](../../apps/nes) keeps the cartridge and console together in its 200 KiB block. The
line callback filters the picture into the panel at 180 × 135, with controls beside it.
The core allocates nothing and does no I/O. There is no boot image.

## Hardware model

- A 2A03 interpreter implements the official 6502 instruction set, binary arithmetic, stack
  and interrupt vectors, common unofficial instructions, indexed page penalties and OAM DMA.
  The controller port shifts A, B, Select, Start, Up, Down, Left and Right.
- The PPU renders by scanline with scroll and name table mirroring, CHR ROM or RAM, palettes,
  8 × 8 and 8 × 16 sprites, priority and a timed sprite-zero hit. Each CPU cycle advances the
  schedule by three picture dots. Mid-line graphics changes, exact sprite overflow behaviour,
  colour emphasis, dummy bus accesses and exact interrupt races are approximated or omitted.
- The APU models two pulse channels, triangle and noise with envelopes, length counters,
  pulse sweep, the triangle linear counter and frame IRQ. Sound is sampled at the device
  rate. Mixing and filter response are approximate. There is no DMC or expansion audio.
- Supported boards are NROM (0), basic MMC1 (1), UxROM (2), CNROM (3), AxROM (7) and GxROM
  (66). Bank selections are confined to the supplied image. Bus conflicts, special wiring
  and larger variants of these boards are outside the model.

## Tests

Run `make build/host/app_nes && build/host/app_nes`. The [tests](../../apps/nes/test.c)
assemble tiny cartridges in memory and exercise CPU arithmetic and control flow, mapping,
controller reads, picture output, audio, battery saves, malformed inputs and card removal.
They also start the built-in game without a card.
