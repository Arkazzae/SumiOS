# Shared by the temporary RAM launcher and emulator builds. Run from targets/s3.
gfx=../../components/gfx
out=../../build/s3
cc=xtensa-esp32s3-elf-gcc
common="-I../../sdk/include -I$out/qr -Os -Wall -Wextra -Werror -I$gfx/include -ffunction-sections -fdata-sections"
render="desktop.c launcher.c tools.c $out/labels.c app_qr.c app_string.c
        ../../apps/qr/app.c ../../apps/qr/qr.c $out/qr/text.c
        $gfx/src/surface.c $gfx/src/shape.c $gfx/src/text.c $gfx/src/color.c
        $gfx/src/path.c $gfx/assets/latin.c $gfx/assets/icons.c
        $gfx/assets/font_inter_12_600.c $gfx/assets/font_inter_15_600.c $gfx/assets/font_clock_44.c"
