#!/bin/sh
# Compiles the BLE host for the ESP32-S3 with the native build's flags and
# -Werror, then prints code and static sizes. Never touches a device.
set -eu
cd "$(dirname "$0")/.."
. ./sources.sh
dir="$out/ble"
mkdir -p "$dir"
objects=
# The adapter in ble/p256.c needs the shared curve code.
for src in ble/*.c wifi/crypto.c crypto/ec.c crypto/bn.c crypto/bn_soft.c; do
    obj="$dir/$(basename "$src" .c).o"
    case "$src" in wifi/*) obj="$dir/wifi-crypto.o" ;; esac
    $cc $freestanding $common -fstack-usage -c "$src" -o "$obj"
    objects="$objects $obj"
done
xtensa-esp32s3-elf-size $objects
# Static state: the caller owns one ble_host_t and one ble_ll_t.
cat > "$dir/probe.c" <<'PROBE'
#include "../../../targets/s3/ble/ll.h"
ble_host_t ble_host;
ble_ll_t ble_ll;
__typeof__(ble_ll.air) ble_ll_air;
ble_link_t ble_link;
ble_smp_t ble_smp;
ble_bond_t ble_bonds[BLE_BONDS];
PROBE
$cc $freestanding $common -c "$dir/probe.c" -o "$dir/probe.o"
xtensa-esp32s3-elf-nm -S --size-sort "$dir/probe.o"
echo "largest stack frames:"
cat "$dir"/*.su | sort -t"$(printf '\t')" -k2 -n -r | head -8
