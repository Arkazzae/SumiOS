# Game Boy

Open **Emulators → Game Boy** and choose **Flux Flip** at the top of the list. This built-in
game works without a card. Press **Enter** to start and **X** to reverse gravity.
In [Flux Flip](../../games), slip past the spikes for one point and grab a diamond for two
more. Press **Enter** to retry after a collision.

![Flux Flip](pictures/flux-flip.png)

To play your own games, put uncompressed `.gb` files in `/gb` at the root of a FAT16 or FAT32
microSD card. Press **Tab** to refresh the list and **Enter** on a title. Keep the card inserted
while playing a game from it. The app reads parts of each game as it needs them and remembers
the last title you opened.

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

Keep room for a second copy of the save. On a write error, **Retry save** tries again and
**Leave without saving** discards this session's changes. If an existing save has the wrong
size, back it up and move it out of `/gb` before starting the game again.

## Compatibility

The list shows up to 512 files directly in `/gb`. The [core](../../components/gb/README.md)
supports original Game Boy cartridges with no controller or MBC1, MBC2, MBC3 or MBC5.
Game Boy Color exclusives, link play and rumble are unsupported. ROMs must be 32 KiB to
8 MiB in whole 16 KiB banks. Performance varies with the game and card. As a safeguard,
a game stops if it needs more than eight uncached bank reads in one frame.
