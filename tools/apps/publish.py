#!/usr/bin/env python3
"""Publishes the official apps: their packages in store/ and sumios.json, which devices read.

    python tools/apps/publish.py                publishes every app whose version is new
    python tools/apps/publish.py --list         what is published and what waits
    python tools/apps/publish.py --check        what GitHub checks in every push
    python tools/apps/publish.py --check --tag  also that every app is published
    python tools/apps/publish.py --image        apps.bin for flash and optional-sd.zip for the card

Publishing checks the actual Xtensa compiler and binutils release.
The list, image and catalog checks run with Python alone.

Only `version` in apps/<id>/app.json is written by hand. The `category` there and the lists in
apps/shelves.json say where the Store shows an app. They go into the index without a new version.
A package is built once and never again:
store/<id>/<version>.app. An app with a Portal window also gets store/<id>/<version>.portal, made
once with the package by tools/apps/portal.py, and its size and SHA-256 under "portal". A version
whose package declares hosts for os_http has them and the fields of its account under "network", read
from the package. The index keeps, for each interface, the newest version built for it,
because a device takes the newest one it can run. Of each version it also records a hash of the
sources, so that a change to an app without a higher version is found.
"""

import argparse
import base64
import functools
import hashlib
import importlib.util
import json
import re
import struct
import sys
import tempfile
import zipfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
TOOLCHAIN = "esp-15.2.0_20251204"
NAME = "SumiOS"
# The file name of the index and the repository of the official source. Every path and address
# below is made from these two.
INDEX = "sumios.json"
REPOSITORY = "Arkazzae/SumiOS"
ADDRESS = f"https://raw.githubusercontent.com/{REPOSITORY}/HEAD/{INDEX}"  # What devices read.
FORMAT = 1
VERSION = re.compile(r"\d+\.\d+\.\d+(-[0-9A-Za-z.]+)?")
SUMMARY_MAX = 127  # Bytes, so that a device reads an entry into a small buffer.
# The packed icon of each version, so that one download shows the whole list: base64 in strings of
# at most 252 characters, which a device decodes one at a time, and at most ICON_MAX bytes.
ICON_MAX = 512
ICON_PIECE = 189
TEXT_MAX = 255  # Bytes of any string in the index, or a device refuses all of it.
# The shelves of the Store, in its order. The device and the Portal have a name for each, see
# LINK_CATEGORIES in components/shell/include/shell/link.h.
CATEGORIES = ("games", "emulators", "sound", "daily", "knowledge", "media", "servers", "tools")
SHELVES = "apps/shelves.json"  # What the Store shows first: "featured", and "new" with its release.
FEATURED_MAX = 8
# Number of entries in sdk/exports.h and the first release offering them, by interface.
# Append a boundary when a release extends the table even if the interface stays the same.
SINCE = {
    1: ((91, "0.1.0-alpha.1"),),
    2: ((100, "0.1.0-alpha.2"),),
    3: ((103, "0.1.0-alpha.3"),),
    4: ((140, "0.1.0-alpha.7"), (142, "0.1.0-alpha.9"), (150, "0.1.0-alpha.10"),
        (157, "0.1.0-alpha.12")),
}
TABLE = ("<!-- versions: made by tools/apps/publish.py -->", "<!-- end of versions -->")


