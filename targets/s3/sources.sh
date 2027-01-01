# Shared by the RAM, Cardputer and emulator builds. Run from targets/s3.
gfx=../../components/gfx
out=../../build/s3
cc=xtensa-esp32s3-elf-gcc
python=${PYTHON:-python3}
# A standalone compiler on PATH takes priority. Also find an unpacked
# toolchain without sourcing any SDK's export script.
if ! command -v "$cc" >/dev/null 2>&1; then
    for bin in "$HOME"/esp/tools/tools/xtensa-esp-elf/*/xtensa-esp-elf/bin \
               "$HOME"/.espressif/tools/xtensa-esp-elf/*/xtensa-esp-elf/bin; do
        if [ -x "$bin/$cc" ]; then
            export PATH="$bin:$PATH"
            break
        fi
    done
    command -v "$cc" >/dev/null 2>&1 || {
        echo "Put the Xtensa GCC 15.2 directory containing $cc on PATH" >&2
        exit 1
    }
fi
freestanding="-ffreestanding -fno-tree-loop-distribute-patterns -mlongcalls -mtext-section-literals -nostdlib"
# The product's switch for Espressif's closed Wi-Fi driver, 0 or 1: vendor/on.h
# has it on. An image with the driver has a RAM plan of its own.
vendor_on=${S3_VENDOR_ON:-$(sed -n 's/^#define S3_VENDOR_PRODUCT //p' vendor/on.h)}
# The one for his Bluetooth controller, which has no use without the driver.
vendor_ble=${S3_VENDOR_BLE:-$(sed -n 's/^#define S3_VENDOR_BLE_PRODUCT //p' vendor/on.h)}
case $vendor_on$vendor_ble in
    ?0|11) ;;
    01) vendor_ble=0 ;;
    *) echo "S3_VENDOR_BLE is 0 or 1, not \"$vendor_ble\"" >&2; exit 1 ;;
esac
# CPU1 sends the pictures of a large app, 0 or 1 (send.h).
send_on=${S3_SEND:-1}
case $send_on in
    0|1) ;;
    *) echo "S3_SEND is 0 or 1, not \"$send_on\"" >&2; exit 1 ;;
esac
ram_data=
case $vendor_on in
    0) ;;
    1)
        if [ "${S3_WIFI_ON:-0}${S3_BLE_ON:-0}" != 00 ]; then echo "S3_VENDOR_ON excludes S3_WIFI_ON and S3_BLE_ON" >&2; exit 1; fi
        . vendor/objects.sh
        "$python" -B vendor/fetch.py "$vendor_from" ${S3_VENDOR_FROM:+--from "$S3_VENDOR_FROM"} || return 1
        ram_data="--data $out/ram-vendor"
        "$python" -B vendor/ram_plan.py "$out/ram-vendor" "$vendor_ble" || return 1 ;;
    *) echo "S3_VENDOR_ON is 0 or 1, not \"$vendor_on\"" >&2; exit 1 ;;
