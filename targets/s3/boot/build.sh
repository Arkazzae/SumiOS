#!/bin/sh
# Build the QEMU fixtures and start the integration test. No physical target.
set -eu
cd "$(dirname "$0")/.."
sh build.sh
. ./sources.sh
dir="$out/boot"
mkdir -p "$dir"
fixture() {
    name=$1
    shift
    $cc $common -DS3_COLD_BOOT -I. -ffreestanding -fno-tree-loop-distribute-patterns -mlongcalls \
        -mtext-section-literals -nostdlib -T ram.ld -Wl,--gc-sections,-Map="$dir/$name.map" \
        start.S "boot/$name.c" "$@" -lgcc -o "$dir/$name.elf"
    xtensa-esp32s3-elf-size "$dir/$name.elf"
    python -m esptool --chip esp32s3 elf2image -o "$dir/$name.bin" "$dir/$name.elf"
}
fixture primary memory.c $render "$gfx/src/fill_s3.S"
fixture rescue
sh boot/loader/build.sh "$dir/primary.bin" "$dir/rescue.bin" "$dir"
python -B boot/disk.py
