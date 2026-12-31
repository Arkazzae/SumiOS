#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../targets/s3"
dest=../../build/nightsky
mkdir -p "$dest"
cc -std=c17 -O2 -Wall -Wextra -Werror -I../../apps/nightsky -I../../sdk/include -I../../components/gfx/include \
    ../../tests/device/nightsky/replay.c ../../apps/nightsky/motion.c -lm -o "$dest/replay"
if [ "${1:-}" = --replay ]; then exit 0; fi
. ./sources.sh
program "$dest/imu" -DS3_BOOT_APPS -I"$board" -I../../components/system/src ../../tests/device/nightsky/probe.c \
    usb/turn.c "$board/bmi270.c" "$board/bmi270_config.c" bus.c memory.c app_string.c format.c decimal.c
