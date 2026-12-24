#!/bin/sh
# Compiles and links the closed radio driver for the ESP32-S3, apart from the
# system. Never touches a device.
#
#   sh targets/s3/vendor/build.sh                    alone.ld, and the sizes
#   sh targets/s3/vendor/build.sh OUT.elf ARGUMENTS  with other compiler
#                                                    arguments: a layout, files
#
# The libraries come from libs.json, by hash, into build/vendor. With
# S3_VENDOR_FROM naming an ESP-IDF folder they are copied from there.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
elf=${1:-}
[ "$#" = 0 ] || shift
cd "$here"
. ./sources.sh
dir=../../build/vendor
from=$dir/espressif
mkdir -p "$dir/obj"
"$python" -B vendor/fetch.py "$from" ${S3_VENDOR_FROM:+--from "$S3_VENDOR_FROM"}

# Espressif's own few files, and the check of our picture of their interface.
theirs="$freestanding -std=c17 -Os -Wall -Wno-enum-compare -ffunction-sections -fdata-sections -Ivendor/idf -I$from/include"
"$cc" $theirs -Wextra -Werror -c vendor/abi_check.c -o "$dir/obj/abi_check.o"
"$cc" $theirs -c "$from/src/phy_init_data.c" -o "$dir/obj/phy_init_data.o"
"$cc" $theirs -c "$from/src/esp_wifi_regulatory.c" -o "$dir/obj/regulatory.o"

ours="$freestanding $common -std=c17 -DS3_BOOT_APPS ${S3_VENDOR_FLAGS:-}"
objects="$dir/obj/phy_init_data.o $dir/obj/regulatory.o"
for src in vendor/kernel.c vendor/heap.c vendor/osi.c vendor/port_s3.c vendor/port_s3.S vendor/across.c \
           vendor/radio.c vendor/parts.c vendor/station.c vendor/mute.c memory.c app_string.c; do
    obj="$dir/obj/${src##*/}.o"
    "$cc" $ours -c "$src" -o "$obj"
    objects="$objects $obj"
done

if [ -z "$elf" ]; then
    elf=$dir/alone.elf
    set -- -T vendor/alone.ld -Wl,-u,vp_start,-u,vp_stop,-u,vr_transmitter_off,-u,vs_start,-u,vs_scan,-u,vs_stop
fi
"$cc" $ours "$@" $objects -T "$from/ld/esp32s3.rom.ld" -T "$from/ld/esp32s3.rom.api.ld" \
    -T "$from/ld/esp32s3.rom.libgcc.ld" -Wl,--gc-sections,--no-warn-rwx-segments \
    -Wl,--wrap=hal_mac_txq_enable,--wrap=force_txrx_off \
    -Wl,-Map="$elf.map" -L"$from/lib" -Wl,--start-group -lnet80211 -lpp -lcore -lphy -lgcc -Wl,--end-group -o "$elf"
"$python" -B tests/vendor_quiet.py --alone "$elf" "$elf.map"
xtensa-esp32s3-elf-size -A "$elf" | awk '$2 > 0 && $1 ~ /^\./ && $1 !~ /debug|xt\.|comment|xtensa/ { print $1, $2 }'
