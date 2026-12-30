#!/bin/sh
# Compiles and links the closed Bluetooth controller for the ESP32-S3, apart
# from the system. Never touches a device. The arguments are those of build.sh,
# and the libraries come the same way. The image keeps off the air, see
# ble_mute.c, unless S3_VENDOR_SPEAKS is 1.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
elf=${1:-}
alone=
[ "$#" = 0 ] || shift
cd "$here"
. ./sources.sh
dir=../../build/vendor
from=$dir/espressif
mkdir -p "$dir/ble"
"$python" -B vendor/fetch.py "$from" ${S3_VENDOR_FROM:+--from "$S3_VENDOR_FROM"}

# Their table of functions stands in a source file. Its declarations alone:
sed -nE -e '/^#define (OSI_|BTDM_LPCLK_SEL)/p' -e '/^typedef struct vhci_host_callback/,/^}/p' \
    -e '/^struct osi_funcs_t \{/,/^};/p' \
    -e '/^extern .*(btdm_vnd|btdm_in_wakeup)/d' -e '/^extern .*(btdm_|API_vhci|coex_pti|sdk_config)[a-zA-Z0-9_]*\(/p' \
    "$from/src/bt.c" >"$dir/ble/espressif_bt.h"

theirs="$freestanding -std=c17 -Os -Wall -Wno-enum-compare -ffunction-sections -fdata-sections -Ivendor/idf -I$from/include"
"$cc" $theirs -Wextra -Werror -I"$dir/ble" -c vendor/ble_abi_check.c -o "$dir/ble/abi_check.o"
"$cc" $theirs -c "$from/src/phy_init_data.c" -o "$dir/ble/phy_init_data.o"

ours="$freestanding $common -std=c17 -DS3_BOOT_APPS -DS3_VENDOR_BLE ${S3_VENDOR_FLAGS:-}"
objects="$dir/ble/phy_init_data.o"
mute=vendor/ble_mute.c wrap=,--wrap=r_sch_prog_push speaks=
[ "${S3_VENDOR_SPEAKS:-0}" = 0 ] || mute='' wrap='' speaks=speaks
for src in vendor/kernel.c vendor/heap.c vendor/port_s3.c core1.c vendor/port_s3.S vendor/across.c vendor/radio.c \
           vendor/ble_osi.c vendor/ble_parts.c vendor/bluetooth.c vendor/ring.c vendor/hci.c vendor/watch.c vendor/data.c $mute \
           memory.c app_string.c; do
    obj="$dir/ble/vendor-${src##*/}.o"          # the name that ram.list goes by
    "$cc" $ours -c "$src" -o "$obj"
    objects="$objects $obj"
done

if [ -z "$elf" ]; then
    elf=$dir/alone_ble.elf
    alone=1
    "$python" -B boot/resident.py vendor/ram.list >"$dir/ble/vendor_ram.ld"
    # Our host above it is not in this link, so its two callbacks lead anywhere.
    set -- -L"$dir/ble" -T vendor/alone.ld -Wl,-u,vw_start,-u,vw_poll,-u,vw_stop,-u,vx_hold,-u,vx_release \
        -Wl,--defsym,ble_controller_event=vw_cut,--defsym,ble_controller_acl=vw_cut
fi
"$cc" $ours "$@" $objects -T "$from/ld/esp32s3.rom.ld" -T "$from/ld/esp32s3.rom.api.ld" \
    -T "$from/ld/esp32s3.rom.libgcc.ld" -Wl,--gc-sections,--no-warn-rwx-segments \
    -Wl,--wrap=force_txrx_off,--wrap=ets_printf$wrap \
    -Wl,-Map="$elf.map" -L"$from/lib" -Wl,--start-group -lbtdm_app_flash -lbtbb -lphy -lgcc -Wl,--end-group -o "$elf"
"$python" -B tests/vendor_quiet.py --alone-ble "$elf" "$elf.map" $speaks
if [ -n "$alone" ]; then
    "$python" -B boot/resident.py vendor/ram.list --sram0 --map "$elf.map"
    "$python" -B ramcheck.py --driver "$elf"
fi
xtensa-esp32s3-elf-size -A "$elf" | awk '$2 > 0 && $1 ~ /^\./ && $1 !~ /debug|xt\.|comment|xtensa/ { print $1, $2 }'
