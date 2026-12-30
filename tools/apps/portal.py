#!/usr/bin/env python3
"""Makes and reads the Portal extension of an app: the window it brings to the Portal.

    python tools/apps/portal.py apps/github build/apps/github.portal   (or - for stdout)
    python tools/apps/portal.py --show build/apps/github.portal

The extension is one file next to the package, made from the app's portal/ folder and the
`portal` key of its app.json. The package is not changed by it. docs/apps.md says what an app
writes, docs/portal.md how the Portal runs it. The layout, all numbers little-endian:

    header, 48 bytes:  "SUPX", format 1 (u16), files (u16), size of the whole file (u32),
                       id (16 bytes), version (16 bytes), zero (u32)
    a row per file:    name (24 bytes), offset (u32), size (u32)
    then the files:    each one gzipped, in the order of the rows, one after the other

Names are sorted and unique. Every file is gzipped the same way each time, so the same folder
always gives the same bytes. The whole file has at most 64 KiB, one page of the apps partition.
"""

import gzip
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / "sdk" / "portal"
CLIENT = SDK / "sumi.js"  # The bridge an extension talks through.
SHARED = ("ui.js", "ui.css")  # Parts and look windows share, added when index.html names them.
MAGIC, FORMAT = b"SUPX", 1
HEADER = struct.Struct("<4sHHI16s16sI")
ENTRY = struct.Struct("<24sII")
MAX = 64 * 1024
FILES = 16
LEVEL = 9
NAME = re.compile(r"[a-z0-9][a-z0-9_-]{0,17}\.(html|js|css|svg|json|png)")
# What the device answers for each kind of file, as components/portal/src/extension.c does.
TYPES = {"html": "text/html; charset=utf-8", "js": "text/javascript; charset=utf-8",
         "css": "text/css; charset=utf-8", "svg": "image/svg+xml",
         "json": "application/json; charset=utf-8", "png": "image/png"}
# The calls only the Portal itself makes. An extension never gets them.
CORE_ONLY = {"settings", "save", "poll", "cancel", "get", "put"}
# The one folder on the card a window may ask the Portal about, by app id. The device grants it only
# to a window it trusts, see portal_extension_folder in components/portal/src/extension.c.
FOLDERS = {"ftp": "/ftp"}
KEYS = {"service", "binary", "folder", "account", "help", "examples", "window"}
# Ids the Portal's own windows use, and the words its service API takes in the place of an id.
RESERVED = {"screen", "files", "notes", "paint", "store", "settings", "terminal", "launcher",
            "calendar", "flashcards", "reader",
            "radio", "music", "recorder", "sushi", "poll", "cancel"}
FIELD = re.compile(r"([a-z]{1,15})([?!*]{0,2})")


class Refused(Exception):
    """A sentence that says why the extension cannot be made or read."""


def declaration(info):
    """The `portal` key of app.json, checked, as the Portal will read it from portal.json."""
    portal = info.get("portal")
    if info.get("id") in RESERVED:
        raise Refused(f"the Portal has a window of its own called {info['id']}")
    if not isinstance(portal, dict):
        raise Refused("app.json has no \"portal\" object")
    if set(portal) - KEYS:
        raise Refused(f"\"portal\" has unknown keys: {', '.join(sorted(set(portal) - KEYS))}")
    calls = portal.get("service", [])
    if (not isinstance(calls, list) or len(calls) > 16 or len(set(calls)) != len(calls)
            or any(not isinstance(c, str) or not re.fullmatch(r"[a-z]{1,15}", c) for c in calls)):
        raise Refused("\"service\" is a list of up to 16 different calls of a-z")
    if CORE_ONLY & set(calls):
        raise Refused(f"only the Portal makes the calls {', '.join(sorted(CORE_ONLY & set(calls)))}")
    binary = portal.get("binary", [])
    if (not isinstance(binary, list) or any(not isinstance(c, str) or c not in calls for c in binary)
            or len(set(binary)) != len(binary)):
        raise Refused("\"binary\" lists different calls of \"service\" that answer in bytes")
    folder = portal.get("folder")
    if folder is not None and folder != FOLDERS.get(info["id"]):
        raise Refused("\"folder\" is only /ftp, and only for the app ftp")
    fields = []
    account = portal.get("account")
    if account is not None:
        if not isinstance(account, str):
            raise Refused("\"account\" is a field list such as \"repo token? actions!\"")
        for spec in account.split(" "):
            match = FIELD.fullmatch(spec)
            if (not match or len(set(match[2])) != len(match[2])
                    or ("!" in match[2] and len(match[2]) > 1)):
                raise Refused(f"\"{spec}\" is not a field such as repo, token? or actions!")
            fields.append(match[1])
        if len(fields) > 8 or len(set(fields)) != len(fields) or {"name", "keep", "stored"} & set(fields):
            raise Refused("\"account\" has up to 8 different fields, none named name, keep or stored")
    help_text = portal.get("help", {})
    if not isinstance(help_text, dict) or (help_text and account is None) or any(
            not re.fullmatch(r"[a-z]{2}", k) or not isinstance(v, str) or len(v.encode()) > 240
            for k, v in help_text.items()):
        raise Refused("\"help\" gives the account's hint by language, at most 240 bytes each")
    examples = portal.get("examples", {})
    if not isinstance(examples, dict) or any(
            k not in fields or not isinstance(v, str) or len(v.encode()) > 64
            for k, v in examples.items()):
        raise Refused("\"examples\" gives a short example for fields of \"account\"")
    window = portal.get("window", [896, 556])
    if (not isinstance(window, list) or len(window) != 2 or any(type(n) is not int for n in window)
            or not 320 <= window[0] <= 1600 or not 240 <= window[1] <= 1200):
        raise Refused("\"window\" is [width, height], from 320 x 240 to 1600 x 1200")
    out = {"id": info["id"], "version": info["version"], "name": info["name"],
           "names": info.get("names", {}), "service": calls, "window": window}
    if binary:
        out["binary"] = binary
    if folder is not None:
        out["folder"] = folder
    if account is not None:
        out.update(account=account, help=help_text, examples=examples)
    return out


