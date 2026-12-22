#!/bin/sh
# Build the QEMU service test: the release Weather, News and Nami files,
# the chat service and the stream player on the native service layer, the IPv4 stack, DHCP, DNS, SNTP and the TLS client, on
# the OpenCores test MAC. No physical target.
set -eu
cd "$(dirname "$0")/../../../targets/s3"
. ./sources.sh
src=../../tests/device/svc_qemu
dest=../../build/svc_qemu
mkdir -p "$dest"
root=${OPENSSL_ROOT:-$(for d in /opt/homebrew/opt/openssl@3 /usr/local/opt/openssl@3; do
    if [ -d "$d" ]; then echo "$d"; break; fi; done)}
ssl=
if [ -n "$root" ]; then ssl="-I$root/include -L$root/lib"; fi
if ! printf '#include <openssl/evp.h>\n' | cc $ssl -E - >/dev/null 2>&1; then
    # run.py skips without an image.
    rm -f "$dest/primary.bin"
    echo "skip  QEMU service test: no OpenSSL headers, set OPENSSL_ROOT"
    exit 0
fi
# A fresh test CA for each build. Its DER goes into the image, with
# Docker's CA, client certificate and key as PEM (docker.h).
cc -std=c17 -O2 -Wall -Wextra -Werror $ssl -Itests "$src/chain.c" tests/tls_chain.c -lcrypto -o "$dest/chain"
"$dest/chain" "$dest"
# The WireGuard server and this build's keys: the image's /vpn/wg0.conf
# in wg_test.h, the server's side in wg_peer.txt.
cc -std=c17 -O2 -Wall -Wextra -Werror $ssl -Itests "$src/wg_peer.c" tests/wg_peer.c -lcrypto -o "$dest/wg_peer"
"$dest/wg_peer" keys "$dest"
# SSH host keys, a login key and the image's view of them, for this build.
"$python" -B "$src/ssh_keys.py" "$dest"
"$python" -B tls/roots.py tls/roots/names.txt tls/roots/mozilla.crt "$dest/roots.c"
# The test app's package, as an author builds it. asker.c gives os_http its
# network section.
"$python" -B ../../tools/apps/build.py "$src/app" --out "$dest"
od -An -v -tu1 "$dest/asker.app" | sed 's/ *\([0-9][0-9]*\)/\1,/g' >"$dest/asker.inc"
system=../../components/system/src
# The release Weather files compile unchanged. snprintf and strtod are the
# native subsets. S3_BOOT_APPS gives the store room for app values and
# links the rest of the string functions.
flags="$common $freestanding -I. -Itls -Isvc/compat -I$dest -I../../sdk -I../../components/radio/include
       -I../../components/update/include -DS3_COLD_BOOT -DS3_MAPPED -DS3_BOOT_APPS -DSVC_TEST_TRUST
       -DSVC_TEST_NET -Dsnprintf=s3_snprintf -Dstrtod=s3_strtod -fstack-usage
       -DED25519_SIGN -DSSH_TEST_KEY"
# Objects named s3shell-* run from flash (boot/mapped.ld). The probe, the
# scheduler and idle stay in IRAM.
mkdir -p "$dest/obj"
rm -f "$dest"/obj/*
n=0
for file in svc/net.c svc/stack.c svc/system.c svc/room.c svc/conn.c svc/http.c svc/rules.c svc/download.c svc/trust.c \
           svc/tasks.c fiber.c fiber_s3.S ip/core.c ip/tcp.c ip/dhcp.c ip/dns.c ip/sntp.c ip/opencores.c \
           tls/client.c tls/aead.c tls/cert.c tls/curve.c tls/hash.c tls/rsa.c crypto/*.c "$dest/roots.c" \
           boot/loader/sha256.c "$system/weather.c" "$system/forecast.c" ../../components/update/src/json.c \
           store.c format.c decimal.c ssh/ssh.c ssh/packet.c ssh/ed25519.c wg/wg.c wg/blake2s.c; do
    n=$((n + 1))
    "$cc" $flags -c "$file" -o "$dest/obj/s3shell-svc-$n-${file##*/}.o"
