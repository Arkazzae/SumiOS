#!/bin/sh
# Two RAM images for the ROM download path: look only reads the card, drive
# lends it to the computer. No serial port is opened.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/drive
dest=../../build/drive_probe
mkdir -p "$dest"
for image in look drive; do
    flags=
    if [ "$image" = look ]; then flags=-DLOOK; else flags=-Wl,--wrap=otg_start; fi
    program "$dest/$image" $flags -DS3_CLOCK_SWITCH -DS3_CLOCK_KEEP_BAND_GAP -DS3_BOOT_APPS -I../../sdk -I../../tests/device/clock \
        "$src/probe.c" \
        $files card/spi.c drive.c usb/msc.c usb/otg.c usb/mmio.c boot/loader/sha256.c memory.c app_string.c
    if xtensa-esp32s3-elf-nm "$dest/$image.elf" | grep -E ' (rom_|s3_flash_|cache_)'; then
        echo "Expected no flash code in the drive probe" >&2
        exit 1
    fi
done
