#!/usr/bin/env python3
"""Packs the portal's web front into one C source for the firmware.

    python3 tools/portal/pack.py [out.c]
    python3 tools/portal/pack.py --summaries store_summaries.h

Every file under components/portal/web/ is gzipped the same way each time (no time, no name, a
fixed level), so the source changes only when a file does. The table holds the path the browser
asks for, the content type, the gzipped bytes, their size and their ETag: the first 16 hex digits of
the SHA-256 of the gzipped bytes, quoted, as section 7 of the contract says. Fails when the bundle
passes the budget of the contract.

It also carries the windows of the services the firmware has, which their apps bring: each one an
extension file made by tools/apps/portal.py from apps/<id>/portal, for the ids in
components/portal/extensions.json, with the files windows share written once.
"""
import gzip
import hashlib
import importlib.util
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WEB = os.path.join(ROOT, "components", "portal", "web")
OUT = os.path.join(ROOT, "build", "portal", "portal_web.c")
BUDGET = 184 * 1024  # The desktop. The windows of the services are counted apart, below.
LEVEL = 9
CARRIED = os.path.join(ROOT, "components", "portal", "extensions.json")
# Ids the Portal's own windows use, and the words /api/service takes in the
# place of an id. A carried window never takes one. As RESERVED in web/ext-bridge.js.
CORE = {"screen", "files", "notes", "paint", "store", "settings", "terminal", "launcher",
        "poll", "cancel"}
EXTENSIONS_BUDGET = 64 * 1024  # The windows the firmware carries, all together.

