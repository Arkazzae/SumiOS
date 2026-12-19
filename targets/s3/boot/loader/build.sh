#!/bin/sh
# QEMU only. All arguments are file or directory paths, never device names.
set -eu
src=$(dirname "$0")
mkdir -p "$3"
python -B "$src/pins.py" "$1" "$2" > "$3/pins.h"
cc -std=c17 -Os -Wall -Wextra -Werror -I"$3" "$src/check.c" "$src/image.c" \
    "$src/sha256.c" -o "$3/check-loader"
"$3/check-loader" "$1" "$2"
xtensa-esp32s3-elf-gcc -std=c17 -Os -Wall -Wextra -Werror -ffreestanding \
    -fno-tree-loop-distribute-patterns -mlongcalls -mtext-section-literals -nostdlib \
    -I"$3" -T "$src/loader.ld" -Wl,-Map="$3/loader.map" \
    "$src/start.S" "$src/boot.c" "$src/image.c" "$src/sha256.c" -lgcc -o "$3/loader.elf"
python -m esptool --chip esp32s3 elf2image --flash-mode dio --flash-size 8MB \
    --flash-freq 40m -o "$3/loader.bin" "$3/loader.elf"
test "$(wc -c < "$3/loader.bin")" -le 32768
