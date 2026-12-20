#!/bin/sh
# Native full graphics suite, using mapped assets and drawing code.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/bench/main
ui=../../components/ui
bin=../../build/s3/bench
mkdir -p "$bin"
program "$bin/primary" --cold --mapped -DSUMI_TEST_LDXQ -O2 -I. -I"$gfx/src" -I"$ui/include" \
    "$src/main.c" "$src/twins.c" "$src/native.c" \
    "$gfx"/src/*.c "$gfx"/src/*_s3.S "$gfx"/assets/*.c "$ui"/src/*.c \
    memory.c app_string.c format.c decimal.c -lm
cp "$out/rescue/rescue.bin" "$bin/rescue.bin"
sh boot/loader/build.sh "$bin/primary.bin" "$bin/rescue.bin" "$bin"
