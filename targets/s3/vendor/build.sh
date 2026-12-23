#!/bin/sh
# Compiles and links the closed radio driver for the ESP32-S3, apart from the
# system. Never touches a device.
#
#   sh targets/s3/vendor/build.sh                    alone.ld, and the sizes
#   sh targets/s3/vendor/build.sh OUT.elf ARGUMENTS  with other compiler
#                                                    arguments: a layout, files
#
# It only looks for networks. With S3_VENDOR_JOIN=1 it can join them too: then
# Espressif's wpa_supplicant is in it, and it sends.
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
join=${S3_VENDOR_JOIN:-0}
obj=$dir/obj
[ "$join" = 0 ] || obj=$dir/obj-join
mkdir -p "$obj"
"$python" -B vendor/fetch.py "$from" ${S3_VENDOR_FROM:+--from "$S3_VENDOR_FROM"}

# Espressif's own few files, and the check of our picture of their interface.
theirs="$freestanding -std=c17 -Os -Wall -Wno-enum-compare -ffunction-sections -fdata-sections -Ivendor/idf -I$from/include"
"$cc" $theirs -Wextra -Werror -c vendor/abi_check.c -o "$obj/abi_check.o"
"$cc" $theirs -c "$from/src/phy_init_data.c" -o "$obj/phy_init_data.o"
"$cc" $theirs -c "$from/src/esp_wifi_regulatory.c" -o "$obj/regulatory.o"

ours="$freestanding $common -std=c17 -DS3_BOOT_APPS ${S3_VENDOR_FLAGS:-}"
objects="$obj/phy_init_data.o $obj/regulatory.o"
if [ "$join" = 0 ]; then
    way=--alone name=alone uses=
    mute="-Wl,--wrap=hal_mac_txq_enable"
    more=vendor/mute.c
else
    way=--joins name=join uses=-Wl,-u,vs_join,-u,vs_rejoin,-u,vs_leave,-u,vs_settled
    mute=
    more="crypto/bn.c crypto/bn_soft.c crypto/ec.c wifi/crypto.c wifi/wpa3.c wifi/frame.c boot/loader/sha256.c"
    # Theirs as they come: another dialect of C, and none of our warnings.
    # pmksa_cache.c counts on whole numbers that wrap.
    wpa="$freestanding -std=gnu17 -Os -ffunction-sections -fdata-sections -include supplicant_opt.h
         -Ivendor/wpa/port -Ivendor/idf"
    folders="$from/include $from/wpa $from/wpa/port/include $from/wpa/include $from/wpa/src $from/wpa/src/utils
             $from/wpa/esp_supplicant/include $from/wpa/esp_supplicant/src"
    for src in $(sed "s,^,$from/wpa/," vendor/wpa/sources.txt) vendor/wpa/loop.c; do
        "$cc" $wpa -w -fwrapv $(printf ' -I%s' $folders) -c "$src" -o "$obj/wpa-${src##*/}.o"
        objects="$objects $obj/wpa-${src##*/}.o"
    done
    for src in ec crypto port hooks join; do
        "$cc" $wpa -Wall -Wextra -Werror $(printf ' -isystem %s' $folders) -c "vendor/wpa/$src.c" -o "$obj/wpa-ours-$src.o"
        objects="$objects $obj/wpa-ours-$src.o"
    done
    ours="$ours -DS3_VENDOR_JOIN"
fi
for src in vendor/kernel.c vendor/heap.c vendor/osi.c vendor/port_s3.c vendor/port_s3.S vendor/radio.c \
           vendor/parts.c vendor/station.c memory.c app_string.c $more; do
    "$cc" $ours -c "$src" -o "$obj/${src##*/}.o"
    objects="$objects $obj/${src##*/}.o"
done

if [ -z "$elf" ]; then
    elf=$dir/$name.elf
    set -- -T vendor/alone.ld -Wl,-u,vp_start,-u,vp_stop,-u,vr_transmitter_off,-u,vs_start,-u,vs_scan,-u,vs_stop $uses
fi
"$cc" $ours "$@" $objects -T "$from/ld/esp32s3.rom.ld" -T "$from/ld/esp32s3.rom.api.ld" \
    -T "$from/ld/esp32s3.rom.libgcc.ld" -Wl,--gc-sections,--no-warn-rwx-segments \
    -Wl,--wrap=force_txrx_off $mute \
    -Wl,-Map="$elf.map" -L"$from/lib" -Wl,--start-group -lnet80211 -lpp -lcore -lphy -lgcc -Wl,--end-group -o "$elf"
"$python" -B tests/vendor_quiet.py $way "$elf" "$elf.map"
xtensa-esp32s3-elf-size -A "$elf" | awk '$2 > 0 && $1 ~ /^\./ && $1 !~ /debug|xt\.|comment|xtensa/ { print $1, $2 }'
