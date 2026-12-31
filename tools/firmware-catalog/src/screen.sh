#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
root=${SUMIOS_ROOT:-../..}
s="$root/targets/s3"
ui="$root/components/ui"
gfx="$root/components/gfx"
sys="$root/components/system"
mkdir -p private
clang --target=wasm32 -ffreestanding -nostdlib -O2 -std=c17 -Wall -Werror -fno-builtin -mbulk-memory \
    -Isrc/minilib -I"$gfx/include" -I"$ui/include" -I"$ui/src" -I"$sys/include" -I"$root/sdk" -I"$s" \
    src/screen.c src/quick.c src/minilib/memory.c "$gfx"/src/*.c "$gfx"/assets/*.c \
    "$ui"/src/track.c "$ui"/src/boot.c "$ui"/src/wordmark.c "$ui"/src/dialog.c "$ui"/src/status.c \
    "$s"/guest/file.c "$s"/guest/image.c "$s"/guest/record.c "$s"/svc/md5.c \
    "$s"/boot/loader/sha256.c "$sys"/src/catalog.c \
    -Wl,--no-entry,--gc-sections,--strip-all,--export-memory -Wl,-z,stack-size=131072 -o private/screen.wasm
