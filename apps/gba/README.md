# GBA

Choose **Emulators → GBA → Sun Run** and press **Enter** to fly. Move up and down
to catch nine crystals in a row. A miss ends the run. Press **Enter** or **X** to
return to the title. This [original cartridge](../../games/sunrun.s) is built in.

![Title screen](pictures/sun-run.png) ![Flying](pictures/flight.png)

Put the local package in `/apps` on a FAT16 or FAT32 microSD card. Use firmware
built with the same package and temporary file support. Put uncompressed `.gba`
files in `/gba`. The app lists up to 512 games, remembers your selection and reads
pages while you play. Leave the card inserted.

You can also press **Enter** on a `.gba` file in **Files** to play it from any
folder. The save stays beside the game.

| Key | Game list | Playing |
| --- | --- | --- |
| Arrows | Move by a row or a page | D-pad |
| X / Z | | A / B |
| Q / W | | L / R |
| Enter | Open | Start |
| Tab | Refresh | Select |
| Esc | Exit | Pause or resume |

Save in the game and choose **Save and return** in the pause menu. A game called
`Flight.gba` uses `Flight.gba.sav` in the same folder. The file has 32 KiB for SRAM,
64 or 128 KiB for Flash and 8 KiB for EEPROM. Saves of another size are refused,
except 512 bytes of a small EEPROM. Version 0.1.0 left 32 KiB without a save for
Flash games. Such a file counts as empty and stays until the game saves. Keep
backups when testing. If a game stops on an error, the app writes the save first.

The first start of a game searches its file for the kind of save. That takes up to
20 seconds for 32 MiB. The app remembers it for the last 16 games.

This [experimental core](../../components/gba) runs without audio or a BIOS file.
Link play, the clock in the cartridge, motion sensors and rumble are unavailable.
The file size limit is 32 MiB. Speed and compatibility depend on the program. Heavy
card traffic slows a game down.

**Frame skip → Auto** is the default. When the game falls behind, the emulator
can advance up to five frames per display update. It draws the last one and
still runs the processor, timers and interrupts for every frame. This keeps
the game closer to its original pace. Busy scenes can still run slowly. Choose
**Off** in the pause menu to draw every frame.
