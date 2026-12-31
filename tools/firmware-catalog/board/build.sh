#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
project="$PWD"
export PREVIEW="$PWD/private/board"
mkdir -p "$PREVIEW"
cd "${SUMIOS_ROOT:-../..}"
python3 -BS "$project/board/fonts.py"
cd targets/s3
export S3_VENDOR_ON=0 S3_VENDOR_BLE=0
. "$project/board/toolchain.sh"
# Only a display, the TCA8418 and a fixed set of input commands in RAM.
program "$PREVIEW/preview" -DSUMI_PORTABLE_REFERENCE -DSUMI_PORTABLE_WHITE \
  -I../../components/ui/src -I"$project/src" "$project"/board/preview.c "$project"/src/quick.c \
  panel.c keys.c bus.c memory.c app_string.c "$keymap" \
  ../../components/ui/src/wordmark.c ../../components/ui/src/track.c ../../components/ui/src/boot.c \
  ../../components/ui/src/dialog.c ../../components/ui/src/status.c \
  "$gfx"/src/text.c "$gfx"/src/path.c "$gfx"/src/shape.c "$gfx"/src/surface.c \
  "$gfx"/assets/icons.c "$PREVIEW"/part-*.c -lm
