#!/usr/bin/env python3
"""Builds apps into packages, checks them and makes an image of the `apps` partition.

    python tools/apps/build.py                 every app in apps/
    python tools/apps/build.py <folder>...     only these
    python tools/apps/build.py --flash <port>  also writes the image to the device

Needs Xtensa ESP GCC, objdump and Python 3. Packages go to build/apps/<id>.app, the image
to build/apps/apps.bin. By default the image contains only the packages in apps/preinstalled.txt.
With explicit folders the image contains exactly those apps. Writing it over USB replaces every
installed app.

A folder holds the app's C files, app.json, maybe text/ with translations, and maybe a test.c,
which is not part of the app:
    {"id": "notes", "name": "Notes", "version": "1.0.0", "summary": "...", "icon": "notes.svg",
     "names": {"pl": "Notatki"}}
The icon is a file in the folder or in brand/icons. It and the names in other languages may be left
out, and so may "group", which is "games" or "emulators", and "cover", a PNG file in the folder of
240 x 135 pixels in at most 16 colours. "author" says who made an app that is not one of the
project's own, for the store. "network" says which hosts the app asks with os_http,
tools/apps/network.py checks it. "opens" names the endings of the files it opens for other apps,
tools/apps/opens.py checks it. sdk/package.h describes the package.
Playlists and cartridges in the app folder get a list of bytes for a C array initializer.
For example, stations.m3u becomes stations.m3u.inc and glow.p8 becomes glow.p8.inc.

An app with a portal/ folder and a "portal" key also gets build/apps/<id>.portal, its window in
the Portal. tools/apps/portal.py makes it, and the package stays the same without it.
"""

import argparse
import importlib.util
import json
import re
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import xtensa_elf
from flash_layout import partitions

SDK = ROOT / "sdk"
OUT = ROOT / "build" / "apps"
CC = "xtensa-esp32s3-elf-gcc"
OBJDUMP = "xtensa-esp32s3-elf-objdump"
PAGES_MAX = 4  # Pages one app may take, as in components/system/include/system/catalog.h.

HEADER = struct.Struct("<IHHIIHHIIII16s32s16sB3xII")
NAMED = struct.Struct("<IHHIIHHIIII16s32s16sB3xI")  # The header before covers, which is read too.
WIDER = struct.Struct(HEADER.format + "I")  # Only in a package that has a `network` section.
WIDEST = struct.Struct(WIDER.format + "I")  # Only in one that has `opens`. `network` can be 0 then.
MAGIC, FORMAT = 0x50504143, 1
CRC_END = 16  # The CRC covers everything after its own field.
GROUPS = ["none", "games", "emulators"]  # os_group_t
HEAD = 4096  # The header, the names, the icon and `opens` lie in this much, which the shelf reads.

