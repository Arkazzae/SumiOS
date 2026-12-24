# The closed driver's objects, for build.sh here and for the system with
# the switch on. Sourced from targets/s3 after sources.sh has set $cc.
vendor_from=../../build/vendor/espressif

# vendor_objects DIR JOIN FLAGS FILES...: compiles Espressif's own files and
# these of ours into DIR, and prints the objects. The names count: ram.list,
# system.ld and alone.ld go by them. JOIN 1 adds the supplicant.
vendor_objects() (
    dir=$1 join=$2 flags=$3
    shift 3
    mkdir -p "$dir"
    rm -f "$dir"/*.o
    # The check of our picture of their interface comes first.
    theirs="$freestanding -std=c17 -Os -Wall -Wno-enum-compare -ffunction-sections -fdata-sections -Ivendor/idf -I$vendor_from/include"
    "$cc" $theirs -Wextra -Werror -c vendor/abi_check.c -o "$dir/abi_check.o"
    "$cc" $theirs -c "$vendor_from/src/phy_init_data.c" -o "$dir/vendor-phy_init_data.o"
    "$cc" $theirs -c "$vendor_from/src/esp_wifi_regulatory.c" -o "$dir/vendor-regulatory.o"
    if [ "$join" = 1 ]; then
        flags="$flags -DS3_VENDOR_JOIN"
        # Theirs as they come: another dialect of C, and none of our warnings.
        # pmksa_cache.c counts on whole numbers that wrap.
        wpa="$freestanding -std=gnu17 -Os -ffunction-sections -fdata-sections -include supplicant_opt.h
             -Ivendor/wpa/port -Ivendor/idf"
        kept="include wpa wpa/port/include wpa/include wpa/src wpa/src/utils wpa/esp_supplicant/include wpa/esp_supplicant/src"
        for src in $(sed "s,^,$vendor_from/wpa/," vendor/wpa/sources.txt) vendor/wpa/loop.c; do
            "$cc" $wpa -w -fwrapv $(printf " -I$vendor_from/%s" $kept) -c "$src" -o "$dir/wpa-${src##*/}.o"
        done
        for src in ec crypto port hooks join; do
            "$cc" $wpa -Wall -Wextra -Werror $(printf " -isystem $vendor_from/%s" $kept) -c "vendor/wpa/$src.c" -o "$dir/wpa-ours-$src.o"
        done
    fi
    for src in "$@"; do
        "$cc" $flags -c "$src" -o "$dir/vendor-${src##*/}.o"
    done
    ls "$dir"/vendor-*.o "$dir"/wpa-*.o 2>/dev/null || :
)

# The ROM's names that the libraries use, and the libraries. radio.c wraps the
# one function that opens and closes the transmitter, ble_parts.c the messages.
vendor_link="-T $vendor_from/ld/esp32s3.rom.ld -T $vendor_from/ld/esp32s3.rom.api.ld -Wl,--wrap=force_txrx_off
 -L$vendor_from/lib -Wl,--start-group -lnet80211 -lpp -lcore -lphy -lgcc -Wl,--end-group"
# Bluetooth's behind them.
vendor_link_ble="-Wl,--wrap=ets_printf,--start-group -lbtdm_app_flash -lbtbb -lphy -lgcc -Wl,--end-group"
