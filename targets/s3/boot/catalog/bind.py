"""List the official packages for the gate and give every export of the SDK its slot."""
import hashlib
import json
import os
import re
from pathlib import Path
import struct
import sys

sys.path[:0] = [str(Path(__file__).resolve().parents[4] / "tools" / name) for name in ("apps", "release")]
from build import API, CODE, DATA, EXPORTS, HEADER, PAGE, ROOT, image, read_elf
from apps_list import PREVIOUS, PUBLISHED, compare, parse, withdrawals

LIST = ROOT / PUBLISHED
PAGES_MAX = 4  # Of one app, CATALOG_PAGES_MAX.
# Names that two apps use for their own. Only a host program links them together.
CLASHES = {
    "browser": (
        "hash", "sum", "cache_path", "card_trouble",
        "replace_file", "load_file", "info_load", "info_save",
        "is_book", "title_from_name", "input_start", "input_shared",
        "input_byte", "input_skip", "inflate_start", "inflate_run",
        "zip_find_end", "zip_rewind", "zip_next", "zip_local",
        "sink_start", "sink_add", "sink_rows_done", "sink_end",
        "cover_name", "shrink_start", "shrink_step", "jpeg_start", "jpeg_step",
        "png_unpack", "png_unpacked", "png_start", "png_step",
    ),
    "fishing": ("kinds",),
    "paint": ("kinds", "say"),
    "sushi": ("qr_bits", "qr_encode", "qr_room"),
    "vpn": ("qr_bits", "qr_encode", "qr_room"),
    "slide2048": ("game_new", "game_pause", "game_resume", "game_move", "game_save", "game_load"),
}


def imports(folder, name, raw):
    """The exports a package calls, by slot. The package must be what its ELF links to."""
    _, _, _, size, _, api, needs, app, _, code, end, ident, *_ = HEADER.unpack_from(raw)
    if (size != len(raw) or size > PAGES_MAX * PAGE or end != size or api != API or
            ident.rstrip(b"\0") != name.encode() or not DATA <= app < DATA + code):
        raise ValueError(f"Expected the current {name} package")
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
    return stubs


def released(folder):
    """Every package of this build, by id, whatever the board does with it."""
    apps = {}
    for manifest in sorted((ROOT / "apps").glob("*/app.json")):
        name = json.loads(manifest.read_text())["id"]
        apps[name] = (folder / f"{name}.app").read_bytes()
    return apps


def previous_apps(path):
    """Keep the newest app per id from the last release, even if the live list ran out of room."""
    newest = {}
    for entry in parse(path.read_bytes())[1]:
        kind, name, version, _, _ = entry
        if kind == "app" and (name not in newest or compare(version, newest[name][2]) > 0):
            newest[name] = entry
    return newest.values()


def known(apps, wanted=os.environ.get("S3_KNOWN", "1") != "0", published=LIST, extra=(), *, root=ROOT):
    """The rows of the gate's second source (gate.h): the packages of this
    build, the published list and the last release's newest packages.
    The release checks both public signatures. An id may have many rows.
    A list that does not parse stops the build. Build with S3_KNOWN=0 to
    leave them all out: then only the stored signed list counts."""
    if not wanted:
        return b""
    rows = {(name, len(raw), hashlib.sha256(raw).hexdigest()) for name, raw in apps.items()}
    rows.update(extra)
    entries = parse(published.read_bytes())[1] if published.is_file() else []
    previous = root / PREVIOUS
    if previous.is_file():
        entries.extend(previous_apps(previous))
    gone = withdrawals(root / "sumios.json", root)
    rows.update((name, size, sha) for kind, name, version, size, sha in entries
                if kind == "app" and (name, version) not in gone)
    return b"".join(struct.pack("<16s9I", name.encode(), size, *struct.unpack(">8I", bytes.fromhex(sha)))
                    for name, size, sha in sorted(rows))


def table(rows):
    rows = list(struct.iter_unpack("<16s9I", rows))
    print(f"enum {{ S3_KNOWN = {len(rows)} }};")
    print("static const s3_known_t known_apps[S3_KNOWN + 1] = {")
    for name, size, *words in rows:
        digest = ", ".join(f"0x{v:08x}" for v in words)
        print(f'    {{"{name.rstrip(bytes(1)).decode()}", {{{size}, {{{digest}}}}}}},')
    print("};")


def bind(folder):
    apps = released(folder)
    table(known(apps))
    slots = {slot: name for app, raw in apps.items() for slot, name in imports(folder, app, raw)}
    # Every export, not only these apps' imports: an app from the card may
    # call any of them. Those the board has no service for yet refuse
    # (absent.c).
    if any(EXPORTS[slot] != name for slot, name in slots.items()):
        raise ValueError("Imports do not match sdk/exports.h")
    print(f"#define S3_SERVICE_SLOTS {len(EXPORTS)}")
    print(f"static const os_table_t services = {{.count = {len(EXPORTS)}, .functions = {{")
    for slot, name in enumerate(EXPORTS):
        if name in ("snprintf", "vsnprintf", "strtod", "strtol", "strtoul"):
            name = f"s3_{name}"
        print(f"    [{slot}] = (void (*)(void)){name},")
    print("}};")


def host_table(folder):
    """The gate's rows and each app's descriptor in a host program, which
    links every app under its own names instead of mapping it."""
    apps = released(folder)
    table(known(apps, True))
    for name in apps:
        print(f"extern const os_app_t app_{name};")
    print("static const struct { const char *id; const os_app_t *app; } linked[] = {")
    for name in apps:
        print(f'    {{"{name}", &app_{name}}},')
    print("};")


if __name__ == "__main__":
    if sys.argv[1] == "--host":
        print(*released(Path(sys.argv[2])))
    elif sys.argv[1] == "--host-table":
        host_table(Path(sys.argv[2]))
    elif sys.argv[1] == "--host-header":
        # Packages have separate link namespaces on the board. Scope all
        # generated formatters and shared symbols on hosts.
        folder = Path(sys.argv[2])
        names = set(re.findall(r"\btext_\w+(?=\s*\()", (folder / "text.h").read_text()))
        names.add("text_codes")
        names.update(CLASHES.get(folder.name, ()))
        for symbol in sorted(names):
            print(f"#define {symbol} {folder.name}_{symbol}")
    else:
        bind(Path(sys.argv[1]))
