#!/usr/bin/env python3
"""Builds apps into packages, checks them and makes an image of the `apps` partition.

    python tools/apps/build.py                 every app in apps/
    python tools/apps/build.py <folder>...     only these
    python tools/apps/build.py --flash <port>  also writes the image to the device

Needs the ESP-IDF environment. Packages go to build/apps/<id>.app, the image to build/apps/apps.bin.
Writing the image replaces every app installed on the device, so it is never part of `idf.py flash`.

A folder holds the app's C files, app.json, maybe text/ with translations, and maybe a test.c,
which is not part of the app:
    {"id": "notes", "name": "Notes", "version": "1.0.0", "summary": "...", "icon": "notes.svg",
     "names": {"pl": "Notatki"}}
The icon is a file in the folder or in brand/icons. It and the names in other languages may be left
out, and so may "group", which is "games" for a game, and "cover", a PNG file in the folder of
240 x 135 pixels in at most 16 colours. sdk/package.h describes the package.
"""

import argparse
import importlib.util
import json
import os
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / "sdk"
OUT = ROOT / "build" / "apps"
CC = "xtensa-esp32s3-elf-gcc"
OBJCOPY = "xtensa-esp32s3-elf-objcopy"
OBJDUMP = "xtensa-esp32s3-elf-objdump"
PAGES_MAX = 4  # Pages one app may take, as in components/system/include/system/catalog.h.

# Functions of the ROM an app may call. They read and write only what they are given, which was
# checked in the disassembly of the ROM: itoa, strcasestr and the ctype functions read tables in
# the ROM, strdup allocates, strtol and atoi keep errno in the ROM's own data.
ROM_LIBC = """memset memcpy memmove memcmp bzero memccpy memchr strcpy strncpy strcmp strncmp
strlen strnlen strstr strcat strncat strchr strrchr strcspn strspn strlcat strlcpy strsep strtok_r
abs labs div ldiv qsort""".split()

HEADER = struct.Struct("<IHHIIHHIIII16s32s16sB3xII")
NAMED = struct.Struct("<IHHIIHHIIII16s32s16sB3xI")  # The header before covers, which is read too.
MAGIC, FORMAT = 0x50504143, 1
CRC_END = 16  # The CRC covers everything after its own field.
GROUPS = ["none", "games"]  # os_group_t
HEAD = 4096  # The header, the names and the icon lie in this much, which the shelf reads.

# _DEFAULT_SOURCE declares the functions of ROM_LIBC that are not in C17, such as strlcpy. The
# Makefile builds the tests with it too.
CFLAGS = ["-std=c17", "-D_DEFAULT_SOURCE", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
          "-mlongcalls", "-ffunction-sections", "-fdata-sections", "-fno-common",
          "--specs=picolibc.specs", f"-ffile-prefix-map={ROOT}=.", f"-I{SDK / 'include'}",
          f"-I{ROOT / 'components' / 'gfx' / 'include'}"]


class Refused(Exception):
    """A sentence that says why an app cannot be a package."""


def define(header, name):
    match = re.search(rf"#define {name}\s+(\w+)", header) or re.search(rf"\b{name} = (\w+)", header)
    return int(match.group(1), 0)


PACKAGE = (SDK / "package.h").read_text()
APP_H = (SDK / "include" / "sumios" / "app.h").read_text()
PAGE = define(PACKAGE, "OS_APP_PAGE")
CODE = define(PACKAGE, "OS_APP_CODE")
DATA = define(PACKAGE, "OS_APP_DATA")
TABLE_AT = define(PACKAGE, "OS_TABLE_AT")
API = define(APP_H, "SUMIOS_API")
MEMORY_MAX = int(re.search(r"OS_MEMORY_MAX = (\d+) \* 1024", APP_H).group(1)) * 1024
EXPORTS = re.findall(r"^EXPORT\((\w+)\)", (SDK / "exports.h").read_text(), re.M)


