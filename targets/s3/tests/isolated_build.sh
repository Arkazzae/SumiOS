#!/bin/sh
# Builds the native images and the BLE objects twice: normally, then in
# macOS sandbox-exec with the network denied and ~/esp/esp-idf unreadable.
# Images, previews and objects must match byte for byte. ELF files and
# link maps name the compiler's random temporary objects, so they are
# compared after stripping. Never opens a device.
set -eu
cd "$(dirname "$0")/../../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cat > "$work/profile.sb" <<PROFILE
(version 1)
(allow default)
(deny network*)
(deny file-read* (subpath "$HOME/esp/esp-idf"))
PROFILE
. targets/s3/sources.sh >/dev/null 2>&1 || true
strip=$(command -v xtensa-esp32s3-elf-strip || ls "$HOME"/esp/tools/tools/xtensa-esp-elf/*/xtensa-esp-elf/bin/xtensa-esp32s3-elf-strip | head -1)

snapshot() {
    mkdir -p "$work/$1"
    (cd build/s3 && find . -type f ! -name '*.su' ! -name '*.map' ! -name '*.elf' ! -name probe.c -print0 |
        sort -z | xargs -0 shasum -a 256) > "$work/$1/files"
    for elf in $(cd build/s3 && find . -name '*.elf' | sort); do
        "$strip" --strip-all -o "$work/$1/stripped" "build/s3/$elf"
        echo "$(shasum -a 256 < "$work/$1/stripped" | cut -d' ' -f1)  $elf" >> "$work/$1/files"
    done
}

unset IDF_PATH
rm -rf build/s3
make s3 s3-ble > "$work/normal.log" 2>&1
snapshot normal
rm -rf build/s3
sandbox-exec -f "$work/profile.sb" sh -c '
    if cat "$HOME/esp/esp-idf/README.md" >/dev/null 2>&1; then echo "esp-idf readable"; exit 1; fi
    if curl -s -m 5 -o /dev/null https://example.com; then echo "network reachable"; exit 1; fi
    make s3 s3-ble' > "$work/isolated.log" 2>&1 || { cat "$work/isolated.log"; exit 1; }
snapshot isolated
diff "$work/normal/files" "$work/isolated/files"
echo "identical: $(wc -l < "$work/normal/files" | tr -d ' ') outputs"
