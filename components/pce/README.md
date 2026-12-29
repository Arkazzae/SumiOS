# PC Engine HuCard core

C port of the SolOS PC Engine emulator. [pce.h](include/pce/pce.h) exposes one controller,
8 KiB cartridge pages, RGB565 scanlines and mono PCM at 11025 Hz. See [the app](../../apps/pce)
for controls. A block transfer advances one byte per step so the timer and display keep running.

The core handles the HuC6280, bank registers, timer, HuC6270 tile and sprite planes,
VRAM and sprite DMA, HuC6260 palette and six PSG channels. Video timing, direct audio and
noise are approximate. LFO modulation, CD hardware, SuperGrafx and the console backup unit
are unsupported.

HuCards use 8 KiB multiples up to 2.5 MiB. The app strips an optional 512-byte copier header.
The core detects reversed bits, mirrors 384 KiB images, supports the large bank switch
and recognizes the 32 KiB cartridge RAM board. Reversed dumps and files marked `(USA)` or
`(U)` select the US controller port. Excessive cache misses stop the game.

Run `make build/host/app_pce && build/host/app_pce` to test CPU operations, timers, DMA,
cartridge RAM and Firefly frames against hashes from SolOS.