def tool(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def icon_bytes(path):
    paths = re.findall(r' d="([^"]*)"', path.read_text())
    return tool(ROOT / "tools" / "icons" / "pack.py").pack(paths[0])


def names_bytes(info):
    """The names in other languages as the package has them, after checking them."""
    names = info.get("names", {})
    drawable = tool(ROOT / "tools" / "text" / "make.py").drawable()
    for code, name in [("en", info["name"]), *names.items()]:
        if not re.fullmatch(r"[a-z]{2}", code):
            raise Refused(f"{code!r} is not a language code of two lower case letters")
        if not name or len(name.encode()) > 31:
            raise Refused(f"the name {name!r} has to have 1 to 31 bytes")
        missing = sorted({c for c in name if ord(c) not in drawable})
        if missing:
            raise Refused(f"the name {name!r} has characters the fonts do not have: "
                          f"{' '.join(missing)}")
    if not names:
        return b""
    return b"".join(f"{code}\0{name}\0".encode() for code, name in names.items()) + b"\0"


def run(args, what):
    done = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if done.returncode:
        raise Refused(explain(done.stdout) or f"{what} failed:\n{done.stdout}")
    return done.stdout


def explain(log):
    """The linker's complaints in the words of the interface."""
    missing = sorted(set(re.findall(r"undefined reference to `([^']+)'", log)))
    if missing:
        return (f"it uses {', '.join(missing)}, which apps do not have. docs/apps.md lists what "
                "they can use")
    for sentence in ("an app has no global variables, only constants",
                     "the app is larger than its pages"):
        if sentence in log:
            return sentence
    return None


def changing(objects):
    """Global variables in the compiled files, which the link would refuse less clearly."""
    from elftools.elf.elffile import ELFFile

    found = []
    for path in objects:
        with open(path, "rb") as f:
            elf = ELFFile(f)
            for symbol in elf.get_section_by_name(".symtab").iter_symbols():
                index = symbol["st_shndx"]
                if index == "SHN_COMMON":
                    found.append(symbol.name)
                elif (isinstance(index, int)
                      and symbol["st_info"]["type"] in ("STT_OBJECT", "STT_TLS")):
                    name = elf.get_section(index).name
                    if re.match(r"\.(data|bss|tdata|tbss)\b", name):
                        found.append(symbol.name)
    if found:
        raise Refused(f"{', '.join(sorted(found))} can change. An app keeps everything that "
                      "changes in its memory and has no global variables except constants")


def disassembly(elf_path, start):
    """(address, mnemonic, operands) of every instruction, which follow the literals."""
    text = run([OBJDUMP, "-d", "--no-show-raw-insn", "-j", ".text", f"--start-address={start:#x}",
                str(elf_path)], "objdump")
    return [(int(m[1], 16), m[2], m[3].strip())
            for m in re.finditer(r"^[ \t]*([0-9a-f]+):[ \t]+(\S+)[ \t]*(.*)$", text, re.M)]


def check_code(elf, code, image):
    """Calls are call8 or callx8, and every stub is the four instructions that rely on it. Returns
    the functions of the system the app uses."""
    symbols = {s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()}
    stubs = {symbols[name]: name for name in EXPORTS if name in symbols}
    at = {address: i for i, (address, op, args) in enumerate(code)}
    for address, op, args in code:
        if re.fullmatch(r"callx?(0|4|12)", op):
            raise Refused(f"{op} at {address:#x}: apps call with call8 only, so that the stubs "
                          "into the system can use a9")
        target = re.search(r"\b([0-9a-f]{8}) <", args)
        if target and int(target.group(1), 16) in stubs and op != "call8":
            raise Refused(f"{op} at {address:#x} goes to {stubs[int(target.group(1), 16)]} "
                          "without call8")
    for address, name in stubs.items():
        index = EXPORTS.index(name)
        want = [("l32r", r"a9, ([0-9a-f]{8})"), ("l32i(.n)?", r"a9, a9, (0)$"),
                ("l32i(.n)?", r"a9, a9, (\w+)$"), ("jx", r"a9$")]
        got = [(op, args) for _, op, args in code[at[address]:at[address] + 4]]
        if (len(got) < 4 or any(not re.fullmatch(w[0], g[0]) or not re.match(w[1], g[1])
                                for g, w in zip(got, want)) or
                int(re.match(want[2][1], got[2][1]).group(1), 0) != 4 + 4 * index):
            raise Refused(f"the stub of {name} is not what sdk/stubs.S makes: {got}")
        literal = int(re.match(want[0][1], got[0][1]).group(1), 16) - CODE
        if struct.unpack_from("<I", image, literal)[0] != TABLE_AT:
            raise Refused(f"the stub of {name} does not load the address of the table")
    return list(stubs.values())


def build(folder, out):
    # Imported here so that tools/apps/publish.py can read packages without ESP-IDF.
    from elftools.elf.elffile import ELFFile

    folder = Path(folder).resolve()
    info = json.loads((folder / "app.json").read_text())
    ident, name, version = info["id"], info["name"], info["version"]
    if not re.fullmatch(r"[a-z0-9-]{1,15}", ident):
        raise Refused("the id has 1 to 15 lower case letters, digits and -")
    if len(version.encode()) > 15:
        raise Refused("the version has at most 15 bytes")
    if info.get("group", "none") not in GROUPS:
        raise Refused(f"the group is one of {', '.join(GROUPS)}")
    group = GROUPS.index(info.get("group", "none"))
    names = names_bytes(info)
    icon = b""
    if info.get("icon"):
        own = folder / info["icon"]
        icon = icon_bytes(own if own.exists() else ROOT / "brand" / "icons" / info["icon"])
    cover = (HEADER.size + len(names) + len(icon) + 3) & ~3
    if cover > HEAD:
        raise Refused(f"the names and the icon take {cover - HEADER.size} bytes, the most is "
                      f"{HEAD - HEADER.size}")
    picture = b""
    if info.get("cover"):
        covers = tool(ROOT / "tools" / "apps" / "cover.py")
        try:
            picture = covers.blob((folder / info["cover"]).read_bytes())
        except (OSError, covers.Refused) as why:
            raise Refused(f"the cover {info['cover']} cannot be used: {why}")
    start = cover + len(picture)

    work = out / ident
    work.mkdir(parents=True, exist_ok=True)
    sources = sorted(p for p in folder.glob("*.c") if p.name != "test.c")
    if (folder / "text").is_dir():
        run([sys.executable, str(ROOT / "tools" / "text" / "make.py"), str(folder / "text"),
             str(work)], "tools/text/make.py")
        sources.append(work / "text.c")
    sources += [SDK / "libc.c", SDK / "stubs.S"]
    objects = []
    for source in sources:
        obj = work / (source.name + ".o")
        run([CC, *CFLAGS, f"-I{SDK}", f"-I{work}", "-c", str(source), "-o", str(obj)],
            f"compiling {source.name}")
        objects.append(obj)
    changing(objects[:-2])

    table = "app_" + ident.replace("-", "_")
    rom = Path(os.environ["IDF_PATH"]) / "components" / "esp_rom" / "esp32s3" / "ld"
    libc = (rom / "esp32s3.rom.libc.ld").read_text()
    addresses = dict(re.findall(r"^(\w+) = (0x[0-9a-f]+);", libc, re.M))
    elf_path = work / f"{ident}.elf"
    run([CC, "-nostdlib", "-nostartfiles", *map(str, objects), "-o", str(elf_path),
         f"-Wl,-T,{SDK / 'app.ld'}", f"-Wl,-T,{rom / 'esp32s3.rom.libgcc.ld'}",
         f"-Wl,--defsym=os_app_data={DATA:#x}", f"-Wl,--defsym=os_app_code={CODE:#x}",
         f"-Wl,--defsym=os_app_size={PAGES_MAX * PAGE:#x}", f"-Wl,--defsym=start={start:#x}",
         *(f"-Wl,--defsym={f}={addresses[f]}" for f in ROM_LIBC),
         "-Wl,--gc-sections", f"-Wl,-u,{table}", f"-Wl,-Map={work / 'map.txt'}"], "linking")

    with open(elf_path, "rb") as f:
        elf = ELFFile(f)
        placed = {s.name: s for s in elf.iter_sections() if s["sh_flags"] & 2 and s["sh_size"]}
        if set(placed) - {".rodata", ".text"}:
            raise Refused(f"sections {sorted(set(placed) - {'.rodata', '.text'})} have no place "
                          "in an app")
        if ".text" not in placed:
            raise Refused("there is no code")
        symbol = elf.get_section_by_name(".symtab").get_symbol_by_name(table)
        if not symbol:
            raise Refused(f"there is no `const os_app_t {table}`")
        app = symbol[0]["st_value"]
        text = placed[".text"]
        code, code_end = text["sh_addr"] - CODE, text["sh_addr"] + text["sh_size"] - CODE

        raw = work / f"{ident}.bin"
        run([OBJCOPY, "-O", "binary", str(elf_path), str(raw)], "objcopy")
        image = bytearray(HEADER.size) + names + icon
        image += bytes(cover - len(image)) + picture + raw.read_bytes()
        if len(image) != code_end:
            raise Refused(f"the image has {len(image)} bytes, but the code ends at {code_end}")
        first = elf.get_section_by_name(".symtab").get_symbol_by_name("instructions")[0]
        stubs = check_code(elf, disassembly(elf_path, first["st_value"]), image)

    if not start <= app - DATA <= len(image) - 24 or app - DATA >= code:
        raise Refused(f"{table} is not among the constants")
    api, memory, *functions = struct.unpack_from("<6I", image, app - DATA)
    if api != API:
        raise Refused(f"{table} says interface {api}, the SDK is {API}")
    if memory > MEMORY_MAX:
        raise Refused(f"it asks for {memory} bytes of memory, the most is {MEMORY_MAX}")
    if any(not CODE + code <= f < CODE + code_end for f in functions):
        raise Refused(f"{table} has a function outside the code")
    # The system never copies such a package from the card, see components/system/src/library.c.
    if any(image[at:at + 4] == struct.pack("<I", MAGIC) for at in range(PAGE, len(image), PAGE)):
        raise Refused("a later page of it starts like a package")

    needs = max((EXPORTS.index(s) + 1 for s in stubs), default=0)
    head = HEADER.pack(MAGIC, FORMAT, HEADER.size, len(image), 0, API, needs, app,
                       HEADER.size + len(names) if icon else 0, code, code_end, ident.encode(),
                       name.encode(), version.encode(), group, HEADER.size if names else 0,
                       cover if picture else 0)
    image[:HEADER.size] = head
    struct.pack_into("<I", image, 12, zlib.crc32(image[CRC_END:]))
    (out / f"{ident}.app").write_bytes(image)
    return {"id": ident, "version": version, "size": len(image), "icon": len(icon),
            "cover": len(picture),
            "constants": code - start, "code": code_end - code, "needs": needs, "memory": memory}


def partition(root=ROOT):
    """Offset and size of `apps` in partitions.csv."""
    for line in (root / "partitions.csv").read_text().splitlines():
        cells = [c.strip() for c in line.split(",")]
        if cells[0] == "apps":
            return int(cells[3], 0), int(cells[4], 0)
    raise SystemExit("partitions.csv has no `apps`")


def image(packages, size):
    """Every app at the start of a page, the rest erased. The last page is the shelf of the apps on
    the card, which the device makes."""
    data = bytearray()
    for package in packages:
        data += package + b"\xff" * (-len(package) % PAGE)
    if len(data) > size - PAGE:
        raise SystemExit(f"the apps need {len(data) // PAGE} pages, "
                         f"the partition has {size // PAGE - 1} for them")
    return bytes(data + b"\xff" * (size - len(data)))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("folders", nargs="*", type=Path)
    parser.add_argument("--out", type=Path, default=OUT)
    parser.add_argument("--flash", metavar="PORT")
    args = parser.parse_args()
    folders = args.folders or sorted(p.parent for p in (ROOT / "apps").glob("*/app.json"))
    args.out.mkdir(parents=True, exist_ok=True)

    rows, failed = [], 0
    for folder in folders:
        try:
            rows.append(build(folder, args.out))
        except Refused as why:
            print(f"{folder.name}: {why}", file=sys.stderr)
            failed += 1
    print(f"{'app':<12}{'version':>9}{'bytes':>8}{'pages':>7}{'code':>8}{'constants':>11}"
          f"{'icon':>6}{'cover':>7}{'memory':>8}{'needs':>7}")
    for r in rows:
        print(f"{r['id']:<12}{r['version']:>9}{r['size']:>8}{-(-r['size'] // PAGE):>7}"
              f"{r['code']:>8}{r['constants']:>11}{r['icon']:>6}{r['cover']:>7}{r['memory']:>8}{r['needs']:>7}")
    if failed:
        sys.exit(1)

    offset, size = partition()
    packages = [(args.out / f"{r['id']}.app").read_bytes() for r in rows]
    (args.out / "apps.bin").write_bytes(image(packages, size))
    if args.flash:
        subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", args.flash,
                        "write-flash", hex(offset), str(args.out / "apps.bin")],
                       check=True, stdout=subprocess.DEVNULL)
        print(f"written to the apps partition at {offset:#x}")


if __name__ == "__main__":
    main()
