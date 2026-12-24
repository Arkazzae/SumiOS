#!/bin/sh
# Compiles and links the closed radio driver for the ESP32-S3, apart from the
# system. Never touches a device.
#
#   sh targets/s3/vendor/build.sh                    alone.ld, and the sizes
#   sh targets/s3/vendor/build.sh OUT.elf ARGUMENTS  with other compiler
#                                                    arguments: a layout, files
#
# Alone it also links what the system does beside the driver, the writes to the
# flash and the users of the converters, with the switch on, and lets
# ramcheck.py see that no cache goes off under CPU1. That image never runs.
#
# The libraries come from libs.json, by hash, into build/vendor. With
# S3_VENDOR_FROM naming an ESP-IDF folder they are copied from there.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
elf=${1:-}
alone=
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
    obj="$dir/obj/vendor-${src##*/}.o"          # the name that ram.list goes by
    "$cc" $ours -c "$src" -o "$obj"
    objects="$objects $obj"
done

if [ -z "$elf" ]; then
    elf=$dir/alone.elf
    alone=1
    "$python" -B boot/resident.py vendor/ram.list >"$dir/vendor_ram.ld"
    set -- -L"$dir" -T vendor/alone.ld -Wl,-u,vp_start,-u,vp_stop,-u,vp_ask,-u,vx_hold,-u,vx_release,-u,vx_bus_try,-u,vr_transmitter_off,-u,vs_start,-u,vs_scan,-u,vs_stop
fi
"$cc" $ours "$@" $objects -T "$from/ld/esp32s3.rom.ld" -T "$from/ld/esp32s3.rom.api.ld" \
    -T "$from/ld/esp32s3.rom.libgcc.ld" -Wl,--gc-sections,--no-warn-rwx-segments \
    -Wl,--wrap=hal_mac_txq_enable,--wrap=force_txrx_off \
    -Wl,-Map="$elf.map" -L"$from/lib" -Wl,--start-group -lnet80211 -lpp -lcore -lphy -lgcc -Wl,--end-group -o "$elf"
"$python" -B tests/vendor_quiet.py --alone "$elf" "$elf.map"
if [ -n "$alone" ]; then
    "$python" -B boot/resident.py vendor/ram.list --sram0 --map "$elf.map"
    "$python" -B ramcheck.py --driver "$elf"

    beside=$dir/beside
    mkdir -p "$beside"
    cat vendor/ram.list boot/resident.list >"$beside/ram.list"
    "$python" -B boot/resident.py "$beside/ram.list" >"$beside/vendor_ram.ld"
    objects=
    for src in vendor/kernel.c vendor/port_s3.c vendor/port_s3.S vendor/across.c memory.c \
               flash.c battery.c vault_random.c radio/phy/analog.c boot/loader/sha256.c; do
        obj="$beside/vendor-${src##*/}.o"
        "$cc" $ours -DS3_VENDOR_ON=1 -I../../sdk -I../../components/update/include -I../../components/board/src -c "$src" -o "$obj"
        objects="$objects $obj"
    done
    wanted=vp_start,vp_ask,vk_run,s3_flash_read,s3_flash_program,s3_flash_erase,s3_official_io,s3_slot_io
    wanted=$wanted,s3_library_window,s3_library_read,s3_library_program,s3_library_erase,s3_battery_step,vault_random
    "$cc" $ours -L"$beside" -T vendor/alone.ld -T boot/rom.ld "-Wl,-u,$(echo "$wanted" | sed 's/,/,-u,/g')" $objects \
        -Wl,--gc-sections,--no-warn-rwx-segments,-Map="$beside/beside.map" -lgcc -o "$beside/beside.elf"
    "$python" -B ramcheck.py --driver "$beside/beside.elf"
    echo "beside.elf turns no cache off under CPU1"
fi
xtensa-esp32s3-elf-size -A "$elf" | awk '$2 > 0 && $1 ~ /^\./ && $1 !~ /debug|xt\.|comment|xtensa/ { print $1, $2 }'
