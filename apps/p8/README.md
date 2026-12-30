# PICO-8

Open **Emulators → PICO-8**. Choose **Glow Tide** and press `Enter` again to dive.
The built-in game runs through the same player as cartridges on the card.

![Glow Tide title](pictures/glow-title.png)
![A pulse in Glow Tide](pictures/glow-pulse.png)

Steer the lanternfish with the arrows. Collect pearls and avoid jellyfish. When
the blue bar fills, press `Z` or `X` to clear nearby jellyfish. A pearl adds one
point and recharges the bar. After three hits, press `Enter` to try again.

## Your own cartridges

Copy self-contained `.p8` or `.p8.png` cartridges to `/p8` at the root of a FAT16
or FAT32 microSD card. The list sorts up to 512 files by name and remembers the
last selection. An ordinary PNG or a screenshot contains no playable program.

In **Files**, press `Enter` on a `.p8` file to play it from any folder.
Use the cartridge list for `.p8.png` files.

| Key | List | Game |
| --- | --- | --- |
| Up / Down | Previous / next | Up / down |
| Left / Right | Move three places | Left / right |
| Z | | O |
| X | | X |
| Enter | Open | X |
| Tab | Refresh | |
| Esc | Close | Pause or resume |

Move with the arrows in the pause menu and confirm with `Enter`. **Sound** controls
the speaker. On firmware without speaker access for P8, play continues silently.
Opening the emulator stops background music and takes the device offline.

Keep the card inserted for saving. When a game has written persistent data,
choose **Save and return**. In `/p8`, the 256-byte save replaces the last extension, so
`Reef.p8` uses `Reef.sav` and `Reef.p8.png` uses `Reef.p8.sav`. In other folders,
`Reef.p8` uses `Reef.p8.sav`. Each file has its own save, even when two games use
the same cartdata identifier. Keep room for a second copy during a save. On error,
retry or leave without saving.
The built-in game's best score lasts until you return to the list.

## Compatibility

This is an independent [player for small cartridges](../../components/p8), with
a subset of PICO-8 Lua. It plays the built-in [Glow Tide](glow.p8) without a card.
It has no editor, downloader or multi-cart support. A cartridge can use up to 160 KiB
on disk, with up to 64 KiB of source. Programs can also reach the memory or work
limits during play. When a cartridge stops with an error, press `Enter` to go back.

To try the player on a computer, run `make sim APP=p8` from the repository root.
