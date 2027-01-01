#!/bin/sh
# The probe as an image for the RAM of the chip, or with --qemu one for the emulator, which runs it.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/js_ram
app=../../apps/browser
bin=../../build/js_ram
mkdir -p "$bin"
# The flags of tools/apps/build.py that shape the code of an app.
flags="-std=c17 -D_DEFAULT_SOURCE -O2 -Wall -Wextra -Werror -mlongcalls -ffunction-sections \
       -fdata-sections -fno-common --specs=picolibc.specs -I$app -DSAMPLES=\"../../tests/data/js\""
if [ "${1:-}" = --qemu ]; then
    "$cc" $flags -DEMULATED -nostartfiles -Wl,--gc-sections -Wl,--no-warn-rwx-segments \
        -T "$src/emulator.ld" "$src/emulator.S" "$src/probe.c" "$app/js.c" "$app/js_scan.c" \
        -o "$bin/emulated.elf"
    # One instruction is 32 ns here, which probe.c knows.
    exec "${QEMU:-qemu-system-xtensa}" -M esp32s3 -nographic -monitor none -serial none -nic none \
        -semihosting -icount shift=5 -device "loader,file=$bin/emulated.elf,cpu-num=0"
fi
objects=
for name in "$src/probe" "$app/js" "$app/js_scan"; do
    object="$bin/$(basename "$name").o"
    "$cc" $flags -I. -c "$name.c" -o "$object"
    objects="$objects $object"
done
program "$bin/probe" -Dprobe=measure_parser $objects -lc
