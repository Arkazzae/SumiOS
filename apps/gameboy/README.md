# Game Boy and Game Boy Color

Open **Emulators → Game Boy** and choose **Flux Flip** at the top of the list. This built-in
game works without a card. Press **Enter** to start and **X** to reverse gravity.
In [Flux Flip](../../games), slip past the spikes for one point and grab a diamond for two
more. Press **Enter** to retry after a collision.

![Flux Flip](pictures/flux-flip.png)

To play your own games, put uncompressed `.gb` or `.gbc` files in `/gb` at the root of a FAT16 or FAT32
microSD card. Press **Tab** to refresh the list and **Enter** on a title. Keep the card inserted
while playing a game from it. The app reads parts of each game as it needs them and remembers
the last title you opened.

In **Files**, press **Enter** on a `.gb` or `.gbc` file to play it from any folder.
Outside `/gb`, the save keeps the game extension, as in `/games/Aurora.gb.sav`.

The list marks `.gbc` files with **GBC**. The cartridge header selects the hardware, so a
dual-mode game uses Color even if its file ends in `.gb`. Original Game Boy games keep the
green palette.

![Game Boy Color in the list](pictures/color-list.png)
![Sunset from the Color test cartridge](pictures/color.png)

| Key | File list | Playing |
| --- | --- | --- |
| Up / Down | Previous / next game | D-pad up / down |
| Left / Right | Move three places | D-pad left / right |
| X / Z | | A / B |
| Enter | Open the game | Start |
| Tab | Refresh the list | Select |
| Esc | Close Game Boy | Pause |

In the pause menu, move with the arrows and choose with **Enter**. **Esc** resumes.
**Sound** switches the speaker on or off. If the system cannot provide audio, play continues
silently. Opening the emulator stops background music and takes the device offline.

## Saving

Use the game's own save command first. Then pause, choose **Save and return** and wait for
the list to reappear. A game with battery-backed RAM or a clock keeps its data beside the ROM,
for example `/gb/Aurora.sav` for `/gb/Aurora.gb`. Reopening it loads that file. Games without
battery storage show **Back to games**. There are no emulator save states.

`Amber.gbc` normally uses `Amber.sav`. If `Amber.gb` is on the card too, the Color file uses
`Amber.gbc.sav`. If you add the `.gb` file later, first rename the existing Color save to
`Amber.gbc.sav`. It keeps that name even if you remove `Amber.gb`.

Keep room for a second copy of the save. On a write error, **Retry save** tries again and
**Leave without saving** discards this session's changes. If an existing save has the wrong
size, back it up and move it out of `/gb` before starting the game again.

## Compatibility

The list shows up to 512 files directly in `/gb`. The [core](../../components/gb/README.md)
supports Game Boy and Game Boy Color cartridges with no controller or MBC1, MBC2, MBC3 or MBC5,
including Color exclusives. ROMs must be 32 KiB to 8 MiB in whole 16 KiB banks. A Color game
with 128 KiB of cartridge RAM needs about 225 KiB of free space in the app's memory block.
The app reports a memory error on systems that provide only 200 KiB.

Link play, infrared communication and rumble are unsupported. Performance varies with the
game and card, especially in double-speed mode. A game stops if it needs more than eight
uncached bank reads in one frame.
