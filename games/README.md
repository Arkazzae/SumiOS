# Pocket games

Four original cartridges for the SumiOS emulators. All four start from the first row without a card.
Press `Enter` on a title screen or after a round to play. The best score lasts until you close
the cartridge.

| [Orbit Rush](../apps/nes) | [Flux Flip](../apps/gameboy) | [Glow Tide](../apps/p8) |
| --- | --- | --- |
| ![Orbit Rush](../apps/nes/pictures/orbit-play.png) | ![Flux Flip](../apps/gameboy/pictures/flux-flip.png) | ![Glow Tide](../apps/p8/pictures/glow-pulse.png) |
| Steer with the arrows. Hold `X` to shield the ship. Gold crystals restore energy and earn five points. Break a rock with the shield for one point. | Tap `X` to switch between the floor and the ceiling. Each gate earns one point. A diamond adds two. The pace picks up after 8 and 24 gates. | Steer with the arrows. Collect pearls and press `Z` or `X` when the blue bar fills to clear nearby jellyfish. Three hits end the dive. |

### [Sky Post](../apps/snes)

![Sky Post](../apps/snes/pictures/sky-play.png)

Steer the plane with the arrows. Catch envelopes for points and avoid the storm clouds.
You have three lives. Press `Enter` or `Z` to play again.

## Building the cartridges

The P8 app embeds the playable [Glow Tide cartridge](../apps/p8/glow.p8) directly
during the build. To rebuild Sky Post, run `python3 games/sky.py` with cc65 on the path.
It assembles [sky.s](sky.s) into a 32 KiB LoROM cartridge, writes `build/games/Sky Post.sfc`
and updates `apps/snes/sky.h`.

To rebuild Orbit Rush and Flux Flip, run `python3 games/build.py` with cc65 and RGBDS on the path. It uses `ca65`, `ld65`,
`rgbasm` and `rgblink`. The tiles, type and screen maps are drawn by the script.
No downloaded artwork, music, firmware or games are inputs.

- `build/games/Orbit Rush.nes` is an NTSC iNES cartridge with a 16 KiB program and 8 KiB of patterns.
- `build/games/Flux Flip.gb` is a 32 KiB monochrome cartridge for emulators that skip the boot ROM. Its header leaves the manufacturer's logo area blank.

The same command writes the bytes into `apps/nes/orbit.h` and `apps/gameboy/flux.h`.
Keep these files with the sources so that building SumiOS needs neither assembler.
The tests in the app folders start the cartridges with no card present, send keys and
check the screens and scores.