esac
# The addresses of the large static buffers (tools/ram). Every image takes the
# chip's data ranges from ram_plan.h, so it is written before any compile.
"$python" -B ../../tools/ram/plan.py $ram_data --write "$out/ram" >/dev/null || return 1
common="-I../../components/shell/include -I../../components/inbox/include -I../../components/ui/include -I../../sdk/include -I../../components/board/include -I../../components/system/include -I$out -I$out/qr -I$out/ram -Os -Wall -Wextra -Werror -I$gfx/include -ffunction-sections -fdata-sections"
# Host and board use the release shell and the same generated strings.
# The names keep their functions apart from those of boot/resident.list.
shell_objects() (
    dir="$out/shell/$1"
    shift
    mkdir -p "$dir"
    extra="$gfx/src/dim.c $gfx/src/transpose.c"
    if [ "$1" = "$cc" ]; then
        extra="$gfx/src/dim_s3.S $gfx/src/transpose_s3.S"
    fi
    for src in ../../components/shell/src/*.c "$out/shell/text.c" ../../components/ui/src/*.c \
               "$gfx"/src/backdrop.c "$gfx"/src/stream.c "$gfx"/src/palette.c \
               "$gfx"/src/white.c "$gfx"/assets/font_clock_62.c "$gfx"/assets/font_words_29.c $extra; do
        case "$src" in
            */tiles.c) continue ;; # also used by the small desktop
            */ui/src/*) name=ui ;;
            */gfx/*) name=gfx ;;
            *) name=shell ;;
        esac
        # For ramcheck, as shot.c below: a long list of rows or keys is one switch.
        cases=
        case "$src" in */shell/src/settings.c|*/shell/src/editors.c) cases="-fno-jump-tables" ;; esac
        "$@" $cases -I"$out/shell" $common -Dtext_codes=s3_shell_codes -Dtext_in=s3_shell_text \
            -DSUMI_PORTABLE_WHITE -c "$src" -o "$dir/s3shell-$name-${src##*/}.o"
    done
    options=
    if [ "$1" = "$cc" ]; then options="-fno-schedule-insns"; fi
    for src in ../../components/audio/src/mp3*.c ../../components/player/src/machine.c \
               ../../components/player/src/tracks.c ../../components/player/src/resample.c; do
        "$@" $common -I../../components/audio/include -I../../components/player/include \
            -O2 $options -c "$src" -o "$dir/s3shell-audio-${src##*/}.o"
    done
)
calendar="civil.c notify.c ../../components/inbox/src/inbox.c home.c lock.c lock_view.c crash.c played.c guest/choose.c ../../components/system/src/city_api.c"
files="-I../../components/portal/include -I../../components/portal/src ../../components/portal/src/path.c
       card/sd.c card/fat.c card/blocks.c card/names.c card/volume.c card/directory.c card/files.c"
player="playback.c pcm.c notes.c -I../../components/audio/include -I../../components/player/include"
offline="voice.c transfer.c ../../components/player/src/mix.c"
test_files="-DS3_FILE_TEST tests/card_model.c tests/files_disk.c tests/vault_random.c tests/usb_model.c"
vault="vault.c vault_gcm.c crypto/ghash.c"
hid="usb/hid.c usb/otg.c usb/turn.c"
portal="../../components/portal/src"
network="usb/ncm.c usb/msc.c drive.c net/portal.c net/link.c net/http.c net/networks.c net/shop.c $out/portal_web.c ip/core.c ip/tcp.c net/watch.c $portal/screen.c mirror.c
         $portal/auth.c $portal/request.c $portal/name.c $portal/json.c $portal/mdns.c $portal/store.c"
awake=../../components/system/src/awake.c
keymap=../../components/system/src/keymap.c
desktop="desktop.c tour.c launcher.c tools.c store.c preferences.c app_host.c app_string.c ../../components/ui/src/tiles.c
        $gfx/src/surface.c $gfx/src/shape.c $gfx/src/text.c $gfx/src/color.c
        $gfx/src/path.c $gfx/assets/latin.c $gfx/assets/icons.c
        $gfx/assets/font_inter_12_600.c $gfx/assets/font_inter_15_600.c $gfx/assets/font_clock_44.c"
package_fonts="../../components/system/src/fonts.c $gfx/assets/font_inter_12_500.c
         $gfx/assets/font_inter_14_500.c $gfx/assets/font_inter_14_600.c
         $gfx/assets/font_inter_15_500.c $gfx/assets/font_inter_17_600.c
         $gfx/assets/font_inter_19_700.c $gfx/assets/font_mono_13.c"
qr_sources="../../apps/qr/app.c ../../apps/qr/qr.c $out/qr/text.c"
# What gfx_stream takes, which the shell's objects have already. The C files
# are empty for the chip, which takes the assembly instead.
stream="$gfx/src/stream.c $gfx/src/backdrop.c $gfx/src/white.c $gfx/src/dim.c $gfx/src/transpose.c"
stream_s3="$gfx/src/white_s3.S $gfx/src/dim_s3.S $gfx/src/transpose_s3.S"
# Every image but the rescue sends its pictures in strips, see show.h.
strips="show.c display.c ../../components/board/src/sweep.c"
render="$desktop $out/labels.c $qr_sources $stream"
numbers="$gfx/src/number.c $gfx/assets/digits.c"
board=../../components/board/src
drivers="runtime.c clock.c flash_speed.c scheduler.c idle.S bus.c panel.c $awake -I$board -I../../components/system/src
         $board/bmi270.c $board/bmi270_config.c"
