#!/bin/sh
set -eu
if [ "$#" -gt 1 ] || { [ "$#" -eq 1 ] && [ "$1" != --apps ]; }; then
    echo "Usage: sh targets/s3/build.sh [--apps]" >&2
    exit 2
fi
cd "$(dirname "$0")"
. ./sources.sh
mkdir -p "$out"
"$python" -B ../../tools/text/make.py ../../apps/qr/text "$out/qr"
"$python" -B ../../tools/text/make.py text "$out/text"
"$python" -B dictionaries.py "$out/compact/text"
cc $common labels.c "$out/text/text.c" "$gfx/assets/font_inter_17_600.c" "$gfx/assets/latin.c" \
    "$gfx/src/text.c" "$gfx/src/color.c" "$gfx/src/surface.c" -o "$out/labels"
"$out/labels" > "$out/labels.c"
panel_objects "$out/panel"
cc $common -DHOST $render "$out"/panel/*.o -o "$out/preview"
"$out/preview" "$out/flash.rgb565" "$out/rescue.rgb565" "$out/flash-pl.rgb565" \
    "$out/settings-pl.rgb565" "$out/rescue-stopped.rgb565" > "$out/frames.rgb565"
"$python" -B check.py
cc $common -I../../apps/qr -ffreestanding -fno-builtin app_test.c memory.c ${render#desktop.c tour.c } -o "$out/app_test"
"$out/app_test"
for mode in ram demo; do
    demo=0
    if [ "$mode" = demo ]; then demo=1; fi
    program "$out/$mode" -DDEMO="$demo" -I../../components/board/src runtime.c scheduler.c idle.S keys.c \
        $keymap bus.c panel.c $strips memory.c $awake $render $stream_s3 "$gfx/src/fill_s3.S"
    xtensa-esp32s3-elf-nm -n "$out/$mode.elf" | grep -E ' (_start|bss_start|bss_end|stack_top)$'
done
# Fibers, the service seam and the release Weather files as objects. The
# .su files give the stack figures in svc/README.md. The QEMU service test
# and services_boot (sources.sh, from boot/build.sh) link them.
mkdir -p "$out/svc"
"$python" -B svc/summaries.py "$out/svc/store_summaries.h"
"$python" -B ../../tools/apps/cover.py --store "$out/svc/store_covers.h"
for src in fiber.c fiber_s3.S svc/*.c ../../components/system/src/weather.c \
           ../../components/system/src/forecast.c ../../components/system/src/city_api.c; do
    "$cc" $common $freestanding -I. -Isvc/compat -I../../components/system/src/direct \
        -I../../components/radio/include -I../../components/update/include -I../../components/player/include \
        -I../../components/audio/include -I../../components/vpn/include -I../../components/portal/include -I../../sdk \
        -I"$out/svc" -DS3_BOOT_APPS -fstack-usage \
        -c "$src" -o "$out/svc/${src##*/}.o"
done
"$python" -B tests/test_image.py
"$python" -B tests/test_ramcheck.py
"$python" -B tests/test_rom.py
"$python" -B tests/test_run.py

