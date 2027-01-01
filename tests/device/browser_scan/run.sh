#!/bin/sh
# Compare the browser's assembly with its C on the emulated core. Needs the compiler and
# qemu-system-xtensa on PATH. Nothing physical.
set -eu
cd "$(dirname "$0")/../../.."
out=build/browser_scan
mkdir -p "$out"
xtensa-esp32s3-elf-gcc -std=c17 -O2 -Wall -Wextra -Werror -mlongcalls -nostartfiles --specs=picolibc.specs \
    -Iapps/browser -T tests/device/browser_scan/link.ld -o "$out/compare.elf" \
    tests/device/browser_scan/start.S tests/device/browser_scan/compare.c apps/browser/scan.c -lgcc
# An instruction takes 32 ns of the emulated time.
exec timeout 60 qemu-system-xtensa -M esp32s3 -nographic -monitor none -serial none -nic none \
    -semihosting -icount shift=5 -device loader,file="$out/compare.elf",cpu-num=0
