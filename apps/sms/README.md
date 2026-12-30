# Sega 8-bit

![Star Tide](pictures/tide.png) ![Game Gear](pictures/gear.png)

Install the app on microSD. Put uncompressed Master System `.sms` and Game Gear `.gg` files in
`/sms` on the same card. The first row starts [Star Tide](../../games), a built-in Master System game.
Move the boat left or right to catch stars. The [game builder](../../games/retro.py) also makes
a separate Game Gear version for the smaller screen.

In **Files**, press `Enter` on a `.sms` or `.gg` file to play it from any folder.
The save stays beside the game.

- Use the arrows for the D-pad, `Z` for 1 and `X` for 2. `Enter` sends Pause on Master System or Start on Game Gear.
- Press `Esc` for the emulator menu. Save in the game and choose **Save and return** to write cartridge RAM.
  A 32 KiB file such as `Moon.gg.sav` sits next to the game. A failed save can be retried.
- On the list, use left and right to move three rows or `Tab` to scan again. The list shows up to 512 files.

See [cartridge and audio limits](../../components/sms). Leave the card inserted while playing.
