# GBA

Choose **Emulators → GBA → Sun Run** and press **Enter** to fly. Move up and down
to catch nine crystals in a row. A miss ends the run. Press **Enter** or **X** to
return to the title. This [original cartridge](../../games/sunrun.s) is built in.

![Title screen](pictures/sun-run.png) ![Flying](pictures/flight.png)

Put the local package in `/apps` on a FAT16 or FAT32 microSD card. Use firmware
built with the same package and temporary file support. Put uncompressed `.gba`
files in `/gba`. The app lists up to 512 games, remembers your selection and reads
pages while you play. Leave the card inserted.

| Key | Game list | Playing |
| --- | --- | --- |
| Arrows | Move by a row or a page | D-pad |
| X / Z | | A / B |
| Q / W | | L / R |
| Enter | Open | Start |
| Tab | Refresh | Select |
| Esc | Exit | Pause or resume |

Save in the game and choose **Save and return** in the pause menu. A game called
`Flight.gba` uses `Flight.gba.sav` in the same folder. Only 32 KiB SRAM is supported.
Existing saves with a different size are refused. Keep backups when testing.

This [experimental core](../../components/gba) runs without audio or a BIOS file.
Flash, EEPROM, link play and cartridge accessories are unavailable. The file size
limit is 32 MiB. Speed and compatibility depend on the program. Heavy card traffic
can stop a game. **Frame skip → Auto** skips drawing when behind.