# core1.c stands where its two bytes take what was filler behind notes.c, as
# small-state is full.
mapped_sources="$calendar $files $player core1.c $desktop ir.c $numbers $package_fonts $vault vault_engine.c $hid svc/offline.c -I../../sdk
                boot/catalog/map.c boot/catalog/xip.c boot/catalog/absent.c boot/loader/sha256.c
                card/apps.c card/permit.c card/install.c boot/catalog/gate.c ../../components/system/src/library.c
                openwith.c ../../components/system/src/opener.c
                ../../components/system/src/catalog.c flash.c format.c decimal.c layout.c badge.c banner.c
                shot.c -I../../components/shot/include ../../components/shot/src/png.c sideload.c transfer_apps.c"
# Another firmware in flash. Its partition table takes svc/md5.c, which the
# services bring along.
mapped_sources="$mapped_sources guest/system.c guest/install.c guest/file.c guest/image.c guest/record.c guest/move.c guest/window.c"
# A detached checkout, including a release tag, always defaults to the
# public Store. Allow building either channel explicitly from a source archive.
if [ -z "${S3_STORE_CHANNEL:-}" ]; then
    case "$(git symbolic-ref --quiet --short HEAD 2>/dev/null || true)" in
        dev) S3_STORE_CHANNEL=dev ;;
        *) S3_STORE_CHANNEL=release ;;
    esac
fi
case "$S3_STORE_CHANNEL" in
    dev) store_flag=-DS3_STORE_DEV ;;
    release) store_flag= ;;
    *) echo "S3_STORE_CHANNEL must be dev or release" >&2; exit 1 ;;
esac
export S3_STORE_CHANNEL
# How fast the system may read its flash, to compare the three on a device: 0 as
# the loader leaves it, 1 DIO at 80 MHz, 2 QIO at 80 MHz where the chip has it on
# and its check passes. The product is built without this (flash_speed.h).
case ${S3_FLASH_SPEED:-2} in
    0|1|2) speed_flag=${S3_FLASH_SPEED:+-DS3_FLASH_SPEED=$S3_FLASH_SPEED} ;;
    *) echo "S3_FLASH_SPEED is 0, 1 or 2, not \"$S3_FLASH_SPEED\"" >&2; exit 1 ;;
esac
interactive="$store_flag $speed_flag -DDEMO=1 -DS3_FLASH_STORE -DS3_BOOT_APPS -DS3_CARD -DS3_GUARD
             -Wl,--wrap=blocks_read,--wrap=blocks_write,--wrap=blocks_write_run -DS3_VENDOR_ON=$vendor_on"
shared="$out/interactive"

# Compile the exact same interactive code once for the board and all
# scripted sessions. The ADC, DMA, update keys and input sources stay
# separate. Always regenerate the list so a removed file cannot be linked.
interactive_objects() (
    mkdir -p "$shared"
    "$python" -B boot/catalog/bind.py "$out/boot/apps" > "$shared/app_bind.h"
    "$python" -B ../../tools/apps/openers.py "$shared/openers.h"
    flags="$common $freestanding -I. $interactive -DS3_MAPPED -DS3_COLD_BOOT -I$shared"
    sources=
    for arg in $drivers $strips guard.c rtc.c speaker.c $offline transfer_usb.c vault_random.c radio/phy/analog.c -I../../components/update/include \
               card/read.c update/p256.c update/ota.c ../../components/update/src/update.c \
               ../../components/update/src/json.c update/official.c guest/page.c $mapped_sources $network \
               card/format.c card/storage.c; do
        case "$arg" in
            -I*) flags="$flags $arg" ;;
            *.c|*.S) sources="$sources $arg" ;;
            *) echo "Unexpected board source: $arg" >&2; exit 1 ;;
        esac
    done
    n=0
    for src in $sources; do
        n=$((n + 1))
        obj="$shared/$n-${src##*/}.o"
        extra=
        case "$src" in
            net/*|ip/*|usb/ncm.c|usb/msc.c|drive.c|"$portal"/*|"$out"/portal_web.c)
                obj="$shared/s3shell-net-$n-${src##*/}.o"
                extra=-Dsnprintf=s3_snprintf ;;
            # The library of apps on the card and the list of official
            # apps. Their writes go through flash.c.
            card/apps.c|card/permit.c|card/format.c|card/storage.c|boot/catalog/gate.c|*/library.c|*/opener.c|*/catalog.c|update/official.c)
                obj="$shared/s3shell-lib-$n-${src##*/}.o" ;;
            card/install.c)
                obj="$shared/s3shell-lib-$n-${src##*/}.o"
                extra=-Dsnprintf=s3_snprintf ;;
            # No filler in this code: ramcheck.py reads its listing, and objdump
            # takes filler for instructions. The assembler aligns with it, and
            # the linker leaves some where it shortens a long call. All calls
            # here stay in the file.
            clock.c) extra="-mno-longcalls -Wa,--no-target-align" ;;
            # Keep all branches of the screenshot state machine visible to
            # ramcheck. An indirect jump hides instruction boundaries in the
            # cases, where part of a shift can look like a cache-off load.
            shot.c) extra="-fno-jump-tables" ;;
        esac
        "$cc" $flags $extra -c "$src" -o "$obj"
        printf '%s\n' "$obj"
    done > "$shared/objects"
)

