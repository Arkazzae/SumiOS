#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
dest=../../build/kv_ram
mkdir -p "$dest"
sources="-DS3_FLASH_STORE ../../tests/device/kv_ram/probe.c tests/nor.c store.c scheduler.c idle.S memory.c app_string.c"
program "$dest/kv" $sources
xtensa-esp32s3-elf-nm "$dest/kv.elf" > "$dest/symbols"
# No ROM flash aliases, real flash backend, or card driver in this image.
if grep -E ' (rom_|sd_|blocks_|cache_)' "$dest/symbols" || ! grep -Eq ' B disk$' "$dest/symbols"; then
    echo "Expected only RAM backing in the snapshot probe" >&2
    exit 1
fi
if [ "${1:-}" = --qemu ]; then
    program "$dest/primary" --cold $sources
    cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
    sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest"
fi
