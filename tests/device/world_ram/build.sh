#!/bin/sh
# Two RAM images for the ROM download path, one per entry variant, and with
# --qemu a cold boot disk set for the emulator. No serial port is opened.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/world_ram
dest=../../build/world_ram
# Bisection images: nopms leaves the permissions open; sram puts the WCL
# message word in World1's SRAM and noread drops the load after the
# message. Both of those hang on the chip: the data bus stays in World1.
variants="gate: vector:-DENTRY_AT_VECTOR nopms:-DNO_PMS sram:-DMSG_SRAM noread:-DMSG_NO_READBACK noeri:-DNO_ERI_RESET"
for v in $variants; do
    name=${v%%:*} flag=$(echo "${v#*:}" | tr , " ")
    mkdir -p "$dest/$name"
    program "$dest/$name/world" -I"$src" $flag "$src/probe.c" "$src/world.S" memory.c
done
for v in $variants; do
    variant=${v%%:*}
    xtensa-esp32s3-elf-nm -n "$dest/$variant/world.elf" > "$dest/$variant/symbols"
    "$python" -B "$src/layout.py" "$dest/$variant/symbols"
    # The monitored entry must be the gate's _loop itself, not a padding
    # nop, and its l32r must read World1's copy of the message address,
    # not a literal the linker merged into World0's pool.
    at=$(awk '$3 == "w1_message_at" { print $1 }' "$dest/$variant/symbols")
    xtensa-esp32s3-elf-objdump -d "$dest/$variant/world.elf" | awk -v at="$at" '
        /<w0_gate_(user|kernel|double|nmi|debug|level[2-5])>:/ { getline; n++; if ($3 != "loop") bad = 1; g = 1 }
        g && $3 == "l32r" { if ($5 != at) bad = 1; g = 0; m++ }
        END { if (n != 9 || m != 9 || bad) { print "a gate does not start with loop or reads the wrong literal"; exit 1 } }'
done
if [ "${1:-}" = --qemu ]; then
    program "$dest/primary" --cold -I"$src" "$src/probe.c" "$src/world.S" memory.c
    cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
    sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest"
fi