program() {
    base=$1
    shift
    layout=
    image_mode=
    # Only an image with a mapped part shows the texts of the card.
    compact="-I$out/compact"
    resident=
    listed=boot/resident.list
    driver=
    if [ "$1" = --cold ]; then
        shift
        layout="-DS3_COLD_BOOT -Wl,--defsym=cold_boot=1"
        image_mode=--cold
        if [ "$1" = --mapped ]; then
            shift
            compact=
            # What stays in internal RAM is claimed first, the rest goes to flash.
            resident="$base.resident.ld"
            if [ -n "${ram_dir:-}" ] && [ "$vendor_on" = 1 ]; then
                # Its part first: @sram0 stands in the system's.
                listed="$base.resident.list"
                cat vendor/ram.list boot/resident.list >"$listed"
                driver="-T vendor/system.ld"
            fi
            if [ "$send_on" = 0 ]; then
                grep -v '^send' "$listed" >"$base.waits.list"
                listed="$base.waits.list"
            fi
            # A planned image has SRAM0 too, and says where its bytes are.
            "$python" -B boot/resident.py "$listed" ${ram_dir:+--sram0} >"$resident"
            layout="$layout -DS3_MAPPED -T $resident $driver -T boot/mapped.ld ${ram_dir:+-T boot/sram0.ld}"
        fi
    fi
    # A planned image (cold_boot) takes its own plan's header and places.
    plan_header=
    plan_places=
    if [ -n "${ram_dir:-}" ]; then
        plan_header="-I$ram_dir"
        # The window of the resident code and the address of the data come
        # from the plan too.
        plan_places="-T $ram_dir/ram_plan.ld @$ram_dir/ram_link.opts"
    fi
    $cc $compact $plan_header $common $freestanding -I. -T memory.ld $layout $plan_places -T ram.ld \
        -Wl,--gc-sections,-Map="$base.map" start.S "$@" -lgcc -o "$base.elf"
    xtensa-esp32s3-elf-size "$base.elf"
    if [ -n "${driver:-}" ]; then
        "$python" -B tests/vendor_quiet.py --system "$base.elf" "$base.map"
    else
        "$python" -B tests/rom_radio.py "$base.elf"
    fi
    if [ -n "${ram_dir:-}" ]; then
        # buffers.json still says what was linked, and the cache change can
        # run with the caches off.
        "$python" -B ../../tools/ram/plan.py $ram_data $ram_room --map "$base.map" --strict >"$base.ram.txt" ||
            { cat "$base.ram.txt" >&2; exit 1; }
        # Every planned image links all that the board has, so all of the
        # list has to be there.
        "$python" -B boot/resident.py "$listed" --sram0 --map "$base.map"
        "$python" -B ramcheck.py "$base.elf"
    elif [ "$image_mode" = --cold ] && [ -n "${resident:-}" ]; then
        "$python" -B ramcheck.py --no-plan "$base.elf"
    fi
    "$python" -B image.py $image_mode "$base.elf" "$base.bin"
}

