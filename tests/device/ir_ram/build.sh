#!/bin/sh
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
dest=../../build/ir_ram
mkdir -p "$dest"
program "$dest/ir" -DS3_BOOT_APPS -DS3_IR_UNROUTED ../../tests/device/ir_ram/probe.c \
    ir.c memory.c app_string.c format.c decimal.c
