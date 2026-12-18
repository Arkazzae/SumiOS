# ESP32-S3 second stage for QEMU

The only target is the synthetic 8 MiB disk used by the emulator. The ROM
loads this stage at reset from offset zero. Its stack and code windows sit
above both application windows. At entry, reset the register windows and
reserve a caller frame for the Xtensa window spill handler. Keep the ROM
exception vectors. Clear the two automatic flash boot watchdog flags and
set the ROM's in-memory flash geometry before reading beyond 2 MiB.

The build checks both esptool envelopes, including padding, XOR checksum
and appended SHA-256. It compiles each file length and its full SHA-256
into the loader. Either file changing requires rebuilding the loader.
The ROM SPI read function copies one file at a time into the application's
128 KiB data window. The hash covers this exact copy. After checking both
segment layouts, the fixed entry address and startup literals, the loader
copies code into IRAM and moves data down in place. The application clears
BSS and sets up its own stack.

A missing ROM flash descriptor or a failed geometry setup reports
`!flash-config` and stops before either slot is considered.
A read error, unrecognized layout or hash mismatch at 0x20000 selects
0x2a0000. If both fail, the loader reports S3:halt and spins. A stuck ROM
call or a crash after the jump is outside this fallback mechanism. There
is no persistent boot state, signature verification, write operation or
rollback after launch. Replacing the loader would also replace the hashes.
This design does not implement secure boot or the installed OTA protocol.

Run `make build/host/test_s3_loader && build/host/test_s3_loader` from the
repository root. Python generates fixtures without esptool. The test
corrupts each byte in turn, simulates a failed read, rejects two bad slots
and checks malformed headers with recomputed hashes. The emulator build
also runs the same C selector against the two actual binaries on the host.

Reference locations in Espressif's ESP32-S3 sources (v6.1):

- [ROM address map](https://github.com/espressif/esp-idf/blob/v6.1/components/esp_rom/esp32s3/ld/esp32s3.rom.ld)
  and [SPI flash ABI](https://github.com/espressif/esp-idf/blob/v6.1/components/esp_rom/include/esp_rom_spiflash.h)
- [Memory layout](https://github.com/espressif/esp-idf/blob/v6.1/components/bootloader/subproject/main/ld/esp32s3/bootloader.memory.ld.in)
  and [register descriptions](https://github.com/espressif/esp-idf/tree/v6.1/components/soc/esp32s3/register/soc)
