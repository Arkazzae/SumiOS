#!/bin/sh
set -eu
cd "$(dirname "$0")"
. ./sources.sh
mkdir -p "$out"
python ../../tools/text/make.py ../../apps/qr/text "$out/qr"
cc $common labels.c "$gfx/assets/font_inter_17_600.c" "$gfx/assets/latin.c" -o "$out/labels"
"$out/labels" > "$out/labels.c"
cc $common -DHOST $render -o "$out/preview"
"$out/preview" > "$out/frames.rgb565"
python check.py
cc $common -I../../apps/qr -ffreestanding -fno-builtin app_test.c memory.c ${render#desktop.c } -o "$out/app_test"
"$out/app_test"
for mode in ram demo; do
    demo=0
    if [ "$mode" = demo ]; then demo=1; fi
    $cc $common -DDEMO="$demo" -ffreestanding -fno-tree-loop-distribute-patterns -mlongcalls \
        -mtext-section-literals -nostdlib -T ram.ld -Wl,--gc-sections,-Map="$out/$mode.map" \
        start.S runtime.c keys.c panel.c memory.c \
        $render "$gfx/src/fill_s3.S" -lgcc -o "$out/$mode.elf"
    xtensa-esp32s3-elf-size "$out/$mode.elf"
    xtensa-esp32s3-elf-nm -n "$out/$mode.elf" | grep -E ' (_start|bss_start|bss_end|stack_top)$'
    python -m esptool --chip esp32s3 elf2image -o "$out/$mode.bin" "$out/$mode.elf"
done
python -B tests/test_run.py
