#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
dest=../../build/services-ram
mkdir -p "$dest"
program "$dest/services" -T boot/rom.ld -I"$board" ../../tests/device/services/ram.c \
    memory.c format.c decimal.c bus.c keys.c $keymap scheduler.c battery.c \
    -DS3_BOOT_APPS app_string.c $vault vault_engine.c vault_random.c radio/phy/analog.c boot/loader/sha256.c \
    "$board/bmi270.c" "$board/bmi270_config.c" card/spi.c card/sd.c card/fat.c i2s.c
xtensa-esp32s3-elf-nm "$dest/services.elf" > "$dest/symbols"
if grep -E ' (sd_write|blocks_write|rom_write|rom_erase_sector|s3_flash_program|s3_flash_erase)$' "$dest/symbols"; then
    echo "Unexpected storage writer in service probe" >&2
    exit 1
fi
