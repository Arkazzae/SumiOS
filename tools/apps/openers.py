#!/usr/bin/env python3
"""The project's own apps by the files they open, from their app.json, for the system.

    python3 tools/apps/openers.py out.h

An app that wants to hand over a file learns from this table which app would open it, also when that
one is not installed or is from before it named its endings. The Store has all of them.
components/system/include/system/opener.h describes a row. The rows are ordered by ending, then id.
"""

import json
import os
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import opens

ROOT = Path(__file__).resolve().parents[2]
NAME_MAX, ID_MAX = 31, 15  # Bytes, as in sdk/package.h.


def text(value):
    """A C string of any text. An escape of three digits cannot run into what follows."""
    return '"' + "".join(chr(b) if 32 <= b < 127 and chr(b) not in '"\\?' else f"\\{b:03o}"
                         for b in value) + '"'


def rows(root):
    found = []
    for path in sorted((root / "apps").glob("*/app.json")):
        info = json.loads(path.read_text(encoding="utf-8"))
        try:
            endings = opens.endings(info)
        except opens.Refused as why:
            raise ValueError(f'{path.parent.name}: "opens" in app.json cannot be used: {why}')
        if not endings:
            continue
        ident, name = info["id"], info["name"].encode()
        if not re.fullmatch(r"[a-z0-9-]+", ident) or len(ident) > ID_MAX or len(name) > NAME_MAX:
            raise ValueError(f"{path.parent.name}: the id or the name does not fit")
        names = b"".join(code.encode() + b"\0" + other.encode() + b"\0"
                         for code, other in sorted(info.get("names", {}).items()))
        found += [(ending, ident, name, names) for ending in endings]
    return sorted(found)


def table(root=ROOT):
    lines = ["/* Made by tools/apps/openers.py from apps/<id>/app.json. */",
             "#pragma once",
             "",
             '#include "system/opener.h"',
             "",
             "static const opener_known_t openers_known[] = {"]
    for ending, ident, name, names in rows(root):
        lines.append(f'    {{"{ending}", "{ident}", {text(name)}, {text(names) if names else "NULL"}}},')
    return "\n".join(lines + ["    {NULL, NULL, NULL, NULL},", "};", ""])


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    try:
        made = table()
    except (OSError, ValueError, KeyError) as e:
        sys.exit(f"openers.py: {e}")
    os.makedirs(os.path.dirname(os.path.abspath(sys.argv[1])), exist_ok=True)
    with open(sys.argv[1], "w", encoding="utf-8") as f:
        f.write(made)
