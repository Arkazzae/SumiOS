#!/bin/sh
# Two RAM images for the ROM download path, one per entry variant, and with
# --qemu a cold boot disk set for the emulator. No serial port is opened.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/world_ram
dest=../../build/world_ram
mkdir -p "$dest/gate" "$dest/vector"
program "$dest/gate/world" -I"$src" "$src/probe.c" "$src/world.S" memory.c
program "$dest/vector/world" -I"$src" -DENTRY_AT_VECTOR "$src/probe.c" "$src/world.S" memory.c
for variant in gate vector; do
    xtensa-esp32s3-elf-nm -n "$dest/$variant/world.elf" > "$dest/$variant/symbols"
    "$python" -B "$src/layout.py" "$dest/$variant/symbols"
done
if [ "${1:-}" = --qemu ]; then
    program "$dest/primary" --cold -I"$src" "$src/probe.c" "$src/world.S" memory.c
    cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
    sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest"
fi