# Interactive Cardputer build. Packaging and device I/O are separate.
dir="$out/cardputer"
if [ "$#" -eq 1 ]; then
    "$python" -B ../../tools/apps/build.py --tour boot/emulator/tour.txt --out "$out/boot/apps"
    "$python" -BS tests/transfer_vectors.py "$out/boot/apps/level.app" > "$out/transfer_vectors.h"
    "$python" -B boot/catalog/bind.py --host-table "$out/boot/apps" > "$out/host_apps.h"
    "$python" -B ../../tools/apps/openers.py "$out/openers.h"
    texts=../../components/shell/text
    if [ "$vendor_on" = 1 ]; then
        texts="$out/shell-vendor"
        "$python" -B vendor/texts.py "$texts"
    fi
    "$python" -B ../../tools/text/make.py "$texts" "$out/shell"
    sanitize="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
    shell_objects host cc $sanitize
    sh version.sh > "$out/s3_version.h"
    echo "Store channel: $S3_STORE_CHANNEL"
    "$python" -BS ../../tools/portal/pack.py "$out/portal_web.c"
    shell_objects board "$cc" $freestanding -Dsnprintf=s3_snprintf -DS3_VENDOR_ON=$vendor_on
    # Compile each app with its own dictionary. Do not pick up tests or stale objects.
    panel_objects "$out/panel-apps" $sanitize
    native=$("$python" -B boot/catalog/bind.py --host "$out/boot/apps")
    objects=
    for id in $native; do
        pkg="$out/boot/apps/$id"
        "$python" -B boot/catalog/bind.py --host-header "$pkg" > "$pkg/host.h"
        core=
        case "$id" in
            gameboy) core=../../components/gb ;;
            nes) core=../../components/nes ;;
            snes) core=../../components/snes ;;
            sms) core=../../components/sms ;;
            pce) core=../../components/pce ;;
            gba) core=../../components/gba ;;
            p8) core=../../components/p8 ;;
            files) core=../../components/pictures ;;
        esac
        for src in "../../apps/$id"/*.c "$pkg/text.c" ${core:+"$core"/src/*.c}; do
            if [ "${src##*/}" = test.c ]; then continue; fi
            obj="$pkg/host-${src##*/}.o"
            case "$src" in ../../components/*) obj="$pkg/host-core-${src##*/}.o" ;; esac
            cc $sanitize -I"$pkg" -I../../components/update/include ${core:+-I"$core/include"} \
                $common -include "$pkg/host.h" -c "$src" -o "$obj"
            objects="$objects $obj"
        done
    done
    cc $sanitize $common -I../../sdk -I../../components/update/include -I../../components/system/src \
        -DHOST -DS3_BOOT_APPS -DS3_CARD -DS3_I2S_TEST -I$board $offline $player boot/loader/sha256.c \
        i2s.c speaker.c -DS3_IR_MODEL ir.c $desktop $numbers $package_fonts \
        effects.c $calendar $files $test_files $vault tests/vault_engine.c $hid svc/offline.c \
        badge.c banner.c shot.c -I../../components/shot/include ../../components/shot/src/png.c consent.c svc/access.c svc/accounts.c svc/rules.c ssh/key.c \
        -I../../components/system/src/direct \
        tests/host_apps.c -DS3_HOST_APPS="\"$out/boot/apps/tour.bin\"" card/apps.c card/permit.c sideload.c card/install.c boot/catalog/gate.c \
        openwith.c ../../components/system/src/opener.c \
        boot/catalog/absent.c ../../components/system/src/library.c ../../components/system/src/catalog.c \
        $network ../../components/update/src/json.c \
        "$out"/shell/host/s3shell-*.o "$out"/panel-apps/*.o $objects -lm -o "$out/preview-apps"
    "$out/preview-apps" "$out/flash-apps.rgb565" "$out/system-apps.rgb565" \
        "$out/card.rgb565" "$out/card-pl.rgb565" "$out/check-pl.rgb565" "$out/battery.rgb565" \
        "$out/record-pl.rgb565" "$out/voice-pl.rgb565" "$out/player-pl.rgb565" \
        "$out/transfer-pl.rgb565" "$out/ram-only.rgb565" "$out/install-pl.rgb565" \
        "$out/installing-pl.rgb565" "$out/flash-apps-pl.rgb565" \
        "$out/start-apps-pl.rgb565" "$out/start-apps.rgb565" > "$out/frames-apps.rgb565"
    "$python" -B check.py --card
    interactive_objects
    # The packaged board runs the service network (S3_SERVICES). Without
    # S3_WIFI_ON there is no service link, and every request reports offline.
    services_objects "$out/services"
    board_objects="$out/services/objects"
    dir="$dir/with-apps"
    ram_plan=0
fi
rescue_boot
board_boot "$dir" "${1:-}" keys.c $keymap
if [ "$#" -eq 1 ]; then
    # An image has the closed drivers or our own radio, never both.
    kind=$vendor_on
    [ "$vendor_ble" = 0 ] || kind=ble
    if [ "$vendor_on" = 1 ]; then own=closed; else own=$wifi_on; fi
    "$python" -B tests/wifi_quiet.py --image "$dir/primary.elf" "$own"
    # The closed controller has our host above it, which this one looks for.
    [ "$kind" = ble ] || "$python" -B tests/ble_quiet.py --image "$dir/primary.elf" "$ble_on"
    "$python" -B tests/vendor_quiet.py --image "$dir/primary.elf" "$kind"
    if [ "$vendor_on" = 1 ]; then
        "$python" -B tests/vendor_silence.py "$dir/primary.elf"
        "$python" -B tests/vendor_keys.py "$dir/primary.elf"
    fi
fi
ram_plan=
board_objects=
if [ "$#" -eq 1 ]; then
    # The same partition as the release firmware's.
    cp "$out/boot/apps/apps.bin" "$dir/apps.bin"
fi
