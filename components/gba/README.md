# Game Boy Advance

A compact C port based on the SolOS ARM7TDMI interpreter, display and high-level
BIOS. The [public API](include/gba/gba.h) takes a caller-owned block, a ROM reader
and an optional backing store. The [SumiOS app](../../apps/gba) supplies both from
microSD. There is no global mutable state.

- Keep 32 KiB IWRAM and 96 KiB VRAM in the block. The rest holds processor and
  peripheral state, palettes, OAM and a shared pool of 1 KiB pages.
- A repeating 32-bit pattern stands in for a uniform page. Unchanged cartridge
  data is discarded. Other dirty pages of the 256 KiB EWRAM and 32 KiB SRAM
  move to a temporary file only on eviction. A frame stops after 96 transfers
  to bound the cost of thrashing. Scratch storage can grow to 288 KiB.
- Interpret ARM and Thumb code from the cartridge or RAM. LX7 loads aligned
  instructions with L16UI and L32I. During a verified display polling loop
  without timers, the scheduler can advance to the next display event.
- The display composes modes 0–5, objects, windows and colour effects one row
  at a time. A skipped frame still advances CPU, DMA, timers and IRQs.
  Bus timing and BIOS services are approximate. There is no audio emulation.

Run `make build/host/app_gba && build/host/app_gba`. Tests exercise the minimum
block, a working set larger than RAM, card access, saves and a scripted flight.
[Sun Run](../../games/sunrun.py) has cumulative frame hashes from the Rust core.
The app and simulator use the checked-in cartridge. Only rebuilding the game
needs Clang's ARM assembler.
