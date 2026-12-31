#!/bin/sh
# Build the QEMU fixtures and start the integration test. No physical target.
set -eu
if [ "$#" -gt 1 ] || { [ "$#" -eq 1 ] && [ "$1" != --apps ]; }; then
    echo "Usage: sh targets/s3/boot/build.sh [--apps]" >&2
    exit 2
fi
cd "$(dirname "$0")/.."
# The emulator has no modem, and the sessions' test data need the room that the
# closed Wi-Fi driver takes in the RAM plan. So all of these images are built
# without it, the board's too. test-s3-product starts the one with it.
export S3_VENDOR_ON=0
sh build.sh "$@"
. ./sources.sh
if [ "$#" -eq 1 ]; then
    # The board with the service layer and Weather: a link and size check.
    services_boot "$out/services"
fi
"$python" -B ../../tests/device/services/ram.py
"$python" -B ../../tests/device/ir_ram/run.py
sh ../../tests/device/core_ram/build.sh --qemu
sh ../../tests/device/bare_ram/build.sh --qemu
sh ../../tests/device/kv_ram/build.sh --qemu
sh ../../tests/device/transfer_ram/build.sh --qemu
sh ../../tests/device/bench/build.sh
unit=../../tests/device/update
dest="$out/update"
mkdir -p "$dest"
"$python" -B "$unit/native_vectors.py" --key > "$dest/update_test_key.h"
"$python" -B "$unit/native_vectors.py" > "$dest/update_vectors.h"
program "$dest/primary" --cold -I"$dest" -include "$dest/update_test_key.h" \
    -I../../components/update/include "$unit/native.c" update/verify.c update/auth.c update/p256.c \
    boot/loader/sha256.c ../../components/update/src/update.c ../../components/update/src/json.c \
    memory.c app_string.c
cp "$out/rescue/rescue.bin" "$dest/rescue.bin"
sh boot/loader/build.sh "$dest/primary.bin" "$dest/rescue.bin" "$dest"
# The list of official packages on the emulated flash, with lists signed
# by a key made for this build.
official="$out/official"
mkdir -p "$official"
"$python" -B ../../tests/device/official/vectors.py "$official"
program "$official/primary" --cold -I"$official" -include "$official/key.h" -T boot/rom.ld \
    -I../../components/update/include ../../tests/device/official/native.c update/official.c \
    update/verify.c update/auth.c update/p256.c boot/loader/sha256.c flash.c \
    ../../components/update/src/update.c ../../components/update/src/json.c memory.c app_string.c
cp "$out/rescue/rescue.bin" "$official/rescue.bin"
sh boot/loader/build.sh "$official/primary.bin" "$official/rescue.bin" "$official"
for variant in A B; do
    "$python" -B ../../tests/device/window/app/build.py "$variant" "$out/window/app_$variant"
done
win=../../tests/device/window
program "$out/window/primary" --cold "$win/main/native.c" "$win/app/work.c" memory.c -T boot/rom.ld
cp "$out/rescue/rescue.bin" "$out/window/rescue.bin"
sh boot/loader/build.sh "$out/window/primary.bin" "$out/window/rescue.bin" "$out/window"
# Packages of up to four pages through the board's launch checks and app window.
multi=../../tests/device/multipage
mkdir -p "$out/multipage"
"$python" -B ../../tools/apps/build.py "$multi/wide" "$multi/narrow" --out "$out/multipage/apps"
"$python" -B "$multi/fixture.py" "$out/multipage/apps" "$out/multipage/fixture_pins.h"
program "$out/multipage/primary" --cold -I"$out/multipage" -I"$multi" -I../../sdk "$multi/native.c" \
    boot/catalog/map.c boot/loader/sha256.c ../../components/system/src/catalog.c memory.c app_string.c -T boot/rom.ld
cp "$out/rescue/rescue.bin" "$out/multipage/rescue.bin"
sh boot/loader/build.sh "$out/multipage/primary.bin" "$out/multipage/rescue.bin" "$out/multipage"
fib=../../tests/device/fiber
mkdir -p "$out/fiber"
program "$out/fiber/primary" --cold "$fib/native.c" fiber.c fiber_s3.S memory.c -T boot/rom.ld
cp "$out/rescue/rescue.bin" "$out/fiber/rescue.bin"
sh boot/loader/build.sh "$out/fiber/primary.bin" "$out/fiber/rescue.bin" "$out/fiber"
# The BLE P-256 adapter on the curve code, with its cost in the emulator.
mkdir -p "$out/p256"
program "$out/p256/primary" --cold ../../tests/device/ble_p256/native.c ble/p256.c crypto/ec.c \
    crypto/bn.c crypto/bn_soft.c memory.c -T boot/rom.ld
cp "$out/rescue/rescue.bin" "$out/p256/rescue.bin"
sh boot/loader/build.sh "$out/p256/primary.bin" "$out/p256/rescue.bin" "$out/p256"
dir="$out/boot"
if [ "$#" -eq 1 ]; then
    dir="$dir/with-apps"
