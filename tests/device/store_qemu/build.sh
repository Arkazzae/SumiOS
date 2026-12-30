#!/bin/sh
# Build the QEMU store and update test: the native Store and system update
# on the service layer and the IPv4 stack, an A/B loader and the signed
# fixtures. Keys and certificates are made for this build only, into the
# build folder. No physical target.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/store_qemu
dest=../../build/store_qemu
mkdir -p "$dest"
root=${OPENSSL_ROOT:-$(for d in /opt/homebrew/opt/openssl@3 /usr/local/opt/openssl@3; do
    if [ -d "$d" ]; then echo "$d"; break; fi; done)}
ssl=
if [ -n "$root" ]; then ssl="-I$root/include -L$root/lib"; fi
if ! printf '#include <openssl/evp.h>\n' | cc $ssl -E - >/dev/null 2>&1 ||
        ! command -v openssl >/dev/null 2>&1; then
    rm -f "$dest/primary.bin"
    echo "skip  QEMU store test: no OpenSSL, set OPENSSL_ROOT"
    exit 0
fi
cc -std=c17 -O2 -Wall -Wextra -Werror $ssl -Itests "$src/chain.c" tests/tls_chain.c -lcrypto -o "$dest/chain"
"$dest/chain" "$dest"
"$python" -BS ../../tests/device/svc_store/keys.py "$dest"
"$python" -B ../../tools/apps/build.py ../../apps/clock --out "$dest/apps"
"$python" -BS "$src/fixtures.py" package "$dest"
"$python" -B svc/summaries.py "$dest/store_summaries.h"
"$python" -B tls/roots.py tls/roots/names.txt tls/roots/mozilla.crt "$dest/roots.c"
flags="$common $freestanding -I. -Itls -Isvc/compat -I$dest -I../../sdk -I../../components/radio/include
       -I../../components/update/include -DS3_COLD_BOOT -DS3_MAPPED -DS3_BOOT_APPS -DSVC_TEST_TRUST
       -DSVC_TEST_NET -DSTORE_QEMU_BUILT=$(date +%s) -include $dest/key.h
       -Dsnprintf=s3_snprintf -Dstrtod=s3_strtod -fstack-usage"
# Objects named s3shell-* run from flash (boot/mapped.ld). Flash writes
# need flash.c in IRAM, with the probe, the scheduler and idle.
mkdir -p "$dest/obj"
rm -f "$dest"/obj/*
n=0
for file in svc/net.c svc/stack.c svc/system.c svc/room.c svc/conn.c svc/http.c svc/rules.c svc/download.c svc/trust.c \
           svc/tasks.c svc/app_store.c svc/system_update.c card/install.c card/apps.c boot/catalog/gate.c \
           ../../components/system/src/library.c ../../components/system/src/opener.c ../../components/system/src/catalog.c update/official.c fiber.c fiber_s3.S ip/core.c ip/tcp.c \
           ip/dhcp.c ip/dns.c ip/sntp.c ip/opencores.c tls/client.c tls/aead.c tls/cert.c tls/curve.c \
           tls/hash.c tls/rsa.c crypto/*.c "$dest/roots.c" boot/loader/sha256.c update/ota.c \
           update/auth.c update/p256.c ../../components/update/src/json.c \
           ../../components/update/src/update.c store.c format.c decimal.c; do
    n=$((n + 1))
    "$cc" $flags -c "$file" -o "$dest/obj/s3shell-svc-$n-${file##*/}.o"
done
# The slot of the card is empty: the model of the emulator's sessions, pulled.
program "$dest/primary" --cold --mapped $flags $files tests/card_model.c "$src/probe.c" flash.c scheduler.c idle.S memory.c \
    app_string.c "$dest"/obj/*.o -lm -T boot/rom.ld
cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest" --ota "$dest/key.h"
"$python" -BS "$src/fixtures.py" update "$dest"
