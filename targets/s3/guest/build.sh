#!/bin/sh
# The stage as bytes for jump.S: build.sh FOLDER. Needs the compiler on PATH.
set -eu
src=$(dirname "$0")
mkdir -p "$1"
xtensa-esp32s3-elf-gcc -std=c17 -Os -Wall -Wextra -Werror -ffreestanding -fno-tree-loop-distribute-patterns \
    -mlongcalls -mtext-section-literals -nostdlib -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DS3_CLOCK_SWITCH -T "$src/stage.ld" -T "$src/../boot/rom.ld" -Wl,-Map="$1/guest_stage.map" \
    "$src/stage.S" "$src/stage.c" "$src/image.c" "$src/record.c" "$src/../clock.c" "$src/../memory.c" -lgcc -o "$1/guest_stage.elf"
xtensa-esp32s3-elf-objcopy -O binary "$1/guest_stage.elf" "$1/guest_stage.raw"
