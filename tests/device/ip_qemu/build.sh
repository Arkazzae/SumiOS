#!/bin/sh
# Build the QEMU network probe: the IPv4 stack, the DHCP client and the
# TLS client on the OpenCores test MAC. No physical target.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/ip_qemu
dest=../../build/ip_qemu
mkdir -p "$dest"
root=${OPENSSL_ROOT:-$(for d in /opt/homebrew/opt/openssl@3 /usr/local/opt/openssl@3; do
    if [ -d "$d" ]; then echo "$d"; break; fi; done)}
ssl=
if [ -n "$root" ]; then ssl="-I$root/include -L$root/lib"; fi
if ! printf '#include <openssl/evp.h>\n' | cc $ssl -E - >/dev/null 2>&1; then
    # run.py skips without an image.
    rm -f "$dest/primary.bin"
    echo "skip  QEMU network probe: no OpenSSL headers, set OPENSSL_ROOT"
    exit 0
fi
# A fresh test CA for each build. Its pin and the build time go into the image.
cc -std=c17 -O2 -Wall -Wextra -Werror $ssl -Itests "$src/chain.c" tests/tls_chain.c -lcrypto -o "$dest/chain"
"$dest/chain" "$dest"
"$python" -B tls/roots.py tls/roots/names.txt tls/roots/mozilla.crt "$dest/roots.c"
sources="-I. -Itls -I$dest $src/probe.c ip/core.c ip/tcp.c ip/dhcp.c ip/opencores.c
         tls/client.c tls/aead.c tls/cert.c tls/curve.c tls/hash.c tls/rsa.c crypto/*.c $dest/roots.c
         boot/loader/sha256.c
         scheduler.c memory.c app_string.c"
program "$dest/primary" --cold $sources
cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest"
