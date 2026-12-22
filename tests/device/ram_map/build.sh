#!/bin/sh
# One RAM image for the ROM download path and its layout check. No serial
# port is opened.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/ram_map
dest=../../build/ram_map
mkdir -p "$dest"
program "$dest/ram_map" -I"$src" "$src/probe.c" "$src/entry.S" memory.c
"$python" -B "$src/layout.py" "$dest/ram_map.elf"