# The rescue always uses the built-in apps and RAM-only storage. Compile
# it once so the diagnostic and the interactive builds test the same bytes.
rescue_boot() {
    mkdir -p "$out/rescue"
    program "$out/rescue/rescue" --cold -DDEMO=1 -DS3_RECOVERY boot/rescue.c keys.c $keymap $drivers \
        memory.c "$gfx/src/fill_s3.S" $render $stream_s3
}

# The model panel behind the previews, tests/show_panel.c: its objects in $1,
# compiled with the other arguments.
panel_objects() {
    panel_dir="$1"
    shift
    mkdir -p "$panel_dir"
    for src in $strips panel.c tests/show_panel.c; do
        cc "$@" $common -I../../sdk -I../../components/board/src -DHOST -DS3_DISPLAY_TEST -DS3_PANEL_TEST \
            -DS3_COLD_BOOT -c "$src" -o "$panel_dir/${src##*/}.o"
    done
}

# The plan of a planned image, in a folder of its own, for program(). ram_plan
# says which: 0 for the product's, else the room for a session's test data.
ram_places() {
    ram_dir="$1/ram"
    ram_room=
    if [ "$ram_plan" != 0 ]; then ram_room="--room $ram_plan"; fi
    "$python" -B ../../tools/ram/plan.py $ram_data $ram_room --write "$ram_dir"
}

# The interactive board and the diagnostic primary use the same boot path.
# In package mode neither includes a built-in copy of QR or its translations.
cold_boot() {
    dir=$1
    mode=$2
    shift 2
    mkdir -p "$dir"
    mapped=
    ram_dir=
    if [ "$mode" = --interactive ]; then
        mapped=--mapped
        # ram_plan is set for an image that links all the service objects: the
        # product with 0, an emulator session with room for its test data.
        if [ -n "${ram_plan:-}" ]; then
            ram_places "$dir"
            sh guest/build.sh "$dir"
            set -- "$@" -DS3_RAM_PLAN ram_start.c ram_table.c guest/enter.c guest/next.c guest/jump.S -Wa,-I"$dir"
        else
            # The guest's file reader needs MD5, which is otherwise a service.
            set -- "$@" svc/md5.c ram_portal.c -Wl,--defsym=portal_room=0x4000 # memory.ld
        fi
        set -- "$@" "@${board_objects:-$shared/objects}" "${board_shell:-$out/shell/board}"/s3shell-*.o -lm
    elif [ "$mode" = --apps ]; then
        mapped=--mapped
        "$python" -B boot/catalog/bind.py "$out/boot/apps" > "$dir/app_bind.h"
        set -- "$@" "$out"/shell/board/s3shell-*.o $mapped_sources -DS3_BOOT_APPS -DS3_IR_MODEL -I"$dir" \
            -I../../components/update/include -lm
    else
        set -- "$@" $render $stream_s3
    fi
    program "$dir/primary" --cold $mapped -T boot/rom.ld -I../../components/system/src \
        effects.c memory.c "$gfx/src/fill_s3.S" "$@"
    ram_dir=
    cp "$out/rescue/rescue.bin" "$dir/rescue.bin"
    if [ "$mode" = --interactive ]; then
        sh boot/loader/build.sh "$dir/primary.bin" "$dir/rescue.bin" "$dir" --ota
    else
        sh boot/loader/build.sh "$dir/primary.bin" "$dir/rescue.bin" "$dir"
    fi
}

# The persistent QEMU session supplies its own inputs.
board_boot() (
    folder=$1
    kind=$2
    shift 2
    if [ "$kind" = --apps ]; then
        if [ "$1" = --virtual-files ]; then
            shift
            set -- "$@" tests/card_model.c tests/files_disk.c
        elif [ "$1" = --virtual-card ]; then
            shift
            set -- "$@" tests/card_model.c tests/card_disk.c
        else
            set -- "$@" card/spi.c
        fi
        if [ "${1:-}" = --virtual-usb ]; then
            shift
            set -- "$@" tests/usb_model.c
        else
            set -- "$@" usb/mmio.c
        fi
        cold_boot "$folder" --interactive $interactive -I$board -I../../sdk \
            -I../../components/update/include -I../../components/portal/include \
            -I../../components/audio/include -I../../components/player/include \
            battery.c i2s.c update/verify.c update/auth.c "$@"
    else
        cold_boot "$folder" "$kind" -DDEMO=1 -DS3_FLASH_STORE $drivers $strips flash.c battery.c radio/phy/analog.c i2s.c speaker.c "$@"
    fi
)

