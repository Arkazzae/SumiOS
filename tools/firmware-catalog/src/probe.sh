#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
root=${SUMIOS_ROOT:-../..}
s="$root/targets/s3"
mkdir -p private
"${CC:-cc}" -std=c17 -O2 -Wall -Wextra -Werror -I"$s" -I"$root/tests" -I"$root/sdk" \
    src/probe.c "$s"/guest/file.c "$s"/guest/image.c "$s"/guest/record.c "$s"/guest/install.c \
    "$s"/svc/md5.c "$s"/boot/loader/sha256.c -o private/probe
