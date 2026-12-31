#!/bin/sh
# All arguments are file or directory paths, never device names.
set -eu
src=$(dirname "$0")
python=${PYTHON:-python3}
mkdir -p "$3"
"$python" -B "$src/pins.py" "$1" "$2" ${4:+"$4"} > "$3/pins.h"
cc -std=c17 -Os -Wall -Wextra -Werror -I"$3" "$src/check.c" "$src/image.c" \
    "$src/sha256.c" -o "$3/check-loader"
"$3/check-loader" "$1" "$2"
ota=
if [ "${4:-}" = --ota ]; then
    components="$src/../../../../components"
    "$python" -B "$src/letters.py" > "$3/letters.h"
    keys="$src/../../keys.c $src/../../bus.c $components/system/src/keymap.c"
    if [ "${5:-}" = --qemu-menu ]; then
        keys="$src/../../guest/qemu/menu.c -Wl,--wrap=loader_draw,--wrap=loader_menu_pick"
    fi
    ota="-DS3_BOOT_PICKER -DS3_FLASH_STORE -D_POSIX_C_SOURCE=200809L -I$components/system/include -I$components/../sdk/include
         $src/menu.c $src/menu_draw.c $src/pick.c $keys
         $src/../../store.c $src/../../app_string.c
         $src/../../guest/record.c $src/../../guest/install.c
         -DS3_AB_BOOT -I$components/update/include
         -DS3_BOOT_SCREEN -DSUMI_PORTABLE_REFERENCE -I$components/board/include
         -I$components/gfx/include -I$components/ui/include
         $src/screen.c $src/../../panel.c
         $components/ui/src/boot.c $components/ui/src/wordmark.c
         $components/gfx/src/surface.c $components/gfx/src/path.c $components/gfx/src/shape.c
         $src/slots.c $src/../../memory.c $src/../../update/ota.c
         $src/../../update/auth.c $src/../../update/p256.c"
    if [ "$#" = 5 ] && [ "$5" != --qemu-menu ]; then
        ota="$ota -include $5"
    fi
fi
xtensa-esp32s3-elf-gcc -std=c17 -Os -Wall -Wextra -Werror -ffreestanding \
    -fno-tree-loop-distribute-patterns -mlongcalls -mtext-section-literals -nostdlib \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$3" -T "$src/loader.ld" -T "$src/../rom.ld" -Wl,-Map="$3/loader.map" \
    "$src/start.S" "$src/boot.c" "$src/image.c" "$src/sha256.c" $ota -lgcc -o "$3/loader.elf"
"$python" -B "$src/../../image.py" "$3/loader.elf" "$3/loader.bin"