TYPES = {
    ".wasm": "application/wasm",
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


def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result or key == "__proto__":
            raise ValueError(f"duplicate or reserved key {key}")
        result[key] = value
    return result


def signature(key, value, lang):
    """Match placeholders per array item and in every locale-specific plural form."""
    def params(text):
        if not isinstance(text, str) or not text.strip():
            raise ValueError(f"{lang}.{key}: expected a nonempty string")
        pattern = r"\{[a-zA-Z0-9_]+\}"
        if re.search(r"[{}]", re.sub(pattern, "", text)):
            raise ValueError(f"{lang}.{key}: malformed placeholder")
        return sorted(re.findall(pattern, text))

    if isinstance(value, dict):
        forms = {"one", "other"} if lang == "en" else {"one", "few", "many", "other"}
        if value.keys() != forms or any(params(v) != params(value["other"]) for v in value.values()):
            raise ValueError(f"{lang}.{key}: check plural forms and placeholders")
        return "plural", params(value["other"])
    if isinstance(value, list) and value:
        return "array", [params(v) for v in value]
    return "text", params(value)


def dictionaries():
    texts = {}
    for lang in ("pl", "en"):
        with open(os.path.join(WEB, "..", "text", lang + ".json"), encoding="utf-8") as f:
            texts[lang] = json.load(f, object_pairs_hook=unique)
        if not isinstance(texts[lang], dict) or not texts[lang]:
            raise ValueError(f"{lang}.json: expected a dictionary")
    pl, en = texts.values()
    if pl.keys() != en.keys():
        raise ValueError(f"unmatched keys: {sorted(pl.keys() ^ en.keys())}")
    for key in en:
        if signature(key, en[key], "en") != signature(key, pl[key], "pl"):
            raise ValueError(f"{key}: different types, placeholders or array lengths")
    return texts


def summaries(path):
    texts = dictionaries()
    rows = []
    for key, english in texts["en"].items():
        if not key.startswith("shopSummary_"):
            continue
        app = key[len("shopSummary_"):]
        fields = [app, english, texts["pl"][key]]
        if not re.fullmatch("[a-z0-9-]{1,15}", app) or any(
                not isinstance(s, str) or not s.isprintable() or len(s.encode()) > 127 for s in fields):
            raise ValueError(f"{key}: invalid id or summary over 127 bytes or containing controls")
        rows.append("    {" + ", ".join(c_string(s).replace("?", "\\?") for s in fields) + "},")
    if not rows:
        raise ValueError("missing Store summaries")
    with open(path, "w", encoding="utf-8") as f:
        f.write("/* Generated by tools/portal/pack.py from the Portal dictionaries. */\n"
                "static const struct { const char *id, *en, *pl; } store_summaries[] = {\n"
                + "\n".join(rows) + "\n};\n")


def i18n(template):
    # The source import lets Node tests use the module directly. The browser
    # receives both dictionaries here, with no further imports or requests.
    marker = "import { PL, EN } from '../text/load.mjs'"
    if template.count(marker) != 1:
        raise ValueError("missing dictionary import in i18n.js")
    texts = dictionaries()
    code = "\n".join(f"const {lang.upper()} = " + json.dumps(t, ensure_ascii=False, separators=(",", ":"))
                     for lang, t in texts.items())
    return template.replace(marker, code).encode()


def services(template):
    """The account form of each service, from its app.json, in the place of the import."""
    marker = "import { SERVICES } from '../text/services.mjs'"
    if template.count(marker) != 1:
        raise ValueError("missing table import in services.js")
    table = {}
    with open(CARRIED, encoding="utf-8") as f:
        ids = json.load(f)
    for ident in ids:
        with open(os.path.join(ROOT, "apps", ident, "app.json"), encoding="utf-8") as f:
            portal = json.load(f)["portal"]
        table[ident] = {"account": portal.get("account", ""), "examples": portal.get("examples", {}),
                        "help": portal.get("help", {})}
    return template.replace(marker, "const SERVICES = " + json.dumps(
        table, ensure_ascii=False, separators=(",", ":"))).encode()


def content(rel):
    with open(os.path.join(WEB, rel), "rb") as f:
        data = f.read()
    made = {"i18n.js": i18n, "services.js": services}.get(rel)
    return made(data.decode()) if made else data


def extensions():
    """Id and gzipped files of each window the firmware carries, checked as the device reads them."""
    spec = importlib.util.spec_from_file_location("portal", os.path.join(ROOT, "tools", "apps", "portal.py"))
    tool = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(tool)
    with open(CARRIED, encoding="utf-8") as f:
        ids = json.load(f)
    if not isinstance(ids, list) or len(set(ids)) != len(ids) or len(ids) > 16:
        raise ValueError("extensions.json is a list of up to 16 different app ids")
    out = []
    for ident in ids:
        if not isinstance(ident, str) or not re.fullmatch("[a-z0-9-]{1,15}", ident) or ident in CORE:
            raise ValueError(f"{ident!r} cannot be the id of a carried window")
        try:
            data = tool.pack(os.path.join(ROOT, "apps", ident))
            found = tool.parse(data)
            if found["id"] != ident:
                raise ValueError(f"the window of {ident} is made for another id")
        except (OSError, tool.Refused) as why:
            raise ValueError(f"the window of {ident}: {why}")
        out.append((ident, found["files"]))
    return out


def array(name, data):
    rows = [", ".join(f"0x{b:02x}" for b in data[at:at + 16]) for at in range(0, len(data), 16)]
    return f"static const uint8_t {name}[{len(data)}] = {{\n    " + ",\n    ".join(rows) + ",\n};\n"


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--summaries":
        summaries(sys.argv[2])
        return
    if sys.argv[1:] == ["--i18n"]:
        sys.stdout.buffer.write(content("i18n.js"))
        return
    out = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else OUT
    table, data, total = [], [], 0
    for i, rel in enumerate(files()):
        kind = TYPES.get(os.path.splitext(rel)[1].lower())
        if not kind:
            sys.exit(f"pack.py: no content type for {rel}")
        packed = gzip.compress(content(rel), compresslevel=LEVEL, mtime=0)
        etag = '"' + hashlib.sha256(packed).hexdigest()[:16] + '"'
        total += len(packed)
        print(f"{len(packed):8d}  {rel}")
        data.append(array(f"file_{i}", packed))
        table.append(f"    {{{c_string('/' + rel)}, {c_string(kind)}, file_{i}, {len(packed)}, {c_string(etag)}}},")
    print(f"{total:8d}  total, gzipped (budget {BUDGET})")
    if total > BUDGET:
        sys.exit(f"pack.py: the bundle is {total} bytes gzipped, over the budget of {BUDGET}")
    # The files windows share are the same bytes in each, and are written once.
    carried, lists, known, weight = [], [], {}, 0
    for i, (ident, held) in enumerate(extensions()):
        own = 0
        rows = []
        for name, packed in held.items():
            if packed not in known:
                known[packed] = f"extension_{len(known)}"
                data.append(array(known[packed], packed))
                own += len(packed)
            rows.append(f"    {{{c_string(name)}, {known[packed]}, {len(packed)}}},")
        weight += own
        print(f"{own:8d}  window of {ident}")
        lists.append(f"static const portal_extension_file_t files_of_{i}[{len(rows)}] = {{\n" + "\n".join(rows) + "\n};\n")
        carried.append(f"    {{{c_string(ident)}, files_of_{i}, {len(rows)}}},")
    print(f"{weight:8d}  carried windows, shared files once (budget {EXTENSIONS_BUDGET})")
    if weight > EXTENSIONS_BUDGET:
        sys.exit(f"pack.py: the carried windows have {weight} bytes, over the budget of {EXTENSIONS_BUDGET}")
    source = (
        "/* Made by tools/portal/pack.py from components/portal/web. Do not edit. */\n"
        "#include \"portal/web.h\"\n\n"
        + "\n".join(data)
        + f"\nconst portal_web_file_t portal_web_files[{len(table)}] = {{\n"
        + "\n".join(table)
        + "\n};\n"
        + f"const size_t portal_web_count = {len(table)};\n"
        + "\n" + "\n".join(lists)
        # An empty list still needs a size of at least one for C.
        + f"\nconst portal_extension_t portal_extensions[{max(len(carried), 1)}] = {{\n"
        + ("\n".join(carried) or "    {0},") + "\n};\n"
        + f"const size_t portal_extension_count = {len(carried)};\n"
    )
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as f:
        f.write(source)


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        sys.exit(f"pack.py: {error}")
