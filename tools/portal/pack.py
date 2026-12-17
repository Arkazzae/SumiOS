#!/usr/bin/env python3
"""Packs the portal's web front into one C source for the firmware.

    python3 tools/portal/pack.py [out.c]

Every file under components/portal/web/ is gzipped the same way each time (no time, no name, a
fixed level), so the source changes only when a file does. The table holds the path the browser
asks for, the content type, the gzipped bytes and their size. Fails when the bundle passes the
budget of the contract.
"""
import gzip
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WEB = os.path.join(ROOT, "components", "portal", "web")
OUT = os.path.join(ROOT, "build", "portal", "portal_web.c")
BUDGET = 160 * 1024
LEVEL = 9

TYPES = {
    ".html": "text/html; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".svg": "image/svg+xml",
    ".jpg": "image/jpeg",
    ".png": "image/png",
    ".json": "application/json",
    ".ico": "image/x-icon",
    ".txt": "text/plain; charset=utf-8",
}


def files():
    """Paths under WEB, sorted, without dotfiles such as .DS_Store."""
    found = []
    for folder, folders, names in os.walk(WEB):
        folders[:] = sorted(f for f in folders if not f.startswith("."))
        for name in names:
            if not name.startswith("."):
                found.append(os.path.relpath(os.path.join(folder, name), WEB).replace(os.sep, "/"))
    return sorted(found)


def c_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    out = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else OUT
    table, data, total = [], [], 0
    for i, rel in enumerate(files()):
        kind = TYPES.get(os.path.splitext(rel)[1].lower())
        if not kind:
            sys.exit(f"pack.py: no content type for {rel}")
        with open(os.path.join(WEB, rel), "rb") as f:
            packed = gzip.compress(f.read(), compresslevel=LEVEL, mtime=0)
        total += len(packed)
        print(f"{len(packed):8d}  {rel}")
        rows = [", ".join(f"0x{b:02x}" for b in packed[at:at + 16]) for at in range(0, len(packed), 16)]
        data.append(f"static const uint8_t file_{i}[{len(packed)}] = {{\n    " + ",\n    ".join(rows) + ",\n};\n")
        table.append(f"    {{{c_string('/' + rel)}, {c_string(kind)}, file_{i}, {len(packed)}}},")
    print(f"{total:8d}  total, gzipped (budget {BUDGET})")
    if total > BUDGET:
        sys.exit(f"pack.py: the bundle is {total} bytes gzipped, over the budget of {BUDGET}")
    source = (
        "/* Made by tools/portal/pack.py from components/portal/web. Do not edit. */\n"
        "#include <stddef.h>\n#include <stdint.h>\n\n"
        "/* Each file is gzipped; it is sent as it is, with Content-Encoding: gzip. */\n"
        "typedef struct {\n"
        "    const char *path; /* As the browser asks for it, such as \"/app.js\". */\n"
        "    const char *type;\n"
        "    const uint8_t *data;\n"
        "    uint32_t size;\n"
        "} portal_web_file_t;\n\n"
        + "\n".join(data)
        + f"\nconst portal_web_file_t portal_web_files[{len(table)}] = {{\n"
        + "\n".join(table)
        + "\n};\n"
        + f"const size_t portal_web_count = {len(table)};\n"
    )
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        f.write(source)


if __name__ == "__main__":
    main()