# The product's switch for Wi-Fi, 0 or 1: wifi/on.h says what it turns on.
wifi_on=${S3_WIFI_ON:-$(sed -n 's/^#define S3_WIFI_ON //p' wifi/on.h)}
case $wifi_on in
    0|1) ;;
    *) echo "S3_WIFI_ON is 0 or 1, not \"$wifi_on\"" >&2; exit 1 ;;
esac

# The product's switch for Bluetooth, likewise: ble/on.h. Without it nothing
# below is any different: no flag, no file. The closed controller brings its own
# radio and takes the rest, and what holds our radio's interrupt stays out.
ble_on=${S3_BLE_ON:-$(sed -n 's/^#define S3_BLE_ON //p' ble/on.h)}
ble_flags=
ble_files=
ble_again=
case $ble_on in
    0) ;;
    1)
        # They share the PHY's transmit set-up, which comes with Wi-Fi's switch.
        if [ "$wifi_on" != 1 ]; then echo "S3_BLE_ON needs S3_WIFI_ON as well" >&2; exit 1; fi
        ble_flags="-DS3_BLE_ON=1 -include ble/on.h"
        ble_files="ble/peripheral.c ble/ll.c ble/channel.c ble/ccm.c ble/host.c ble/l2cap.c ble/att.c ble/gatt.c
                   ble/smp.c ble/crypto.c ble/p256.c ble/native.c ble/interrupt.c ble/board.c ble/txdata.c ble/txpath.c
                   ble/system.c ble/words.c"
        # Of the interactive objects, those that differ with Bluetooth.
        ble_again="idle.S flash.c boot/catalog/xip.c usb/hid.c" ;;
    *) echo "S3_BLE_ON is 0 or 1, not \"$ble_on\"" >&2; exit 1 ;;
esac
if [ "$vendor_ble" = 1 ]; then
    ble_flags="-DS3_VENDOR_BLE=1 -include ble/on.h"
    ble_files="ble/host.c ble/l2cap.c ble/att.c ble/gatt.c ble/smp.c ble/crypto.c ble/p256.c ble/native.c
               ble/system.c ble/words.c"
    ble_again="boot/catalog/xip.c usb/hid.c"
fi

# The interactive files that ask for S3_SERVICES or for a part of Wi-Fi. The shared
# objects know neither, so the services build these again. A file that is missing here
# would be linked without its half: tests/wifi_quiet.py looks for one.
served="runtime.c app_host.c home.c sideload.c lock_view.c net/networks.c net/portal.c net/link.c"

