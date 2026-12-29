# Master System and Game Gear core

C port of the SolOS Z80 and Sega 8-bit emulator for the Cardputer. See [sms.h](include/sms/sms.h)
for the interface and [the app](../../apps/sms) for controls. The host supplies 8 KiB ROM pages,
receives RGB565 scanlines and plays 11025 Hz mono PCM. A skipped frame still advances the CPU,
interrupts, sprite flags and PSG. The core keeps up to eight pages, so the host's cache must
hold at least eight and give up the one it was asked for longest ago. A short loop that only
waits for an interrupt, a status flag or a line is passed over.

The first version handles Mode 4 graphics, Sega mapping with 32 KiB SRAM, the common
Codemasters bank registers and SN76489 tones and noise. The Game Gear display is the central
160 × 144 pixels with a 12-bit palette. The app accepts 8 KiB multiples up to 4 MiB and strips
an optional 512-byte header. A Master System filename with `(E)`
or a region list that starts with Europe, like `(Europe, Brazil)`, selects PAL.

No BIOS is needed or included. An image of one with a built-in game starts from the BIOS slot
when its filename contains `[BIOS]`, as in `[BIOS] Moon.sms`. Any other file is a cartridge.

No link cable, legacy TMS display modes, FM expansion or special cartridge hardware.
Scanline timing and audio are approximate. The cache bounds SD reads per frame, so a game
that rapidly switches between distant banks may stop.

Run `make build/host/app_sms && build/host/app_sms` to test the CPU, paging, controls,
save handling and Star Tide frames against hashes from SolOS.