def module(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded


build = module(HERE / "build.py")
extension = module(HERE / "portal.py")
declaration = module(HERE / "network.py")
COVER_BYTES = module(HERE / "cover.py").BYTES


class Refused(Exception):
    """A sentence that says what is wrong."""


def since(api, needs):
    """First release with this interface and enough SDK services for this package."""
    if api not in SINCE:
        raise Refused(f"interface {api} is not in SINCE in tools/apps/publish.py")
    for slots, version in SINCE[api]:
        if needs <= slots:
            return version
    raise Refused(f"no release in SINCE in tools/apps/publish.py has {needs} slots for interface {api}")


def compare(a, b):
    """As catalog_compare on the device: three numbers, then a version with a suffix before the
    same one without, then the dotted parts of the suffixes, numbers as numbers and before words,
    so that alpha.2 < alpha.10 < beta.1 < rc.1."""
    x, y = a.partition("-"), b.partition("-")
    numbers = [tuple(int(n) for n in v[0].split(".")) for v in (x, y)]
    if numbers[0] != numbers[1]:
        return -1 if numbers[0] < numbers[1] else 1
    if not x[2] or not y[2]:
        return (not x[2]) - (not y[2])
    key = [[(0, int(p), "") if p.isdigit() else (1, 0, p) for p in v[2].split(".")]
           for v in (x, y)]
    return (key[0] > key[1]) - (key[0] < key[1])


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def write(path, text):
    """Leaves the file alone when it says this already."""
    if not path.exists() or path.read_bytes() != text.encode():
        path.write_bytes(text.encode())


def apps(root):
    return sorted(p.parent for p in (root / "apps").glob("*/app.json"))


def category(info):
    """The shelf of the Store the app is on, or None for one that app.json does not name. A game and
    an emulator have theirs from their group."""
    group = info.get("group", "none")
    value = info.get("category", None if group == "none" else group)
    if value is not None and value not in CATEGORIES:
        raise Refused(f"the category is one of {', '.join(CATEGORIES)}")
    return value


def shelves(root, index):
    """What apps/shelves.json says, for the root of the index, after checking that each app is there."""
    path = root / SHELVES
    if not path.exists():
        return {}
    said = read_json(path)
    if set(said) != {"featured", "new"} or set(said["new"]) != {"version", "apps"}:
        raise Refused(f'{SHELVES} has "featured", and "new" with "version" and "apps"')
    known = {a["id"] for a in index["apps"]}
    for name, ids in (("featured", said["featured"]), ("new", said["new"]["apps"])):
        if len(set(ids)) != len(ids):
            raise Refused(f"{SHELVES} names an app twice in {name}")
        if set(ids) - known:
            raise Refused(f"{SHELVES} names {', '.join(sorted(set(ids) - known))}, which is not published")
    if len(said["featured"]) > FEATURED_MAX:
        raise Refused(f"{SHELVES} features more than {FEATURED_MAX} apps")
    if not VERSION.fullmatch(said["new"]["version"]):
        raise Refused(f"{SHELVES} has no version such as 0.1.0 in new")
    return {"featured": said["featured"], "new": {k: said["new"][k] for k in ("version", "apps")}}


def sources(folder, root):
    """Hash of what goes into the package: C files, headers, playlists, cartridges, texts, app.json without
    its version and its category, which only the index has, the icon, the cover and the files of the
    Portal window. Not test.c or the pictures. Not the SDK, its libc.c and app.ld, or
    the compiler: they are shared by every app, an old package keeps working without them, and an
    app that wants a change in them gets it with a higher version."""
    info = read_json(folder / "app.json")
    files = {p.name: p for p in folder.glob("*.[ch]") if p.name != "test.c"}
    if any(b'"../common/picker.h"' in p.read_bytes() for p in files.values()):
        files["../common/picker.h"] = folder.parent / "common/picker.h"
    if any(b'"../common/console.h"' in p.read_bytes() for p in files.values()):
        files["../common/console.h"] = folder.parent / "common/console.h"
    files.update((p.name, p) for p in folder.glob("*.m3u"))
    files.update((p.name, p) for p in folder.glob("*.p8"))
    if folder == root / "apps/browser":
        for src in ("common/ui.h", "reader/reader.h", "reader/picture.h",
                    "reader/files.c", "reader/zip.c", "reader/scale.c", "reader/jpeg.c", "reader/png.c"):
            files["../" + src] = folder.parent / src
    if folder == root / "apps/map":
        for src in ("components/update/src/json.c", "components/update/include/update/json.h"):
            files[src] = root / src
    core = build.own_component(folder, root)
    if core:
        files.update((p.relative_to(root).as_posix(), p) for p in core.rglob("*.[ch]"))
    files.update((f"text/{p.name}", p) for p in (folder / "text").glob("*.json"))
    if info.get("icon"):
        own = folder / info["icon"]
        files["icon"] = own if own.exists() else root / "brand" / "icons" / info["icon"]
    if info.get("cover"):
        files["cover"] = folder / info["cover"]
    if (folder / "portal").is_dir():
        files.update((f"portal/{p.name}", p) for p in (folder / "portal").iterdir()
                     if p.is_file() and not p.name.startswith("."))
    del info["version"]
    info.pop("category", None)
    h = hashlib.sha256(json.dumps(info, sort_keys=True, ensure_ascii=False).encode())
    for name in sorted(files):
        h.update(name.encode() + b"\0" + hashlib.sha256(files[name].read_bytes()).digest())
    return h.hexdigest()


def package(data, where):
    """What the header of a package says, after checking it as the device would."""
    if len(data) < build.NAMED.size:
        raise Refused(f"{where} is too short for a package")
    newer = struct.unpack_from("<H", data, 6)[0] >= build.HEADER.size
    (magic, form, header, size, crc, api, needs, _, icon, code, _, ident, name, version, group, names,
     *cover) = (build.HEADER if newer else build.NAMED).unpack_from(data)
    if magic != build.MAGIC or form != build.FORMAT or header < build.NAMED.size:
        raise Refused(f"{where} has no header of package format {build.FORMAT}")
    if size != len(data) or crc != zlib.crc32(data[build.CRC_END:]):
        raise Refused(f"{where} does not match the size or the checksum in its header")
    if cover and cover[0] and (cover[0] < header or cover[0] % 4 or
                               cover[0] + COVER_BYTES > code):
        raise Refused(f"{where} has a cover outside its place")
    if group >= len(build.GROUPS):
        raise Refused(f"{where} has an unknown group")
    others = {}
    while names:
        code, _, rest = data[names:].partition(b"\0")
        if not code:
            break
        text, _, _ = rest.partition(b"\0")
        others[code.decode()] = text.decode()
        names += len(code) + len(text) + 2
    text = [s.split(b"\0")[0].decode() for s in (ident, name, version)]
    return {"id": text[0], "name": text[1], "names": others, "group": build.GROUPS[group],
            "version": text[2], "api": api, "needs": needs, "size": size, "icon": icon_bytes(data, icon, where),
            "network": hosts_and_account(data, header, where)}


def hosts_and_account(data, header, where):
    """The hosts and the field list that a package declares, for the index. None without them."""
    at = build.WIDER.unpack_from(data)[-1] if header >= build.WIDER.size else 0
    if not at:
        return None
    try:
        network = declaration.unpack(data[at:]) if at >= header else {}
    except declaration.Refused as why:
        raise Refused(f"{where}: {why}")
    if not network:
        raise Refused(f"{where} has its network section outside its place")
    if network.get("web"):
        return network
    long = [host for host in network["hosts"] if len(host) > TEXT_MAX]
    if long:
        raise Refused(f"{where} has a host of {len(long[0])} bytes with its port, and the index "
                      f"takes {TEXT_MAX}")
    return {key: network[key] for key in ("hosts", "account") if key in network}


def icon_bytes(data, at, where):
    """The packed icon at offset `at`, 0 for none, to its end as a device finds it. The format is in
    components/gfx/include/gfx/path.h: a byte with the operation and a count, then the points."""
    start = at
    while at and at < len(data):
        op, count = data[at] >> 6, data[at] & 63
        at += 1
        if op == 0:
            if count:
                break
            if at - start > ICON_MAX:
                raise Refused(f"{where} has an icon of {at - start} bytes, the most is {ICON_MAX}")
            return data[start:at]
        if op == 1 and count != 1:
            break
        at += count * (0, 2, 2, 4)[op]
    if start:
        raise Refused(f"{where} has a broken icon")
    return b""


def icon_text(icon):
    return [base64.b64encode(icon[i:i + ICON_PIECE]).decode()
            for i in range(0, len(icon), ICON_PIECE)]


def load(root):
    path = root / INDEX
    return read_json(path) if path.exists() else {"format": FORMAT, "name": NAME, "apps": []}


def made(root, recorded):
    """The index as this tool writes it, from the packages in store/ and from what only the index
    records: the shelves, each app's summary, author and category, and the file and the sources of
    each version."""
    if recorded.get("format") != FORMAT:
        raise Refused(f"{INDEX} is not of format {FORMAT}")
    out = []
    for app in sorted(recorded["apps"], key=lambda a: a["id"]):
        versions = []
        for v in app["versions"]:
            file = f"store/{app['id']}/{v['version']}.app"
            if v["file"] != file:
                raise Refused(f"{app['id']} {v['version']} has to be in {file}")
            if not (root / file).is_file():
                raise Refused(f"{file} is missing")
            data = (root / file).read_bytes()
            head = package(data, file)
            if (head["id"], head["version"]) != (app["id"], v["version"]):
                raise Refused(f"{file} holds {head['id']} {head['version']}")
            digest = hashlib.sha256(data).hexdigest()
            if v.get("sha256", digest) != digest:
                raise Refused(f"{file} is not the {app['id']} {v['version']} that was published, "
                              "and a published version never changes")
            versions.append(dict(head, sha256=digest, file=file, icon=icon_text(head["icon"]),
                                 sources=v["sources"]))
            if not head["network"]:
                del versions[-1]["network"]
            if "portal" in v:
                versions[-1]["portal"] = window(root, app["id"], v)
        versions.sort(key=functools.cmp_to_key(lambda a, b: compare(a["version"], b["version"])),
                      reverse=True)
        kept = []
        for v in versions:
            # Keep the newest usable package for each SDK table length.
            if all(v["api"] != k["api"] or v["needs"] < k["needs"] for k in kept):
                kept.append(v)
        if not kept:
            continue
        newest = kept[0]
        out.append({"id": app["id"], "name": newest["name"], "names": newest["names"],
                    "summary": app["summary"],
                    **({"author": app["author"]} if "author" in app else {}), "group": newest["group"],
                    **({"category": app["category"]} if "category" in app else {}),
                    "versions": [{k: v[k] for k in ("version", "api", "needs", "size", "sha256", "file",
                                                     "icon", "sources", "network", "portal") if k in v}
                                 for v in kept]})
    return {"format": FORMAT, "name": NAME, **{k: recorded[k] for k in ("featured", "new") if k in recorded},
            "apps": out}


def window(root, ident, v):
    """The "portal" entry of a version: its extension's file, size and SHA-256, after checking
    the file as the device would."""
    file = f"store/{ident}/{v['version']}.portal"
    if v["portal"].get("file") != file:
        raise Refused(f"the Portal window of {ident} {v['version']} has to be in {file}")
    if not (root / file).is_file():
        raise Refused(f"{file} is missing")
    data = (root / file).read_bytes()
    try:
        found = extension.parse(data)
    except extension.Refused as why:
        raise Refused(f"{file}: {why}")
    if (found["id"], found["version"]) != (ident, v["version"]):
        raise Refused(f"{file} holds {found['id']} {found['version']}")
    digest = hashlib.sha256(data).hexdigest()
    if v["portal"].get("sha256", digest) != digest:
        raise Refused(f"{file} is not the one that was published, and a published version "
                      "never changes")
    return {"file": file, "size": len(data), "sha256": digest}


def text(index):
    return json.dumps(index, indent=2, ensure_ascii=False) + "\n"


def readme(root, index):
    """apps/README.md with the table of versions between its two marks."""
    path = root / "apps" / "README.md"
    old = path.read_text(encoding="utf-8")
    start, end = old.find(TABLE[0]), old.find(TABLE[1])
    if start < 0 or end < start:
        raise Refused(f"apps/README.md has no {TABLE[0]} and {TABLE[1]}")
    rows = [(a["id"], v["version"], v["api"], v["needs"])
            for a in index["apps"] for v in a["versions"]]
    lines = ["| App | Version | Interface | SumiOS since |", "| --- | --- | --- | --- |"]
    lines += [f"| `{i}` | {v} | {api} | {since(api, needs)} |" for i, v, api, needs in rows]
    table = "\n".join(lines) if rows else "Nothing is published yet."
    return path, old[:start + len(TABLE[0])] + f"\n{table}\n" + old[end:]


def state(folder, root, index):
    """The app's version in apps/ against the newest one published: "published", "new" or a
    sentence that says why it cannot stay as it is."""
    info = read_json(folder / "app.json")
    version = info["version"]
    if not VERSION.fullmatch(version):
        return info, f"{version!r} is not a version such as 1.2.0 or 1.2.0-beta.1"
    try:
        author, shelf = build.author(info), category(info)
    except (build.Refused, Refused) as why:
        return info, str(why)
    entry = next((a for a in index["apps"] if a["id"] == info["id"]), None)
    if not entry:
        return info, "new"
    newest = entry["versions"][0]
    order = compare(version, newest["version"])
    if order < 0:
        return info, f"{version} is lower than the published {newest['version']}"
    if order > 0:
        return info, "new"
    if newest["sources"] != sources(folder, root):
        return info, f"its sources changed since {version} was published, so the version goes up"
    if entry["summary"] != info["summary"]:
        return info, f"the summary in {INDEX} is not the one in app.json"
    if entry.get("author") != author:
        return info, f"the author in {INDEX} is not the one in app.json"
    if entry.get("category") != shelf:
        return info, f"the category in {INDEX} is not the one in app.json, run tools/apps/publish.py"
    return info, "published"


def files(root):
    store = root / "store"
    return {p.relative_to(root).as_posix() for p in store.rglob("*") if p.is_file()}


def current(root):
    """The index, after checking that it is exactly what this tool writes."""
    path = root / INDEX
    index = made(root, load(root))
    if path.exists() and path.read_bytes() != text(index).encode():
        raise Refused(f"{INDEX} is not what tools/apps/publish.py writes")
    named = named_files(index)
    if files(root) != named:
        stray = sorted(files(root) - named)
        raise Refused(f"store/ has files the index does not name: {', '.join(stray)}")
    return index


def named_files(index):
    """The files in store/ the index names: packages and Portal windows."""
    return ({v["file"] for a in index["apps"] for v in a["versions"]} |
            {v["portal"]["file"] for a in index["apps"] for v in a["versions"] if "portal" in v})


def check(root, tag):
    """Everything that can be checked without building. Returns the sentences that fail."""
    failed = []
    try:
        index = current(root)
        path, wanted = readme(root, index)
        if path.read_bytes() != wanted.encode():
            failed.append("the table in apps/README.md is not what tools/apps/publish.py writes")
        if {k: index[k] for k in ("featured", "new") if k in index} != shelves(root, index):
            failed.append(f"{INDEX} does not have the shelves of {SHELVES}, run tools/apps/publish.py")
    except Refused as why:
        return [str(why)]
    for folder in apps(root):
        info, now = state(folder, root, index)
        if now == "new" and tag:
            failed.append(f"{info['id']} {info['version']} is not published")
        elif now not in ("new", "published"):
            failed.append(f"{info['id']}: {now}")
    return failed


def check_toolchain():
    """Check the programs that actually build packages, including mixed PATHs."""
    for program in (build.CC, build.OBJDUMP):
        try:
            version = build.run([program, "--version"], program).partition("\n")[0]
        except OSError as error:
            raise Refused(f"need {program} from {TOOLCHAIN} on PATH: {error}") from error
        if f"(crosstool-NG {TOOLCHAIN})" not in version:
            raise Refused(f"expected {program} from {TOOLCHAIN}, got {version!r}")


def sort_out(root, index):
    """Puts every app on the shelf that its app.json names. No package has it, so it changes without
    a new version."""
    for folder in apps(root):
        info = read_json(folder / "app.json")
        for entry in index["apps"]:
            if entry["id"] == info["id"]:
                entry.pop("category", None)
                try:
                    shelf = category(info)
                except Refused as why:
                    raise Refused(f"{info['id']}: {why}")
                if shelf:
                    entry["category"] = shelf


def publish(root, make):
    """Builds every app whose version is new with `make(folder, out)`, which leaves out/<id>.app,
    and writes store/, sumios.json and the table. Returns a line for each app it published."""
    current(root)
    recorded = load(root)
    sort_out(root, recorded)
    index = made(root, recorded)
    waiting, refused = [], []
    for folder in apps(root):
        info, now = state(folder, root, index)
        if now == "new":
            waiting.append((folder, info))
        elif now != "published":
            refused.append(f"{info['id']}: {now}")
    for folder, info in waiting:
        if len(info["summary"].encode()) > SUMMARY_MAX:
            refused.append(f"{info['id']}: the summary has more than {SUMMARY_MAX} bytes")
    if refused:
        raise Refused("\n".join(refused))

    built = []
    with tempfile.TemporaryDirectory() as out:
        for folder, info in waiting:
            try:
                make(folder, Path(out))
            except build.Refused as why:
                raise Refused(f"{info['id']}: {why}")
            data = (Path(out) / f"{info['id']}.app").read_bytes()
            head = package(data, f"the package of {info['id']}")
            since(head["api"], head["needs"])
            window = None
            if (folder / "portal").is_dir():
                try:
                    window = extension.pack(folder)
                except extension.Refused as why:
                    raise Refused(f"{info['id']}: its Portal window: {why}")
            built.append((folder, info, data, head, window))

    lines = []
    for folder, info, data, head, window in built:
        file = f"store/{info['id']}/{info['version']}.app"
        (root / file).parent.mkdir(parents=True, exist_ok=True)
        with open(root / file, "xb") as f:  # A package is never made again.
            f.write(data)
        if window:
            with open(root / f"store/{info['id']}/{info['version']}.portal", "xb") as f:
                f.write(window)
        entry = next((a for a in recorded["apps"] if a["id"] == info["id"]), None)
        if not entry:
            entry = {"id": info["id"], "versions": []}
            recorded["apps"].append(entry)
        before = entry["versions"][0]["version"] if entry["versions"] else "new"
        entry["summary"] = info["summary"]
        entry.pop("author", None)
        if "author" in info:
            entry["author"] = info["author"]
        entry["versions"].insert(0, {"version": info["version"], "file": file,
                                     "sources": sources(folder, root)})
        if window:
            entry["versions"][0]["portal"] = {"file": f"store/{info['id']}/{info['version']}.portal"}
        lines.append(f"{info['id']}: {before} -> {info['version']}, interface {head['api']}, "
                     f"{head['size']} bytes")

    sort_out(root, recorded)
    for key in ("featured", "new"):
        recorded.pop(key, None)
    recorded.update(shelves(root, recorded))
    index = made(root, recorded)
    for gone in sorted(files(root) - named_files(index)):
        (root / gone).unlink()
        lines.append(f"{gone} is left out: a newer version has its interface")
    if not lines and (root / INDEX).exists() and (root / INDEX).read_bytes() != text(index).encode():
        lines.append(f"{INDEX} has the categories and shelves of now")
    write(root / INDEX, text(index))
    write(*readme(root, index))
    return lines


def listing(root):
    index = current(root)
    lines = [f"Devices read {ADDRESS}",
             f"{'app':<12}{'version':<16}{'interface':<11}{'SumiOS since':<16}{'bytes':>8}"]
    for a in index["apps"]:
        for v in a["versions"]:
            lines.append(f"{a['id']:<12}{v['version']:<16}{v['api']:<11}"
                         f"{since(v['api'], v['needs']):<16}{v['size']:>8}")
    for folder in apps(root):
        info, now = state(folder, root, index)
        if now == "new":
            lines.append(f"{info['id']} {info['version']} waits to be published")
        elif now != "published":
            lines.append(f"{info['id']}: {now}")
    return lines


def image(root, out, tag):
    """The image of the apps partition from the published packages. An app whose version is not
    published comes from out/<id>.app, which tools/apps/build.py made, unless this is a tag."""
    index = current(root)
    packages, lines = {}, []
    for folder in apps(root):
        info, now = state(folder, root, index)
        if now == "published":
            entry = next(a for a in index["apps"] if a["id"] == info["id"])
            packages[info["id"]] = (root / entry["versions"][0]["file"]).read_bytes()
            lines.append(f"{info['id']} {info['version']} from store/")
        elif tag:
            raise Refused(f"{info['id']} {info['version']} is not published"
                          if now == "new" else f"{info['id']}: {now}")
        else:
            data = (out / f"{info['id']}.app").read_bytes()
            if package(data, f"{info['id']}.app")["version"] != info["version"]:
                raise Refused(f"{out / info['id']}.app is not {info['version']}: build it again")
            packages[info["id"]] = data
            lines.append(f"{info['id']} {info['version']} built now, not published")
    out.mkdir(parents=True, exist_ok=True)
    chosen = build.starter(packages, root)
    (out / "apps.bin").write_bytes(build.image(chosen.values(), build.partition(root)[1]))
    # Match the Store's file names so it can also update or remove these copies.
    with zipfile.ZipFile(out / "optional-sd.zip", "w") as archive:
        for name, blob in packages.items():
            if name not in chosen:
                crc, = struct.unpack_from("<I", blob, 12)
                entry = zipfile.ZipInfo(f"apps/sumi-{name}-{crc:08x}.app")
                archive.writestr(entry, blob, compress_type=zipfile.ZIP_DEFLATED)
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    what = parser.add_mutually_exclusive_group()
    what.add_argument("--list", action="store_true")
    what.add_argument("--check", action="store_true")
    what.add_argument("--check-toolchain", action="store_true", help="verify the package build tools")
    what.add_argument("--image", action="store_true")
    parser.add_argument("--tag", action="store_true", help="every app has to be published")
    args = parser.parse_args()
    if args.tag and not (args.check or args.image):
        parser.error("--tag goes with --check or --image")
    try:
        if args.list:
            print("\n".join(listing(ROOT)))
        elif args.check:
            failed = check(ROOT, args.tag)
            if failed:
                sys.exit("\n".join(failed))
        elif args.image:
            print("\n".join(image(ROOT, build.OUT, args.tag)))
        elif args.check_toolchain:
            check_toolchain()
            print(TOOLCHAIN)
        else:
            check_toolchain()
            print("\n".join(publish(ROOT, build.build)) or "Nothing to publish.")
    except (Refused, build.Refused) as why:
        sys.exit(str(why))


if __name__ == "__main__":
    main()