# The service layer (S3_SERVICES) for the interactive board: the shared
# interactive objects with those of $served rebuilt (the hook, the
# page lent to the service room and the app's jobs ended at exit) and
# offline.c replaced by the services, listed in $dir/objects: the job
# layer, Weather, News, Nami, Mail, FTP, SSH and Chat with the network under
# them. The packaged board links them. Without S3_WIFI_ON the Cardputer has
# no link with a default route, so every service reports offline.
services_objects() (
    dir=$1
    mkdir -p "$dir/obj"
    rm -f "$dir"/obj/*
    flags="$common $freestanding -I. $interactive -DS3_MAPPED -DS3_COLD_BOOT -I$shared -I$board
           -I../../components/system/src -I../../sdk -I../../components/update/include
           -I../../components/portal/include -I../../components/portal/src -I../../components/audio/include
           -I../../components/player/include -I../../components/radio/include -Isvc/compat -Itls
           -DS3_SERVICES -DS3_SEND=$send_on -Dsnprintf=s3_snprintf -Dstrtod=s3_strtod
           -DS3_WIFI -DWIFI_SCAN_MAX=4 -DS3_WIFI_ON=$wifi_on -include vendor/on.h -include wifi/on.h $ble_flags"
    "$python" -B tls/roots.py tls/roots/names.txt tls/roots/mozilla.crt "$dir/roots.c"
    "$python" -B ../../tools/apps/accounts.py "$dir/account_fields.h"
    "$python" -B svc/summaries.py "$dir/store_summaries.h"
    "$python" -B ../../tools/apps/cover.py --store "$dir/store_covers.h"
    if [ "$send_on" = 1 ]; then # For internal RAM, so not a name of the shell's.
        "$cc" $flags -c send.c -o "$dir/obj/send.o"
        "$cc" $flags -c send_s3.S -o "$dir/obj/send_s3.S.o"
    fi
    again="$served"
    # The fault handler silences the radio first, which only these flags tell it.
    if [ "$wifi_on$vendor_on$send_on" != 000 ]; then again="$again guard.c"; fi
    replaced="-e -offline\\.c\\.o\$"
    for file in $again; do
        name=${file##*/}
        # What boot/resident.list keeps in RAM is never from net/, see resident.py.
        case $file in net/*) obj=s3shell-net-$name.o ;; *) obj=${name%.c}.o ;; esac
        "$cc" $flags -c "$file" -o "$dir/obj/$obj"
        replaced="$replaced -e -${name%.c}\\.c\\.o\$"
    done
    n=0
    # ip/core.c, ip/tcp.c, json.c, the store, civil time and the number
    # formats are already in the interactive objects. arena.c is here as it
    # asks these services to let go.
    system=../../components/system/src
    for file in svc/board.c svc/net.c svc/stack.c svc/system.c svc/room.c svc/conn.c svc/http.c svc/rules.c \
                svc/download.c svc/trust.c svc/tasks.c fiber.c fiber_s3.S ip/dhcp.c ip/dns.c ip/sntp.c \
                tls/client.c tls/aead.c tls/cert.c tls/curve.c tls/hash.c tls/rsa.c \
                crypto/aes_soft.c crypto/bn.c crypto/bn_soft.c crypto/ec.c crypto/gcm.c \
                crypto/sha512.c crypto/sha512_soft.c "$dir/roots.c" \
                "$system/weather.c" "$system/forecast.c" svc/glue.c svc/chat.c svc/md5.c \
                "$system/chat_wire.c" "$system/album_jpeg.c" svc/play.c svc/player.c svc/album_fetch.c consent.c \
                "$system/album.c" ../../components/player/src/http.c ../../components/player/src/icy.c \
                ../../components/player/src/playlist.c ../../components/player/src/ring.c \
                ../../components/player/src/url.c ssh/ssh.c ssh/packet.c ssh/ed25519.c ssh/key.c ssh/keyfile.c arena.c; do
        n=$((n + 1))
        "$cc" $flags -c "$file" -o "$dir/obj/s3shell-svc-$n-${file##*/}.o"
    done
    # The release direct files unchanged, their heap on leases (svc/glue.c),
    # with the job layer, the private account files and FTP's card files.
    for file in "$system/direct/direct.c" "$system/direct/feeds.c" "$system/direct/api.c" \
                "$system/direct/mail.c" "$system/direct/ftp.c" svc/network.c svc/jobs.c \
                svc/app_http.c svc/toolkit.c svc/access.c svc/accounts.c svc/settings.c svc/card.c svc/music.c svc/ssh.c \
                svc/app_store.c svc/covers.c account.c; do
        n=$((n + 1))
        heap="-Dcalloc=svc_direct_calloc -Dmalloc=svc_direct_malloc -Dfree=svc_direct_free"
        case $file in *mail.c) heap="-Dmalloc=svc_lent_malloc -Dfree=svc_lent_free" ;; svc/*) heap= ;; esac
        "$cc" $flags -I$system/direct -I"$dir" -Dvsnprintf=s3_vsnprintf -Dstrtol=s3_strtol $heap \
            -c "$file" -o "$dir/obj/s3shell-svc-$n-${file##*/}.o"
    done
    # The VPN: the release os_vpn_* calls, profile parsers and route checks
    # unchanged, on svc/vpn.c and the WireGuard client. Nothing pinned calls
    # them; the services table gives them to an app from the card.
    for file in svc/vpn.c wg/wg.c wg/blake2s.c "$system/vpn.c" ../../components/vpn/wg_profile.c \
                ../../components/vpn/wg_transport.c ../../components/vpn/openvpn.c; do
        n=$((n + 1))
        "$cc" $flags -I../../components/vpn -I../../components/vpn/include \
            -c "$file" -o "$dir/obj/s3shell-svc-$n-${file##*/}.o"
    done
    # Wi-Fi: the manager and what it needs, the receive driver, the PHY and
    # their owner. analog.c is in the interactive objects. What sends comes
    # with the switch only, and compiles to nothing without it.
    sends=
    if [ "$wifi_on" = 1 ]; then sends="wifi/mac_tx.c radio/phy/txpower.c radio/phy/txdata.c"; fi
    radio="wifi/system.c wifi/manager.c wifi/station.c wifi/frame.c wifi/crypto.c wifi/ccmp.c wifi/eapol.c
           wifi/sae.c wifi/wpa3.c wifi/radio.c wifi/mac.c radio/owner.c radio/phy/phy.c radio/phy/rxcal.c
           radio/phy/measured.c radio/phy/ladder.c crypto/ec_map.c $sends $ble_files"
    # The closed driver has the station, the MAC and the PHY in it.
    if [ "$vendor_on" = 1 ]; then
        radio="wifi/system.c wifi/manager.c wifi/frame.c wifi/crypto.c wifi/wpa3.c radio/owner.c $ble_files"
    fi
    for file in $radio; do
        n=$((n + 1))
        "$cc" $flags -c "$file" -o "$dir/obj/s3shell-svc-$n-${file##*/}.o"
    done
    grep -v $replaced "$shared/objects" > "$dir/objects"
    for file in $ble_again; do
        "$cc" $flags -c "$file" -o "$dir/obj/0-${file##*/}.o"
        grep -v -e "-${file##*/}\.o\$" "$dir/objects" > "$dir/others"
        mv "$dir/others" "$dir/objects"
    done
    ls "$dir"/obj/*.o >> "$dir/objects"
    if [ "$vendor_on" = 1 ]; then
        bluetooth=
        if [ "$vendor_ble" = 1 ]; then
            bluetooth="vendor/ble_osi.c vendor/ble_parts.c vendor/bluetooth.c vendor/hci.c vendor/watch.c vendor/ble_radio.c"
        fi
        vendor_objects "$dir/vendor" 1 "$flags" vendor/kernel.c vendor/heap.c vendor/osi.c vendor/port_s3.c \
            vendor/port_s3.S vendor/across.c vendor/radio.c vendor/parts.c vendor/station.c vendor/network.c \
            vendor/ring.c vendor/data.c vendor/air.c vendor/log.c vendor/tell.c $bluetooth >> "$dir/objects"
        printf '%s\n' "$vendor_link" ${bluetooth:+"$vendor_link_ble"} >> "$dir/objects"
    fi
)

# The same board with every network call the pinned apps import linked
# in (Weather, the job layer behind News, Nami, Mail and FTP, Chat, and
# the stream player with album pictures for Radio), so the room, the TLS
# client and the roots are really referenced even without the app table.
# A link and size check, not packaged, with the product's RAM plan.
services_boot() (
    dir=$1
    services_objects "$dir"
    ram_plan=0
    ram_places "$dir"
    sh guest/build.sh "$dir"
    program "$dir/primary" --cold --mapped -T boot/rom.ld -I../../components/system/src \
        effects.c memory.c "$gfx/src/fill_s3.S" -DS3_RAM_PLAN ram_start.c ram_table.c \
        guest/enter.c guest/next.c guest/jump.S -Wa,-I"$dir" $interactive -I$board -I../../sdk \
        -I../../components/update/include -I../../components/portal/include \
        -I../../components/audio/include -I../../components/player/include \
        battery.c i2s.c update/verify.c update/auth.c keys.c $keymap card/spi.c usb/mmio.c \
        "@$dir/objects" "$out"/shell/board/s3shell-*.o -lm \
        -Wl,-u,os_weather_request,-u,os_weather_read,-u,os_request,-u,os_response,-u,os_cancel \
        -Wl,-u,os_chat_send,-u,os_chat_read,-u,os_chat_settings,-u,os_chat_select,-u,os_chat_cancel \
        -Wl,-u,svc_play_start,-u,os_play_album \
        -Wl,-u,os_vpn_start,-u,os_vpn_mode,-u,os_vpn_status,-u,os_vpn_disconnect,-u,os_vpn_connect,-u,os_vpn_forget
)
