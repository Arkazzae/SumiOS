#!/bin/sh
# Build the QEMU HTTPS probe: the IPv4 stack, DHCP and the TLS server on
# the OpenCores test MAC, serving a page on port 443. The identity is made
# for each build by the release script, into the build directory only.
# No physical target.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/https_qemu
dest=../../build/https_qemu
mkdir -p "$dest"
if ! command -v openssl >/dev/null 2>&1; then
    # run.py skips without an image.
    rm -f "$dest/primary.bin"
    echo "skip  QEMU HTTPS probe: no openssl command for portal-tls.sh"
    exit 0
fi
rm -rf "$dest/card"
sh ../../tools/portal/portal-tls.sh "$dest/card" > /dev/null
"$python" -B "$src/identity.py" "$dest/card/accounts" "$dest/identity.h"
sources="-I. -Itls -I$dest $src/probe.c ip/core.c ip/tcp.c ip/dhcp.c ip/opencores.c
         tls/server.c tls/https.c tls/aead.c tls/cert.c tls/curve.c tls/hash.c tls/rsa.c crypto/*.c
         boot/loader/sha256.c scheduler.c memory.c app_string.c"
program "$dest/primary" --cold $sources
cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest"