fi
if [ "$#" -eq 1 ]; then
    cold_boot "$dir" --apps boot/primary.c $test_files
else
    cold_boot "$dir" "" boot/primary.c
fi
mkdir -p "$dir/trial"
program "$dir/trial/primary" --cold boot/trial_test.c
cp "$dir/rescue.bin" "$dir/trial/rescue.bin"
sh boot/loader/build.sh "$dir/trial/primary.bin" "$dir/trial/rescue.bin" "$dir/trial"
mkdir -p "$dir/stops"
program "$dir/stops/primary" --cold boot/stops_test.c
cp "$dir/rescue.bin" "$dir/stops/rescue.bin"
sh boot/loader/build.sh "$dir/stops/primary.bin" "$dir/stops/rescue.bin" "$dir/stops"
sh guest/qemu/build.sh
mkdir -p "$dir/rtc"
program "$dir/rtc/primary" --cold boot/rtc_test.c rtc.c clock.c memory.c
cp "$dir/rescue.bin" "$dir/rtc/rescue.bin"
sh boot/loader/build.sh "$dir/rtc/primary.bin" "$dir/rtc/rescue.bin" "$dir/rtc"
session="boot/input.c boot/session.c -DS3_ADC_TEST -DS3_I2S_TEST -DS3_AUDIO_SESSION
         -Wl,--wrap=s3_battery_step,--wrap=s3_bus_write"
