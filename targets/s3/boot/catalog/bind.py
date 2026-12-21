"""Pin launchable packages and give every export of the SDK its slot."""
import hashlib
import json
import os
import re
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "tools/apps"))
from build import API, CODE, DATA, EXPORTS, HEADER, PAGE, ROOT, icon_bytes, image, read_elf
from flash_layout import native_apps


NAMES = tuple(native_apps())


def package(folder, name):
    raw = (folder / f"{name}.app").read_bytes()
    _, _, _, size, _, api, needs, app, _, code, end, ident, *_ = HEADER.unpack_from(raw)
    if (size != len(raw) or size > PAGE or end != size or api != API or
            ident.rstrip(b"\0") != name.encode() or not DATA <= app < DATA + code):
        raise ValueError(f"Expected the current single-page {name} package")
    # Keep only imports that survived garbage collection. An unimplemented
    # service will fail compilation or linking of the freestanding primary.
    elf = read_elf(folder / name / f"{name}.elf")
    for section, base in ((".rodata", DATA), (".text", CODE)):
        part = elf.section(section)
        start = part.address - base
        if start < HEADER.size or raw[start:start + part.size] != elf.contents(part):
            raise ValueError(f"{name} package does not match the linked app")
    symbols = {s.name for s in elf.symbols() if CODE + code <= s.value < CODE + end}
    stubs = [(i, s) for i, s in enumerate(EXPORTS) if s in symbols]
    if not stubs or stubs[-1][0] + 1 != needs:
        raise ValueError(f"{name} imports do not match its header")
    words = struct.unpack(">8I", hashlib.sha256(raw).digest())
    digest = ", ".join(f"0x{v:08x}" for v in words)
    return f"{{{size}, {{{digest}}}}}", stubs


def released(folder):
    """Every package of this build, by id, whatever the board does with it."""
    apps = {}
    for manifest in sorted((ROOT / "apps").glob("*/app.json")):
        name = json.loads(manifest.read_text())["id"]
        apps[name] = (folder / f"{name}.app").read_bytes()
    return apps


def known(apps):
    """The rows of the gate's second source (gate.h). They name official
    packages for as long as no signed list of them is published. Build with
    S3_KNOWN=0 to leave them out: then only the signed list counts."""
    if os.environ.get("S3_KNOWN", "1") == "0":
        return b""
    return b"".join(struct.pack("<16s9I", name.encode(), len(raw),
                                *struct.unpack(">8I", hashlib.sha256(raw).digest()))
                    for name, raw in sorted(apps.items()))


def bind(folder):
    imports = {}

    table = list(struct.iter_unpack("<16s9I", known(released(folder))))
    print(f"enum {{ S3_KNOWN = {len(table)} }};")
    print("static const s3_known_t known[S3_KNOWN + 1] = {")
    for name, size, *words in table:
        digest = ", ".join(f"0x{v:08x}" for v in words)
        print(f'    {{"{name.rstrip(bytes(1)).decode()}", {{{size}, {{{digest}}}}}}},')
    print("};")

    print("static s3_entry_t targets[] = {")
    for name in NAMES:
        print(f'    [S3_APP_{name.upper()}] = {{.id = "{name}"}},')
    print("};")
    print("static const image_t images[] = {")
    for name in NAMES:
        image, stubs = package(folder, name)
        imports.update(stubs)
        print(f"    [S3_APP_{name.upper()}] = {image},")
    print("};")
    # Every export, not only the pinned apps' imports: an app from the card
    # may call any of them. Those the board has no service for yet refuse
    # (absent.c).
    if any(EXPORTS[slot] != name for slot, name in imports.items()):
        raise ValueError("Pinned imports do not match sdk/exports.h")
    print(f"#define S3_SERVICE_SLOTS {len(EXPORTS)}")
    print(f"static const os_table_t services = {{.count = {len(EXPORTS)}, .functions = {{")
    for slot, name in enumerate(EXPORTS):
        if name in ("snprintf", "vsnprintf", "strtod", "strtol", "strtoul"):
            name = f"s3_{name}"
        print(f"    [{slot}] = (void (*)(void)){name},")
    print("}};")


def native_image(apps, size):
    """Keep installed pins in their own slots. A missing body can be filled
    from SD or USB without a second 64 KiB reservation for every app."""
    others = [data for name, data in apps.items() if name not in NAMES]
    raw = bytearray(image(others, size))
    for i, name in enumerate(("level", "qr", *NAMES[2:])):
        end = len(raw) - i * PAGE
        if end < PAGE or raw[end - PAGE:end] != b"\xff" * PAGE:
            raise ValueError(f"No native page for {name}")
        blob = apps[name]
        digest = struct.unpack(">8I", hashlib.sha256(blob).digest())
        tag = struct.pack("<8sI8I", b"S3CACHE1", len(blob), *digest)
        if len(blob) % 4 or not HEADER.size <= len(blob) <= PAGE - len(tag):
            raise ValueError(f"{name} cannot be staged in the app state buffer")
        raw[end - PAGE:end - PAGE + len(blob)] = blob
        raw[end - len(tag):end] = tag
    return bytes(raw)


def reserve(folder, output):
    """Verify all inputs against the ordinary release partition before repacking."""
    apps = released(folder)
    release = (folder / "apps.bin").read_bytes()
    if image(apps.values(), len(release)) != release:
        raise ValueError("Mixed app partition and packages")
    output.write_bytes(native_image(apps, len(release)))


if __name__ == "__main__":
    if sys.argv[1] == "--reserve":
        reserve(Path(sys.argv[2]), Path(sys.argv[3]))
    elif sys.argv[1] == "--host":
        print(*NAMES[1:])
    elif sys.argv[1] == "--host-header":
        # Packages have separate link namespaces on the board. Scope all
        # generated formatters and shared symbols on hosts.
        folder = Path(sys.argv[2])
        if folder.name not in NAMES:
            raise ValueError(f"Unknown package {folder.name}")
        names = set(re.findall(r"\btext_\w+(?=\s*\()", (folder / "text.h").read_text()))
        names.add("text_codes")
        if folder.name in ("fishing", "paint"):
            names.add("kinds")
        if folder.name == "paint":
            names.add("say")
        for symbol in sorted(names):
            print(f"#define {symbol} {folder.name}_{symbol}")
    elif sys.argv[1] == "--icons":
        for name in NAMES[1:]:
            folder = ROOT / "apps" / name
            info = json.loads((folder / "app.json").read_text())
            data = icon_bytes(folder, info["icon"])
            print(f"static const uint8_t {name}_data[] = {{" + ",".join(map(str, data)) + "};")
            print(f"static const gfx_icon_t {name}_icon = {{{name}_data}};")
            if info.get("cover"):
                raw = (Path(sys.argv[2]) / f"{name}.app").read_bytes()
                start = HEADER.unpack_from(raw)[-1]
                cover = raw[start:start + 19880]
                if not start or len(cover) != 19880:
                    raise ValueError(f"Bad game cover in {name}")
                print(f"_Alignas(4) static const uint8_t {name}_cover[] = {{")
                for pos in range(0, len(cover), 32):
                    print("    " + ",".join(map(str, cover[pos:pos + 32])) + ",")
                print("};")
    else:
        bind(Path(sys.argv[1]))
