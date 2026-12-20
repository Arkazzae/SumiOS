#!/bin/sh
# The measurement, fill and copy objects are identical within each pair.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/bare_ram
bin=../../build/bare_ram
mkdir -p "$bin/ref"
compile() {
    "$cc" $common $freestanding -I. -O2 -c "$1" -o "$bin/$2.o" ${3:-}
}
compile "$src/probe.c" probe
compile "$gfx/src/fill_s3.S" fill
compile "$src/copy.S" copy
objects="$bin/probe.o $bin/fill.o $bin/copy.o"
program "$bin/bare" -Dprobe=measure_buffers $objects
program "$bin/ref/reference" -O2 "$src/scheduled.c" scheduler.c $objects
if [ "${1:-}" = --qemu ]; then
    compile "$src/probe.c" uart -DS3_COLD_BOOT
    for variant in direct scheduled; do
        dest="$bin/$variant"
        mkdir -p "$dest"
        if [ "$variant" = direct ]; then
            set -- -Dprobe=measure_buffers
        else
            set -- -O2 "$src/scheduled.c" scheduler.c
        fi
        program "$dest/primary" --cold "$@" "$bin/uart.o" "$bin/fill.o" "$bin/copy.o"
        cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
        sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest"
    done
fi