if [ "$#" -eq 1 ]; then
    # The sessions run the packaged board's services too. The card,
    # OTA, voice and Portal sessions' test files leave no room for them, so
    # their network calls report offline (svc/offline.c).
    "$python" -B "$unit/native_vectors.py" --file > "$out/update/fixture.update"
    board_boot "$dir/card" --apps --virtual-card boot/input.c boot/card.c boot/card.S \
        -include "$out/update/update_test_key.h"
    ota="$dir/ota"
    "$python" -BS "$unit/ota_vectors.py" "$ota" --board "$out/cardputer/with-apps"
    # The installer and the entire signed update must fit in one system
    # slot. Like the card session, the installer works offline. Only the
    # installer omits the Portal pages, accelerometer program and the
    # tiles of apps that it does not have. The update carries the full board.
    grep -v 'portal_web\.c\.o$' "$shared/objects" > "$ota/objects"
    "$python" -BS boot/few_tiles.py "$ota/tiles"
    rm -rf "$ota/shell"
    mkdir "$ota/shell"
    cp "$out"/shell/board/s3shell-*.o "$ota/shell"
    rm "$ota/shell/s3shell-ui-launcher.c.o"
    board_objects="$ota/objects"
    board_shell="$ota/shell"
    board_boot "$ota" --apps --virtual-card boot/input.c boot/ota.c boot/ota.S boot/no_pages.c \
        "$ota/tiles/launcher.c" -I../../components/ui/src -DS3_ADC_TEST -include "$ota/key.h" -Wl,--wrap=s3_home_render,--wrap=bmi270_step
    sh boot/loader/build.sh "$ota/primary.bin" "$ota/rescue.bin" "$ota" --ota "$ota/key.h"
    board_objects="$out/services/objects"
    board_shell=
    ram_plan=1536
    board_boot "$dir/transfer" --apps --virtual-card boot/input.c boot/transfer.c \
        -Wl,--wrap=s3_transfer_usb
    # The model of the USB controller is large.
    ram_plan=5120
    board_boot "$dir/hid" --apps --virtual-usb boot/hid_session.c \
        -DS3_I2S_TEST -DS3_ADC_TEST -Wl,--wrap=s3_bus_read,--wrap=direct_run,--wrap=s3_hid_step
    # Its own music stays in flash; the card model and a few words are in RAM.
    # The session's code does not fit the resident window: it is compiled here,
    # under a name the linker puts in flash. It reads its own plan's table, so
    # that plan is written before this compile; board_boot writes the same one
    # again for the link.
    ram_plan=2048
    session_object="$dir/arena/obj/s3shell-test-arena.o"
    mkdir -p "$dir/arena/obj"
    # The large app it opens is in its flash alone, see disk.py.
    "$python" -B ../../tools/apps/build.py ../../tests/device/large_app/large --out "$dir/arena/apps"
    "$python" -BS ../../tests/device/large_app/pin.py "$dir/arena/apps/large.app" > "$dir/arena/large_pin.h"
    # In a subshell: ram_places sets ram_dir, and a later image without a
    # plan must not find it.
    (ram_places "$dir/arena"
    "$cc" -I"$ram_dir" -I"$dir/arena" $common $freestanding -I. $interactive -DS3_MAPPED -DS3_COLD_BOOT -I$board \
        -I../../sdk -I../../components/system/src -I../../components/radio/include -I../../components/update/include \
        -I../../components/vpn/include -I../../components/audio/include \
        -I../../components/player/include -Isvc/compat -c boot/arena_session.c -o "$session_object")
    board_objects="$out/services/objects"
    board_boot "$dir/arena" --apps --virtual-card "$session_object" boot/arena.S \
        -DS3_I2S_TEST -DS3_ADC_TEST -DS3_AUDIO_SESSION \
        -Wl,--wrap=model_sector,--wrap=s3_play_output,--wrap=s3_show,--wrap=direct_run,--wrap=s3_bus_write,--wrap=s3_app_buffer,--wrap=vault_random,--wrap=s3_official
    board_objects=
    ram_plan=
    board_boot "$dir/voice" --apps --virtual-files boot/input.c boot/voice.c \
        -DS3_VOICE_SESSION -DS3_I2S_TEST -DS3_AUDIO_SESSION -DS3_ADC_TEST -Wl,--wrap=s3_bus_write
    # The vault session scripts vault_random, which the service network's
    # seed would also draw from at boot.
    board_boot "$dir/vault" --apps --virtual-files boot/input.c boot/vault_session.c \
        -DS3_VAULT_SESSION -DS3_I2S_TEST -DS3_ADC_TEST -Wl,--wrap=vault_random
    board_boot "$dir/portal" --apps --virtual-files --virtual-usb boot/input.c boot/portal_session.c \
        -DS3_PORTAL_SESSION -DS3_I2S_TEST -DS3_ADC_TEST -Wl,--wrap=vault_random,--wrap=s3_portal_step
    board_boot "$dir/recovery" --apps boot/input.c boot/recovery_session.c -DS3_I2S_TEST -DS3_ADC_TEST
    # As the board starts for its owner, without input.c's small launcher.
    board_boot "$dir/start" --apps boot/start_session.c -DS3_I2S_TEST -DS3_ADC_TEST
    board_objects="$out/services/objects"
    ram_plan=1536
    board_boot "$dir/session" --apps $session -Wl,--wrap=s3_bus_read
    # The boot menu with a guest on the card. The keys and the card are its own.
    ram_plan=2048
    board_boot "$dir/flow" --apps --virtual-card guest/qemu/flow.c guest/qemu/flow.S \
        -DS3_I2S_TEST -DS3_ADC_TEST -Wl,--wrap=model_sector,--wrap=s3_home_boot
    # The same system once with the loader keyboard, once without it.
    sh boot/loader/build.sh "$dir/flow/primary.bin" "$dir/flow/rescue.bin" "$dir/early" --ota --qemu-menu
    board_objects=
    ram_plan=
    # Apps on an emulated card through the board's library, gate and flash.
    cards=../../tests/device/card_apps
    mkdir -p "$out/card_apps"
    "$python" -B ../../tools/apps/build.py "$cards/probe" --out "$out/card_apps/apps"
    "$python" -B "$cards/fixture.py" "$out/multipage/apps" "$out/card_apps/apps" "$out/card_apps"
    program "$out/card_apps/primary" --cold -I"$out/card_apps" -I"$cards" -I../../tests/device/multipage \
        -include "$out/card_apps/key.h" -DS3_BOOT_APPS -DS3_FLASH_STORE -T boot/rom.ld -I../../sdk \
        -I../../components/system/src -I../../components/update/include $files \
        "$cards/native.c" "$cards/card.c" tests/card_model.c card/apps.c card/permit.c store.c boot/catalog/gate.c \
        ../../components/system/src/library.c ../../components/system/src/opener.c ../../components/system/src/catalog.c boot/catalog/map.c \
        boot/loader/sha256.c boot/catalog/absent.c update/official.c update/verify.c update/auth.c \
        update/p256.c flash.c \
        ../../components/update/src/update.c ../../components/update/src/json.c memory.c app_string.c
    cp "$out/rescue/rescue.bin" "$out/card_apps/rescue.bin"
    sh boot/loader/build.sh "$out/card_apps/primary.bin" "$out/card_apps/rescue.bin" "$out/card_apps"
    "$python" -BS boot/bundle.py
    "$python" -BS tests/test_bundle.py
    "$python" -BS tests/test_ota.py
else
    board_boot "$dir/session" "" $session
fi
"$python" -B boot/disk.py "$@"
# The IPv4 stack in QEMU against slirp, an independent TCP/IP peer.
sh ../../tests/device/ip_qemu/build.sh
"$python" -B ../../tests/device/ip_qemu/run.py
# The TLS server on the same stack, serving HTTPS through slirp's hostfwd
# to openssl s_client in the runner, with an identity from portal-tls.sh.
sh ../../tests/device/https_qemu/build.sh
"$python" -B ../../tests/device/https_qemu/run.py
# The release Weather service on the native service layer and IPv4 stack
# in QEMU, against local DNS, SNTP and HTTPS servers.
sh ../../tests/device/svc_qemu/build.sh
"$python" -B ../../tests/device/svc_qemu/run.py
# The native Store and system update over the same network, then the A/B
# loader booting what they wrote, with keys made for this build.
sh ../../tests/device/store_qemu/build.sh
"$python" -B ../../tests/device/store_qemu/run.py
