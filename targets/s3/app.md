# QR codes in RAM

The launcher links [app_qr](../../apps/qr/app.c) and its
[encoder](../../apps/qr/qr.c) directly. The build generates the app's
text tables from its JSON files. The adapter checks the SumiOS API number
and available state before calling the original `os_app_t` callbacks.

The adapter reserves 8 KiB for the running app and 17 records of up to
571 bytes each for its sixteen slots and cursor or draft. Closing the app
saves its place in RAM. Relaunching restores it. A reset discards every
record. The diagnostics call `s3_qr_reset` before interactive use.

This adapter covers one app. The UI uses English and shares the launcher's
12 and 15 px Inter fonts. The screen clips to the visible 135 rows. Keep
the previous frame while the app is running because some keys redraw only
the edited field. The callbacks ignore timestamps and need no timer.
The keyboard sends press events and uses the app's typing flag to select
punctuation or arrows.

## Host regression

Run from the repository root in Bash or Zsh with a C compiler and Python 3.

```sh
out=$(mktemp -d)
python3 tools/text/make.py apps/qr/text "$out"
gfx=components/gfx
cc -Os -Wall -Wextra -Werror -ffreestanding -fno-builtin \
  -I"$gfx/include" -Isdk/include -Iapps/qr -I"$out" \
  targets/s3/app_test.c targets/s3/app_qr.c targets/s3/app_string.c \
  targets/s3/memory.c apps/qr/app.c apps/qr/qr.c "$out/text.c" \
  "$gfx"/src/{surface,shape,text,color,path}.c \
  "$gfx"/assets/{latin,font_inter_12_600,font_inter_15_600}.c -o "$out/check"
"$out/check"
```

The test resumes a draft, finishes typing SUMIOS, saves and reopens it,
then deletes it. It compares all 32,400 visible pixels in the enlarged
view against the same encoder's module grid. A second check reads the
first 46 bits directly from the pixels, removes mask 0 and checks the
alphanumeric payload. This is specific to the SUMIOS fixture and does
not validate error correction.

In a separate check, macOS Vision decoded SUMIOS from both unscaled host
previews (`editor.png` and `qr.png`) using `VNDetectBarcodesRequest`.
This verifies the rendered images, independent of the app's encoder.
