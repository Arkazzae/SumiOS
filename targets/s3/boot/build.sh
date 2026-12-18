#!/bin/sh
# Build the QEMU fixtures and start the integration test. No physical target.
set -eu
if [ "$#" -gt 1 ] || { [ "$#" -eq 1 ] && [ "$1" != --apps ]; }; then
    echo "Usage: sh targets/s3/boot/build.sh [--apps]" >&2
    exit 2
fi
cd "$(dirname "$0")/.."
sh build.sh
. ./sources.sh
dir="$out/boot"
if [ "$#" -eq 1 ]; then
    python -B ../../tools/apps/build.py --out "$dir/apps"
    python -B boot/catalog/test_scan.py "$dir/apps/apps.bin"
    dir="$dir/with-apps"
fi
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
if [ "$#" -eq 1 ]; then
    fixture primary memory.c $render "$gfx/src/fill_s3.S" -DS3_BOOT_APPS \
        -I../../components/system/include -I../../sdk boot/catalog/scan.c \
        ../../components/system/src/catalog.c \
        -Wl,--defsym=rom_read=0x40000a20,--defsym=strnlen=0x400013f8
else
    fixture primary memory.c $render "$gfx/src/fill_s3.S"
fi
fixture rescue
sh boot/loader/build.sh "$dir/primary.bin" "$dir/rescue.bin" "$dir"
python -B boot/disk.py "$@"
