### Installing

For the M5Stack Cardputer ADV only. This replaces everything on the device, including its settings. The microSD card is left alone.

The easiest way is [arkazzae.github.io/SumiOS](https://arkazzae.github.io/SumiOS/), in Chrome or Edge. To do it by hand:

```sh
pip install esptool
esptool read-flash 0 0x800000 backup.bin
esptool write-flash 0 sumios-{version}-full.bin
```

The second line saves what is on the device now, and `esptool write-flash 0 backup.bin` brings it back. If the device is not found, hold G0 while you plug it in.

The other files are the system alone, its symbols for reading crash logs, and checksums.

SumiOS is under the MIT licence. It holds parts of others under their own licences, all in `sumios-{version}-licences.txt`.
