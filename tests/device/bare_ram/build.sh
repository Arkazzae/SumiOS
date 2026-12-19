#!/bin/sh
set -eu
cd "$(dirname "$0")"
out=../../../build/bare_ram
mkdir -p "$out"
compile() {
    xtensa-esp32s3-elf-gcc -O2 -ffreestanding -fno-tree-loop-distribute-patterns \
        -mlongcalls -mtext-section-literals -c "$1" -o "$out/$2.o"
}
compile probe.c probe
compile ../../../components/gfx/src/fill_s3.S fill
compile copy.S copy
compile start.S start
xtensa-esp32s3-elf-gcc -nostdlib -T bare.ld -o "$out/bare.elf" \
    "$out/start.o" "$out/probe.o" "$out/fill.o" "$out/copy.o"
python -m esptool --chip esp32s3 elf2image -o "$out/bare.bin" "$out/bare.elf"
