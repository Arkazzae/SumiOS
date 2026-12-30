# SNES

Choose **Emulators → SNES → Sky Post**. Press **Enter** or **Z** on the title screen.
Fly with the arrows, catch letters and avoid storm clouds. You have three lives. The
[game](../../games) is built in and works without a card.

![Sky Post title](pictures/sky-title.png)
![Collecting mail](pictures/sky-play.png)

To try another game, put an uncompressed `.sfc` or `.smc` file in `/snes` on a FAT16
or FAT32 microSD card. The app lists up to 512 files in the folder, remembers your last
selection and reads the game from the card while you play. Leave the card inserted.

In **Files**, press **Enter** on a `.sfc` or `.smc` file to play it from any
folder. Outside `/snes`, the save keeps the extension, as in `/games/First.smc.srm`.

| Key | Game list | Playing |
| --- | --- | --- |
| Up / Down | Previous / next | D-pad up / down |
| Left / Right | Move three places | D-pad left / right |
| X / Z | | A / B |
| A / S | | Y / X |
| Q / W | | L / R |
| Enter | Open game | Start |
| Tab | Refresh list | Select |
| Esc | Close SNES | Pause |

Choose **Resume** or press **Esc** to continue. **Frame skip** defaults to **Auto**.
When the emulator falls behind, it can skip drawing one frame to catch up. Choose
**Off** to draw every frame.

## Saves

Save inside the game, pause, then choose **Save and return**. Games with battery
RAM keep a raw `.srm` file beside the cartridge. For example, `/snes/First.smc`
uses `/snes/First.srm`. Give different games different base names. Keep enough free
space for a second copy of the save. After a write error, free space and choose
**Retry save** or discard the changes. An existing save of the wrong size stops
the game from opening. Back it up before moving it out of the way.

## Compatibility

This prototype is silent. Games that wait for an audio processor can hang. Try
LoROM or HiROM cartridges without extra chips, from 32 KiB through 4 MiB. A
512-byte copier header is optional. Timing and some graphics modes are approximate.
Games using more than 8 KiB of cartridge RAM need extra memory from the system.
See [core limits](../../components/snes/README.md) for details.

To try the app on a computer, run `make sim APP=snes` from the repository root.
