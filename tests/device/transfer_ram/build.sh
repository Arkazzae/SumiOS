#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/transfer_ram
dest=../../build/transfer_ram
mkdir -p "$dest"
"$python" -BS "$src/run.py" --vectors > "$dest/file_script.h"
sources="-DS3_BOOT_APPS -DS3_FLASH_STORE -I$dest -I../../sdk $src/probe.c $files $test_files
         transfer.c scheduler.c memory.c app_string.c boot/loader/sha256.c"
# The SPI functions are provided by the test card. No physical SD or flash driver.
program "$dest/transfer" transfer_usb.c $sources
xtensa-esp32s3-elf-nm "$dest/transfer.elf" > "$dest/symbols"
if grep -E ' (rom_|s3_flash_|cache_)' "$dest/symbols" ||
   ! grep -Eq ' B files_disk$' "$dest/symbols" || ! grep -Eq ' B model$' "$dest/symbols"; then
    echo "Expected only virtual storage in the USB probe" >&2
    exit 1
fi
if [ "${1:-}" = --qemu ]; then
    program "$dest/primary" --cold $sources
    cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
    sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest"
fi
