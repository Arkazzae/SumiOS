# NES

Open **Emulators → NES**, select **Orbit Rush** and press `Enter`. This original game is
built into the app and runs through the same emulator as games on the card. It works without
a microSD card.

In [Orbit Rush](../../games), press `Enter` to launch. Steer with the arrows and hold `X`
to shield the ship. A crystal gives five points and refills the shield. Breaking a rock with
the shield gives one point. After three hits, press `Enter` to retry.

![Orbit Rush](pictures/orbit-play.png)

For your own games, put uncompressed `.nes` files in `/nes` at the root of a FAT16 or FAT32
microSD card. Press `Tab` to refresh the list. Orbit Rush stays at the top. Below it the app
sorts up to 512 files by name and remembers the last game you opened.

In **Files**, press `Enter` on a `.nes` file to play it from any folder.
Outside `/nes`, the save keeps the game extension, as in `/games/Cypel.nes.sav`.

| Key | List | Game |
| --- | --- | --- |
| Up / Down | Previous / next | D-pad up / down |
| Left / Right | Move three places | D-pad left / right |
| X / Z | | A / B |
| Enter | Open | Start |
| Tab | Refresh | Select |
| Esc | Close NES | Pause |

In the pause menu, move with the arrows and confirm with `Enter`. Press `Esc` to resume.
**Sound** switches the speaker on or off. If the speaker is unavailable, the game runs
silently. Opening the emulator stops background music and takes the device offline.

## Saving

Keep the card inserted. For a cartridge with battery-backed RAM, use the game's own save
command first. Then press `Esc`, choose **Save and return** and wait for the list. The app
writes 8 KiB to a file next to the game, for example `/nes/Cypel.sav` for `/nes/Cypel.nes`.
Reopening the game loads that file. Keep space for a second copy while saving. If writing
fails, **Retry save** tries again and **Leave without saving** discards this session's changes.

For other games, including Orbit Rush, choose **Back to games**. There are no emulator save
states.

## Compatibility

The [core](../../components/nes) accepts iNES 1.0 and NES 2.0 files for NTSC, including
dual-region games. It supports mappers 0, 1, 2, 3, 4 (MMC3), 7 and 66. The largest MMC3
cartridge holds 512 KiB of program data and 256 KiB of graphics. The header and optional
512-byte trainer are separate.

Games over 160 KiB load banks from microSD while you play. Keep the card inserted.
Changing levels may pause the game briefly. A failed read or more than 16 uncached
bank reads in a frame stops the game.

The emulator supports standard boards with up to 8 KiB each of program and graphics RAM.
PAL-only games, MMC6, nonzero submappers, extra arcade ROMs, disk images, archives,
the second controller, sample playback and expansion audio are unsupported. Some games
depend on more precise timing than the scanline renderer provides.