done
# News, Nami, Mail, FTP and SSH: the release direct files unchanged, their heap
# on leases in the room (svc/glue.c), with the native job layer and the
# private account files.
for file in "$system/direct/direct.c" "$system/direct/feeds.c" "$system/direct/api.c" \
           "$system/direct/mail.c" "$system/direct/ftp.c" svc/network.c svc/jobs.c svc/app_http.c svc/toolkit.c svc/access.c \
           svc/accounts.c svc/ssh.c; do
    n=$((n + 1))
    heap="-Dcalloc=svc_direct_calloc -Dmalloc=svc_direct_malloc -Dfree=svc_direct_free"
    case $file in *mail.c) heap="-Dmalloc=svc_lent_malloc -Dfree=svc_lent_free" ;; svc/*) heap= ;; esac
    "$cc" $flags -I$system/direct -Dvsnprintf=s3_vsnprintf -Dstrtol=s3_strtol $heap \
        -c "$file" -o "$dest/obj/s3shell-svc-$n-${file##*/}.o"
done
# The VPN: the release os_vpn_* calls, profile parsers and route checks
# unchanged, on svc/vpn.c.
vpn="-I../../components/vpn -I../../components/vpn/include"
for file in svc/vpn.c "$system/vpn.c" ../../components/vpn/wg_profile.c ../../components/vpn/wg_transport.c \
           ../../components/vpn/openvpn.c; do
    n=$((n + 1))
    "$cc" $flags $vpn -I../../sdk/include -c "$file" -o "$dest/obj/s3shell-svc-$n-${file##*/}.o"
done
# FTP's files on the native FAT, on a card in RAM instead of SD.
for file in svc/card.c card/fat.c card/names.c card/volume.c card/directory.c card/files.c \
           tests/ram_card.c ../../components/portal/src/path.c; do
    n=$((n + 1))
    "$cc" $flags -I$system/direct -I../../components/portal/include -I../../components/portal/src \
        -c "$file" -o "$dest/obj/s3shell-svc-$n-${file##*/}.o"
done
for file in svc/glue.c svc/chat.c svc/md5.c "$system/chat_wire.c" "$system/album_jpeg.c" \
           "$gfx/src/text.c" "$src/apps.c" "$src/asker.c"; do
    n=$((n + 1))
    "$cc" $flags -c "$file" -o "$dest/obj/s3shell-svc-$n-${file##*/}.o"
done
# The stream player: svc/play.c feeding the native player (playback.c),
# with music_command and the album pictures, the release's player/
# parsers and the MP3 decoder.
audio="-I../../components/audio/include -I../../components/player/include"
for file in svc/play.c svc/player.c svc/music.c svc/album_fetch.c playback.c "$system/album.c" \
           ../../components/player/src/http.c ../../components/player/src/icy.c \
           ../../components/player/src/machine.c ../../components/player/src/playlist.c \
           ../../components/player/src/resample.c ../../components/player/src/ring.c \
           ../../components/player/src/tracks.c ../../components/player/src/url.c \
           ../../components/audio/src/mp3*.c; do
    n=$((n + 1))
    case $file in */mp3*) speed="-O2 -fno-schedule-insns" ;; *) speed= ;; esac
    "$cc" $flags $audio -I$system/direct $speed -c "$file" -o "$dest/obj/s3shell-svc-$n-${file##*/}.o"
done
# The radio stage's reference: the runner's stream decoded on this
# machine by the same decoder, to compare the guest's samples with.
cc -std=c17 -O2 -Wall -Wextra -Werror $audio "$src/reference.c" ../../components/audio/src/mp3*.c \
    -o "$dest/reference"
program "$dest/primary" --cold --mapped $flags $audio "$src/probe.c" scheduler.c idle.S memory.c app_string.c \
    "$dest"/obj/*.o -lm
cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest"