def files_of(folder, info):
    """Name and bytes of each file the extension carries, sorted by name."""
    source = folder / "portal"
    if not source.is_dir():
        raise Refused("there is no portal/ folder")
    found = {}
    for path in sorted(source.iterdir()):
        if path.name.startswith("."):
            continue
        if not path.is_file() or not NAME.fullmatch(path.name):
            raise Refused(f"portal/{path.name} is not a file named like app.js, a-z 0-9 _ - "
                          f"and one of {', '.join(TYPES)}")
        found[path.name] = path.read_bytes()
    if "index.html" not in found:
        raise Refused("portal/ has no index.html")
    for name in ("portal.json", "sumi.js", *SHARED):
        if name in found:
            raise Refused(f"portal/{name} is made by the build, leave it out")
    found["portal.json"] = (json.dumps(declaration(info), ensure_ascii=False, sort_keys=True,
                                       separators=(",", ":")) + "\n").encode()
    found["sumi.js"] = CLIENT.read_bytes()
    for name in SHARED:
        if f'"{name}"'.encode() in found["index.html"]:
            found[name] = (SDK / name).read_bytes()
    if len(found) > FILES:
        raise Refused(f"an extension has at most {FILES} files")
    return dict(sorted(found.items()))


def pack(folder):
    """The extension of the app in `folder`, as bytes."""
    folder = Path(folder)
    info = json.loads((folder / "app.json").read_text(encoding="utf-8"))
    files = files_of(folder, info)
    for key in ("id", "version"):
        if not 0 < len(info[key].encode()) < 16:
            raise Refused(f"the {key} has 1 to 15 bytes")
    packed = [(name, gzip.compress(data, compresslevel=LEVEL, mtime=0)) for name, data in files.items()]
    at = HEADER.size + ENTRY.size * len(packed)
    rows, body = b"", b""
    for name, data in packed:
        rows += ENTRY.pack(name.encode(), at, len(data))
        body += data
        at += len(data)
    if at > MAX:
        raise Refused(f"the extension has {at} bytes, the most is {MAX}")
    head = HEADER.pack(MAGIC, FORMAT, len(packed), at, info["id"].encode(),
                       info["version"].encode(), 0)
    return head + rows + body


def text(field):
    value = field.rstrip(b"\0")
    if b"\0" in value or not value:
        raise Refused("a name in the extension is not a string")
    return value.decode("ascii")


def parse(data):
    """Id, version and the gzipped files of an extension, read as the device reads it."""
    if len(data) < HEADER.size or len(data) > MAX:
        raise Refused("the file is not the size of an extension")
    magic, form, count, size, ident, version, zero = HEADER.unpack_from(data)
    if magic != MAGIC or form != FORMAT or zero or not 1 <= count <= FILES or size != len(data):
        raise Refused("the file has no header of extension format 1")
    at, files, last = HEADER.size + ENTRY.size * count, {}, ""
    for i in range(count):
        raw, offset, length = ENTRY.unpack_from(data, HEADER.size + ENTRY.size * i)
        name = text(raw)
        if not NAME.fullmatch(name) or name <= last or offset != at or not length:
            raise Refused(f"the row of {name!r} is out of order or out of place")
        files[name] = data[offset:offset + length]
        at, last = offset + length, name
    if at != size:
        raise Refused("the files do not end where the extension does")
    ident, version = text(ident), text(version)
    if not re.fullmatch(r"[a-z0-9-]{1,15}", ident):
        raise Refused("the id of the extension is not an app id")
    for name in ("index.html", "portal.json"):
        if name not in files:
            raise Refused(f"the extension has no {name}")
    return {"id": ident, "version": version, "files": files}


def main():
    args = sys.argv[1:]
    try:
        if len(args) == 2 and args[0] == "--show":
            found = parse(Path(args[1]).read_bytes())
            print(f"{found['id']} {found['version']}")
            for name, data in found["files"].items():
                print(f"{len(data):8d}  {name}")
        elif len(args) == 2 and args[1] == "-":
            sys.stdout.buffer.write(pack(Path(args[0])))
        elif len(args) == 2:
            data = pack(Path(args[0]))
            Path(args[1]).parent.mkdir(parents=True, exist_ok=True)
            Path(args[1]).write_bytes(data)
            print(f"{len(data)} bytes")
        else:
            sys.exit(__doc__.strip().splitlines()[2].strip())
    except Refused as why:
        sys.exit(f"portal.py: {why}")


if __name__ == "__main__":
    main()
