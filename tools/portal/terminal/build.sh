#!/bin/sh
# Regenerate the browser copy only when the Terminal shell changes.
set -eu
cd "$(dirname "$0")/../../.."
dir=tools/portal/terminal
out=build/portal/terminal
mkdir -p "$out"
"${PYTHON:-python3}" tools/text/make.py apps/terminal/text "$out"
# Desktop keyboards have dedicated arrows. Only adapt the web help, before filtering in the shell.
sed -E 's#Fn\+(↑/↓|up/down|arr\./abajo|haut/bas|góra/dół|вверх/вниз)#↑/↓#g; s#Fn\+(←/→|left/right|izq\./der\.|gauche/droite|lewo/prawo|влево/вправо)#←/→#g; s#Fn\+(↑|up|arr\.|haut|góra|вверх)#↑#g' \
    "$out/text.c" > "$out/web-text.c"
ld=${WASM_LD:-$(command -v wasm-ld || true)}
if [ -z "$ld" ] && command -v rustc >/dev/null; then
    ld="$(rustc --print sysroot)/lib/rustlib/$(rustc -vV | sed -n 's/^host: //p')/bin/gcc-ld/wasm-ld"
fi
if [ ! -x "$ld" ]; then
    echo "Set WASM_LD to the path of wasm-ld." >&2
    exit 1
fi
"${CLANG:-clang}" --target=wasm32 -ffreestanding -nostdlib -Oz -std=c17 -Wall -Wextra -Werror \
    -I"$dir/include" -I"$out" -Iapps/terminal -Isdk/include -Icomponents/gfx/include \
    "$dir/portal.c" "$dir/libc.c" targets/s3/memory.c targets/s3/app_string.c \
    apps/terminal/parse.c apps/terminal/shell.c "$out/web-text.c" \
    -fuse-ld="$ld" -Wl,--no-entry,--strip-all,--allow-undefined -o "$out/terminal.wasm"
install -m 644 "$out/terminal.wasm" components/portal/web/terminal.wasm
