#!/bin/sh
# The guest and the system of session.c, for the emulator: `make test-s3-guest`.
set -eu
cd "$(dirname "$0")/../.."
export S3_VENDOR_ON=0
. ./sources.sh
dir="$out/guest"
mkdir -p "$dir"
$cc -std=c17 -Os -Wall -Wextra -Werror $freestanding -T guest/qemu/guest.ld guest/qemu/start.S guest/qemu/guest.c \
    -o "$dir/guest.elf"
"$python" -B guest/qemu/pack.py "$dir/guest.elf" "$dir/file.bin"
sh guest/build.sh "$dir"
[ -e "$out/rescue/rescue.bin" ] || rescue_boot
program "$dir/primary" --cold -DS3_BOOT_APPS -DS3_FLASH_STORE -Wa,-I"$dir" -T boot/rom.ld -I../../sdk \
    -I../../components/update/include guest/qemu/session.c guest/system.c guest/install.c guest/file.c \
    guest/image.c guest/record.c guest/enter.c guest/next.c guest/jump.S svc/md5.c boot/loader/sha256.c flash.c memory.c
cp "$out/rescue/rescue.bin" "$dir/rescue.bin"
sh boot/loader/build.sh "$dir/primary.bin" "$dir/rescue.bin" "$dir" --ota
