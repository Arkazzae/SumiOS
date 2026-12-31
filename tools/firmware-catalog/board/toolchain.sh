# Sourced in targets/s3. Build only a RAM program. Never source the complete
# product pipeline here: that also writes the shared product RAM plan.
gfx=../../components/gfx
keymap=../../components/system/src/keymap.c
program() {
    base=$1
    shift
    xtensa-esp32s3-elf-gcc -I../../components/shell/include -I../../components/inbox/include \
        -I../../components/ui/include -I../../sdk/include -I../../components/board/include \
        -I../../components/system/include -I"$gfx"/include -Os -Wall -Wextra -Werror \
        -ffunction-sections -fdata-sections -ffreestanding -fno-tree-loop-distribute-patterns \
        -mlongcalls -mtext-section-literals -nostdlib -I. -T memory.ld -T ram.ld \
        -Wl,--gc-sections,-Map="$base.map" start.S "$@" -lgcc -o "$base.elf"
    xtensa-esp32s3-elf-size "$base.elf"
    python3 -B tests/rom_radio.py "$base.elf"
    python3 -B image.py "$base.elf" "$base.bin"
}
