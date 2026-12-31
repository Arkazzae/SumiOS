#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
project="$PWD"
dest="$PWD/private/board"
mkdir -p "$dest"
node board/labels.cjs private/screen.wasm > "$dest/labels.h"
cd "${SUMIOS_ROOT:-../..}/targets/s3"
export S3_VENDOR_ON=0 S3_VENDOR_BLE=0
. "$project/board/toolchain.sh"
for name in selector walk; do
    opts=
    if [ "$name" = walk ]; then opts=-DQUICK_WALK; fi
    program "$dest/$name" -DS3_BOOT_SCREEN -DSUMI_PORTABLE_REFERENCE -DSUMI_PORTABLE_WHITE $opts \
        -I"$project/src" -I"$dest" "$project"/board/standalone.c "$project"/board/quick_draw.c \
        "$project"/src/quick.c boot/loader/screen.c panel.c keys.c bus.c memory.c app_string.c "$keymap" \
        ../../components/ui/src/wordmark.c ../../components/ui/src/boot.c \
        "$gfx"/src/path.c "$gfx"/src/shape.c "$gfx"/src/surface.c -lm
done