# _DEFAULT_SOURCE declares the functions of rom.LIBC that are not in C17, such as strlcpy. The
# Makefile builds the tests with it too.
CFLAGS = ["-std=c17", "-D_DEFAULT_SOURCE", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
          "-ffunction-sections", "-fdata-sections", "-fno-common",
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
MEMORY_MAX, STATE_MAX, BLOCK_MIN, BLOCK_MAX = (
    int(re.search(rf"\bOS_{name} = (\d+) \* 1024", APP_H).group(1)) * 1024
    for name in ("MEMORY_MAX", "STATE_MAX", "BLOCK_MIN", "BLOCK_MAX"))
EXPORTS = re.findall(r"^EXPORT\((\w+)\)", (SDK / "exports.h").read_text(), re.M)


def asks(memory):
    """The state and the block of the word `memory`, as sdk/large.h reads it on the device."""
    block = (memory >> 16) * 1024
    if block < BLOCK_MIN: # Not an OS_LARGE that any system takes, so it is a number of bytes.
        if memory > MEMORY_MAX:
            raise Refused(f"it asks for {memory} bytes of memory, the most is {MEMORY_MAX}. A large "
                          f"app asks with OS_LARGE, for a block of {BLOCK_MIN} bytes or more")
        return memory, 0
    state = memory & 0xFFFF
    if state > STATE_MAX:
        raise Refused(f"it asks for a state of {state} bytes, the most beside a block is {STATE_MAX}")
    if block > BLOCK_MAX:
        raise Refused(f"it asks for a block of {block} bytes, the most is {BLOCK_MAX}")
    return state, block


def tool(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def about(folder):
    """What app.json says, after checking what the rest of this file relies on."""
    path = folder / "app.json"
    if not path.is_file():
        raise Refused(f"there is no {path}. docs/reference/app-json.md shows what goes into it")
    try:
        info = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as why:
        raise Refused(f"app.json is not valid JSON in line {why.lineno}, column {why.colno}: "
                      f"{why.msg}. Look for a comma or a quote too many or too few")
    except UnicodeDecodeError:
        raise Refused("app.json is not UTF-8. Save it with that encoding")
    if not isinstance(info, dict):
        raise Refused("app.json has to be one object in { }")
    for key in ("id", "name", "version"):
        if key not in info:
            raise Refused(f'app.json has no "{key}". Add it, docs/reference/app-json.md says how')
    names = info.get("names", {})
    if not isinstance(names, dict):
        raise Refused('"names" in app.json has to be an object, such as {"pl": "Zegar"}')
    texts = {key: info[key] for key in ("id", "name", "version", "icon", "group", "cover")
             if info.get(key) is not None}
    for key, value in [*texts.items(), *names.items()]:
        if not isinstance(value, str):
            raise Refused(f'"{key}" in app.json has to be a text in quotes')
    return info


def icon_bytes(folder, name):
    """The packed icon. The checks say in words what pack() would stop at, or let pass empty."""
    path = next((p for p in (folder / name, ROOT / "brand" / "icons" / name) if p.is_file()), None)
    if not path:
        raise Refused(f"the icon {name} is neither in the app's folder nor in brand/icons")
    paths = re.findall(r' d="([^"]*)"', path.read_text(encoding="utf-8", errors="replace"))
    if len(paths) != 1:
        raise Refused(f"the icon {name} has {len(paths)} paths. Combine all shapes into one "
                      '<path d="…">')
    other = sorted(set(re.findall(r"[A-Za-z]", paths[0])) - set("MLQZ"))
    if other:
        raise Refused(f"the icon {name} uses {' '.join(other)}. Its path can have only M, L, Q "
                      "and Z, in capitals")
    if "." in paths[0]:
        raise Refused(f"the icon {name} has fractions. Round the numbers of its path")
    outside = [n for n in re.findall(r"-?\d+", paths[0]) if not 0 <= int(n) <= 255]
    if outside:
        raise Refused(f"the icon {name} leaves its square: {outside[0]} is not from 0 to 255")
    if not re.search(r"[LQ]", paths[0]):
        raise Refused(f"the icon {name} is empty. Its path has to draw something with L or Q")
    try:
        return tool(ROOT / "tools" / "icons" / "pack.py").pack(paths[0])
    except (AssertionError, ValueError) as why:
        raise Refused(f"the icon {name} has a path that cannot be read: {why}")


def check_text(what, text, drawable):
    if not text or len(text.encode()) > 31:
        raise Refused(f"the {what} {text!r} has to have 1 to 31 bytes")
    missing = sorted({c for c in text if ord(c) not in drawable})
    if missing:
        raise Refused(f"the {what} {text!r} has characters the fonts do not have: "
                      f"{' '.join(missing)}")


def author(info):
    """Who made the app, after checking it. None for one of the project's own, which the Store
    calls official, so nobody else may take that word or the project's names."""
    if "author" not in info:
        return None
    name = info["author"]
    if not isinstance(name, str):
        raise Refused('"author" in app.json has to be a text in quotes')
    text = tool(ROOT / "tools" / "text" / "make.py")
    check_text("author", name.strip() and name, text.drawable())
    official = {json.loads(path.read_text(encoding="utf-8"))["app_official"]
                for path in (ROOT / "components" / "shell" / "text").glob("*.json")}
    if name.strip().casefold() in {word.casefold() for word in official | {"SumiOS", "Arkazzae"}}:
        raise Refused(f"the author {name!r} would pass for the project. Write your own name, and "
                      'leave "author" out only for an app of the project')
    return name


def names_bytes(info):
    """The names in other languages as the package has them, after checking them."""
    names = info.get("names", {})
    drawable = tool(ROOT / "tools" / "text" / "make.py").drawable()
    for code, name in [("en", info["name"]), *names.items()]:
        if not re.fullmatch(r"[a-z]{2}", code):
            raise Refused(f"{code!r} is not a language code of two lower case letters")
        check_text("name", name, drawable)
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
        return (f"it uses {', '.join(missing)}, which apps do not have. "
                "docs/reference/c-library.md lists what they can use")
    for sentence in ("an app has no global variables, only constants",
                     "the app is larger than its pages"):
        if sentence in log:
            return sentence
    return None


def read_elf(path, kind=xtensa_elf.EXECUTABLE):
    try:
        return xtensa_elf.Elf(path.read_bytes(), kind)
    except ValueError as why:
        raise Refused(f"{path.name}: {why}") from why


def changing(objects):
    """Global variables in the compiled files, which the link would refuse less clearly."""
    found = []
    for path in objects:
        elf = read_elf(path, xtensa_elf.OBJECT)
        for symbol in elf.symbols():
            if symbol.section == xtensa_elf.COMMON:
                found.append(symbol.name)
            elif (symbol.kind in (1, 6) and symbol.section < len(elf.sections) and
                  re.match(r"\.(data|bss|tdata|tbss)\b", elf.sections[symbol.section].name)):
                found.append(symbol.name)
    if found:
        raise Refused(f"{', '.join(sorted(found))} can change. An app keeps everything that "
                      "changes in its memory and has no global variables except constants")


def has_table(table, ident, objects):
    """Without the table the link leaves everything out and complains about empty sections."""
    defined = {s.name for path in objects for s in read_elf(path, xtensa_elf.OBJECT).symbols()
               if s.section != xtensa_elf.UNDEFINED}
    if table in defined:
        return
    others = sorted(name for name in defined if re.fullmatch(r"app_\w+", name))
    found = f", only {others[0]}" if others else ""
    raise Refused(f"there is no const os_app_t {table}{found}. The table is called app_ and the "
                  f"id, which is {ident} in app.json")


def disassembly(elf_path, start):
    """(address, mnemonic, operands) of every instruction, which follow the literals."""
    text = run([OBJDUMP, "-d", "--no-show-raw-insn", "-j", ".text", f"--start-address={start:#x}",
                str(elf_path)], "objdump")
    return [(int(m[1], 16), m[2], m[3].strip())
            for m in re.finditer(r"^[ \t]*([0-9a-f]+):[ \t]+(\S+)[ \t]*(.*)$", text, re.M)]


def check_code(symbols, code, image):
    """Calls are call8 or callx8, and every stub is the four instructions that rely on it. Returns
    the functions of the system the app uses."""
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


def direct_dispatch(assembly):
    """Fold a jump to a computed goto into that same computed goto.

    GCC can share one jx among all handlers. Its callers already have
    the next handler in the right register. Both instructions occupy
    three bytes on the LX7. Keep the target for other edges. A .loc
    directive contributes no instructions or padding. If the assembler
    format changes, retain the original instruction sequence.
    """
    lines = assembly.splitlines(keepends=True)
    jumps = {}
    for i, line in enumerate(lines):
        label = re.fullmatch(r'(\.L[0-9]+):\n', line)
        if not label:
            continue
        j = i + 1
        while j < len(lines) and re.fullmatch(r'\t\.loc [0-9 a-zA-Z_.]+\n', lines[j]):
            j += 1
        if j < len(lines) and re.fullmatch(r'\tjx\ta(?:1[0-5]|[0-9])\n', lines[j]):
            jumps[label[1]] = lines[j]
    for i, line in enumerate(lines):
        target = re.fullmatch(r'\tj\t(\.L[0-9]+)\n', line)
        if target and target[1] in jumps:
            lines[i] = jumps[target[1]]
    return ''.join(lines)


def gates(rom):
    """Assembly with a jump to each function in ROM, which is too far away for call8. So an app calls
    everything with call8 alone, in 3 bytes and not in 6 or more. As in sdk/stubs.S only a9 is free,
    and an app keeps the gates that it uses. Where it has a function with the same name, that one
    counts."""
    return "".join(f"""
    .section .text.{name}, "ax"
    .weak {name}
    .type {name}, @function
    .align 4
{name}:
    movi a9, {address:#x}
    jx a9
    .size {name}, . - {name}
""" for functions in (rom.LIBGCC, rom.LIBC) for name, address in functions.items())


def check_iram(audit, elf, names, decoded, image):
    """Prove that the two address ranges adjusted in the GBA app contain
    only genuine pointers at the locations the runtime will rewrite."""
    for name in (".rodata", ".text"):
        expected, actual = elf.section(name), audit.section(name)
        if expected.address != actual.address or elf.contents(expected) != audit.contents(actual):
            raise Refused("the IRAM audit and the release disagree")
    data, end = names["__app_iram_data"], names["__app_iram_data_end"]
    pool, first, last = names["__app_iram_start"], names["instructions"], names["__app_iram_end"]
    if not (data < end and pool < first <= names["gba_frame_body"] < last
            and not (data | end | pool | first | last) & 3):
        raise Refused("invalid IRAM layout")
    pointers = {offset for section, offset, kind, _, _ in audit.relocations()
                if kind == 1 and section.name in (".text", ".rodata")}  # R_XTENSA_32
    for start, stop, base in ((data, end, DATA), (pool, first, CODE)):
        for address in range(start, stop, 4):
            value, = struct.unpack_from("<I", image, address - base)
            if (data <= value < end or pool <= value < last) and address not in pointers:
                raise Refused(f"constant at {address:#x} looks like an IRAM pointer")
    for address, op, args in decoded:
        if first <= address < last:
            if op == "call8":
                raise Refused("a direct call could leave the IRAM copy")
            if op == "l32r":
                literal = int(args.split(",")[1].split()[0], 16)
                if not pool <= literal < first or literal & 3:
                    raise Refused("IRAM instruction uses a literal outside its pool")


def own_component(folder, root):
    """The component that only this app uses and compiles into its package: the core of a bundled
    emulator, or the picture decoders of Files."""
    return {root / "apps/gameboy": root / "components/gb",
            root / "apps/nes": root / "components/nes",
            root / "apps/snes": root / "components/snes",
            root / "apps/sms": root / "components/sms",
            root / "apps/pce": root / "components/pce",
            root / "apps/gba": root / "components/gba",
            root / "apps/p8": root / "components/p8",
            root / "apps/files": root / "components/pictures"}.get(folder)


def build(folder, out):
    folder = Path(folder).resolve()
    info = about(folder)
    ident, name, version = info["id"], info["name"], info["version"]
    if not re.fullmatch(r"[a-z0-9-]{1,15}", ident):
        raise Refused("the id has 1 to 15 lower case letters, digits and -")
    if len(version.encode()) > 15:
        raise Refused("the version has at most 15 bytes")
    if info.get("group", "none") not in GROUPS:
        raise Refused(f"the group is one of {', '.join(GROUPS)}")
    group = GROUPS.index(info.get("group", "none"))
    author(info)
    names = names_bytes(info)
    declaration = tool(ROOT / "tools" / "apps" / "network.py")
    try:
        network = declaration.pack(info)
    except declaration.Refused as why:
        raise Refused(f'"network" in app.json cannot be used: {why}')
    files = tool(ROOT / "tools" / "apps" / "opens.py")
    try:
        opens = files.pack(info)
    except files.Refused as why:
        raise Refused(f'"opens" in app.json cannot be used: {why}')
    header = WIDEST if opens else WIDER if network else HEADER
    icon = b""
    if info.get("icon"):
        icon = icon_bytes(folder, info["icon"])
    endings = header.size + len(names) + len(icon)
    cover = (endings + len(opens) + 3) & ~3
    if cover > HEAD:
        raise Refused(f"the names and the icon take {cover - header.size} bytes, the most is "
                      f"{HEAD - header.size}")
    picture = b""
    if info.get("cover"):
        covers = tool(ROOT / "tools" / "apps" / "cover.py")
        try:
            picture = covers.blob((folder / info["cover"]).read_bytes())
        except (OSError, covers.Refused) as why:
            raise Refused(f"the cover {info['cover']} cannot be used: {why}")
    section = cover + len(picture)
    start = (section + len(network) + 3) & ~3

    work = out / ident
    work.mkdir(parents=True, exist_ok=True)
    for asset in [*folder.glob("*.m3u"), *folder.glob("*.p8")]:
        tool(Path(__file__).with_name("embed.py")).embed(asset, work / (asset.name + ".inc"))
    sources = sorted(p for p in folder.glob("*.c") if p.name != "test.c")
    core = own_component(folder, ROOT)
    extra = []
    if folder == ROOT / "apps/map":
        sources.append(ROOT / "components/update/src/json.c")
        extra.append(f"-I{ROOT / 'components/update/include'}")
    if core:
        sources.extend(sorted((core / "src").glob("*.c")))
        extra.append(f"-I{core / 'include'}")
    if (folder / "text").is_dir():
        run([sys.executable, str(ROOT / "tools" / "text" / "make.py"), str(folder / "text"),
             str(work)], "tools/text/make.py")
        sources.append(work / "text.c")
    sources += [SDK / "libc.c", SDK / "stubs.S"]
    fast = folder == ROOT / "apps/gba"
    # The browser is close to the most that a package can have. The others keep their bytes, so that
    # nobody has to load them again.
    gated = folder == ROOT / "apps/browser"
    if fast:
        extra.append("-DGBA_IRAM")
    # What runs scripts in the browser has to be small, so its jumps go to where nothing is padded.
    # js_run.c keeps the padding, as the machine in it jumps at every step.
    packed = [p for p in folder.glob("js*.c") if p.name != "js_run.c"] if gated else []
    objects = []
    for source in sources:
        prefix = core.name + "-" if core and source.parent == core / "src" else ""
        # Leave the mixer in flash. A title typically uses only a few
        # of its kernels, and the cartridge cache can use the space.
        hot = fast and prefix and source.name in ("cpu.c", "machine.c", "bus.c")
        obj = work / (prefix + source.name + ("-iram.o" if hot else ".o"))
        command = [CC, *CFLAGS, *([] if gated else ["-mlongcalls"]), *extra, f"-I{SDK}", f"-I{work}"]
        if source in packed:
            command.append("-Wa,--no-target-align")
        if hot and source.name == "cpu.c":
            assembly = work / "dispatch.s"
            run([*command, "-S", str(source), "-o", str(assembly)], "compiling cpu.c")
            assembly.write_text(direct_dispatch(assembly.read_text(encoding="utf-8")),
                                encoding="utf-8")
            run([CC, "-mlongcalls", "--specs=picolibc.specs", "-c", str(assembly), "-o", str(obj)],
                "assembling cpu.c")
        else:
            run([*command, "-c", str(source), "-o", str(obj)], f"compiling {source.name}")
        objects.append(obj)
    changing(objects[:-2])

    table = "app_" + ident.replace("-", "_")
    has_table(table, ident, objects[:-2])
    rom = tool(Path(__file__).with_name("rom.py"))
    elf_path = work / f"{ident}.elf"
    far = [f"-Wl,--defsym={name}={address:#x}"
           for symbols in (rom.LIBGCC, rom.LIBC) for name, address in symbols.items()]
    if gated:
        (work / "gates.S").write_text(gates(rom), encoding="utf-8")
        objects.append(work / "gates.o")
        run([CC, "-mlongcalls", "-c", str(work / "gates.S"), "-o", str(objects[-1])],
            "assembling the gates to the ROM")
        far = []
    # Keep long calls through the literal pool in the movable routines.
    link = [CC, "-nostdlib", "-nostartfiles", *map(str, objects),
            *(["-Wl,--no-relax"] if fast else []),
            f"-Wl,-T,{SDK / 'app.ld'}",
            f"-Wl,--defsym=os_app_data={DATA:#x}", f"-Wl,--defsym=os_app_code={CODE:#x}",
            f"-Wl,--defsym=os_app_size={PAGES_MAX * PAGE:#x}", f"-Wl,--defsym=start={start:#x}",
            *far,
            "-Wl,--gc-sections", f"-Wl,-u,{table}", f"-Wl,-Map={work / 'map.txt'}"]
    run([*link, "-o", str(elf_path)], "linking")

    elf = read_elf(elf_path)
    allocated = [s for s in elf.sections if s.flags & 2 and s.size]
    if sorted(s.name for s in allocated) != [".rodata", ".text"]:
        raise Refused("an app needs exactly one constants section and one code section")
    const, text = elf.section(".rodata"), elf.section(".text")
    code = text.address - CODE
    code_end = code + text.size
    if (const.kind != xtensa_elf.PROGBITS or text.kind != xtensa_elf.PROGBITS
            or const.address != DATA + start or code != start + const.size
            or const.flags & 4 or not text.flags & 4 or code_end > PAGES_MAX * PAGE):
        raise Refused("the linked sections do not follow the app layout")
    symbols = {s.name: s.value for s in elf.symbols() if s.section != xtensa_elf.UNDEFINED}
    app = symbols[table]
    first = symbols.get("instructions", 0)
    if not text.address <= first < CODE + code_end:
        raise Refused("the instructions do not start inside the code")

    raw = elf.contents(const) + elf.contents(text)
    (work / f"{ident}.bin").write_bytes(raw)
    image = bytearray(header.size) + names + icon + opens
    image += bytes(cover - len(image)) + picture + network
    image += bytes(start - len(image)) + raw
    if len(image) != code_end:
        raise Refused(f"the image has {len(image)} bytes, but the code ends at {code_end}")
    decoded = disassembly(elf_path, first)
    stubs = check_code(symbols, decoded, image)
    if fast:
        audit = work / "iram.elf"
        run([*link, "-Wl,--emit-relocs", "-o", str(audit)], "checking IRAM references")
        check_iram(read_elf(audit), elf, symbols, decoded, image)

    if not start <= app - DATA <= code - 24:
        raise Refused(f"{table} is not among the constants")
    api, memory, *functions = struct.unpack_from("<6I", image, app - DATA)
    if api != API:
        raise Refused(f"{table} says interface {api}, the SDK is {API}")
    state, block = asks(memory)
    if any(not CODE + code <= f < CODE + code_end for f in functions):
        raise Refused(f"{table} has a function outside the code")
    # The system never copies such a package from the card, see components/system/src/library.c.
    if any(image[at:at + 4] == struct.pack("<I", MAGIC) for at in range(PAGE, len(image), PAGE)):
        raise Refused("a later page of it starts like a package")

    needs = max((EXPORTS.index(s) + 1 for s in stubs), default=0)
    head = [MAGIC, FORMAT, header.size, len(image), 0, API, needs, app,
            header.size + len(names) if icon else 0, code, code_end, ident.encode(),
            name.encode(), version.encode(), group, header.size if names else 0,
            cover if picture else 0]
    if network or opens:
        head.append(section if network else 0)
    if opens:
        head.append(endings)
    image[:header.size] = header.pack(*head)
    struct.pack_into("<I", image, 12, zlib.crc32(image[CRC_END:]))
    (out / f"{ident}.app").write_bytes(image)
    if (folder / "portal").is_dir():
        extension = tool(Path(__file__).with_name("portal.py"))
        try:
            (out / f"{ident}.portal").write_bytes(extension.pack(folder))
        except extension.Refused as why:
            raise Refused(f"its Portal window: {why}")
    return {"id": ident, "version": version, "size": len(image), "icon": len(icon),
            "cover": len(picture),
            "constants": code - start, "code": code_end - code, "needs": needs, "memory": state,
            "block": block}


def partition(root=ROOT):
    """Offset and size of `apps` in partitions.csv."""
    return partitions(root)["apps"][:2]


def selection(packages, path):
    """Keep the manifest order and never silently ship a partial installation."""
    names = path.read_text(encoding="utf-8").split()
    if not names or len(set(names)) != len(names):
        raise Refused(f"{path}: expected a nonempty list of distinct app ids")
    missing = set(names) - packages.keys()
    if missing:
        raise Refused(f"{path}: missing packages {sorted(missing)}")
    return {name: packages[name] for name in names}


def starter(packages, root=ROOT):
    return selection(packages, root / "apps/preinstalled.txt")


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
    parser.add_argument("--tour", type=Path, help="also build tour.bin for the named test apps")
    parser.add_argument("--flash", metavar="PORT")
    args = parser.parse_args()
    if not shutil.which(CC):
        sys.exit(f"{CC} is not on PATH. docs/first-app.md says how to get it, in step 6")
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
          f"{'icon':>6}{'cover':>7}{'memory':>8}{'block':>8}"
          f"{'needs':>7}")
    for r in rows:
        print(f"{r['id']:<12}{r['version']:>9}{r['size']:>8}{-(-r['size'] // PAGE):>7}"
              f"{r['code']:>8}{r['constants']:>11}{r['icon']:>6}{r['cover']:>7}{r['memory']:>8}"
              f"{r['block']:>8}{r['needs']:>7}")
    if failed:
        sys.exit(1)

    offset, size = partition()
    packages = {r["id"]: (args.out / f"{r['id']}.app").read_bytes() for r in rows}
    try:
        # Explicit folder lists are also used by SDK examples and device tests.
        chosen = packages if args.folders else starter(packages)
        if args.tour:
            (args.out / "tour.bin").write_bytes(image(selection(packages, args.tour).values(), size))
    except Refused as why:
        sys.exit(str(why))
    payload = image(chosen.values(), size)
    (args.out / "apps.bin").write_bytes(payload)
    if args.flash:
        from s3_flash import install_apps
        install_apps(args.flash, payload)
        print(f"written to the apps partition at {offset:#x}")


if __name__ == "__main__":
    main()
