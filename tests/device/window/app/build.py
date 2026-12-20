"""Build either flash-window fixture using the same ROM gates as real packages."""
import argparse
from pathlib import Path
import subprocess
import sys

from check import ALLOWED, check
from xtensa_elf import Elf

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[3] / "tools/apps"))
import rom


def build(variant, base, cc):
    base.parent.mkdir(parents=True, exist_ok=True)
    elf, raw, binary = (base.with_suffix(ext) for ext in (".elf", ".raw", ".bin"))
    gates = {**rom.LIBC, **rom.LIBGCC}
    subprocess.run([
        cc, "-std=gnu17", "-Os", "-freorder-blocks", "-mno-target-align", "-g", "-mlongcalls",
        "-ffunction-sections", "-fdata-sections", "-fno-jump-tables", "-fno-tree-switch-conversion",
        "-fstrict-volatile-bitfields", "-fno-common", "-ffreestanding", "-nostdlib",
        "-Wall", "-Wextra", "-Werror", f"-DVARIANT='{variant}'", f"-I{HERE}",
        HERE / "app.c", HERE / "work.c", "-T", HERE / "app.ld",
        *(f"-Wl,--defsym={name}={gates[name]:#x}" for name in sorted(ALLOWED)),
        "-Wl,--emit-relocs", "-Wl,--gc-sections", f"-Wl,-Map={base}.map", "-o", elf,
    ], check=True)
    app = Elf(elf.read_bytes())
    code = app.contents(app.section(".text"))
    raw.write_bytes(code + bytes(-len(code) % 16) + app.contents(app.section(".rodata")) +
                    app.contents(app.section(".data")))
    check(elf, raw, binary)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=("A", "B"))
    parser.add_argument("base", type=Path)
    parser.add_argument("--cc", default="xtensa-esp32s3-elf-gcc")
    args = parser.parse_args()
    build(args.variant, args.base, args.cc)
