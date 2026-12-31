#!/usr/bin/env python3
"""Packs the portal's web front into one C source for the firmware.

    python3 tools/portal/pack.py [out.c]

Every file under components/portal/web/ is gzipped the same way each time (no time, no name, a
fixed level), so the source changes only when a file does. The table holds the path the browser
asks for, the content type, the gzipped bytes, their size and their ETag: the first 16 hex digits of
the SHA-256 of the gzipped bytes, quoted, as section 7 of the contract says.

/icons/<id>.svg is the colour icon of each app with a window, and /app-icons.json that of every app,
for the Store. Both come from components/ui/icons, but for the live screen. The English texts are inside i18n.js. The other languages of components/portal/text/languages.json
are files of their own, /text/<language>.json, and a browser loads the one it shows. Fails when what
one browser loads at the start, or the parts it fetches later with import(), pass their budgets.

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
TEXT = os.path.join(ROOT, "components", "portal", "text")
OUT = os.path.join(ROOT, "build", "portal", "portal_web.c")
BUDGET = 192 * 1024  # What the desktop starts with, in one language.
LATER_BUDGET = 128 * 1024  # What the page fetches with import() when a window opens, all windows together.
LEVEL = 9
CARRIED = os.path.join(ROOT, "components", "portal", "extensions.json")
# Ids the Portal's own windows use, and the words /api/service takes in the
# place of an id. A carried window never takes one. As RESERVED in web/ext-bridge.js.
CORE = {"screen", "files", "notes", "paint", "store", "settings", "terminal", "launcher",
        "calendar", "flashcards", "reader",
        "radio", "music", "recorder", "sushi", "poll", "cancel"}
EXTENSIONS_BUDGET = 64 * 1024  # The windows the firmware carries, all together.

TYPES = {
    ".wasm": "application/wasm",
    ".html": "text/html; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".svg": "image/svg+xml",
    ".woff2": "font/woff2",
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


def tool(*path):
    spec = importlib.util.spec_from_file_location(path[-1], os.path.join(ROOT, "tools", *path) + ".py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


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
        forms = tool("text", "make").forms_of(lang) | {"other"}  # Those of Intl.PluralRules.
        if value.keys() != forms or any(params(v) != params(value["other"]) for v in value.values()):
            raise ValueError(f"{lang}.{key}: check plural forms and placeholders")
        return "plural", params(value["other"])
    if isinstance(value, list) and value:
        return "array", [params(v) for v in value]
    return "text", params(value)


def read(name):
    with open(os.path.join(TEXT, name + ".json"), encoding="utf-8") as f:
        value = json.load(f, object_pairs_hook=unique)
    if not isinstance(value, dict) or not value:
        raise ValueError(f"{name}.json: expected a dictionary")
    return value


def small(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":"))


def dictionaries():
    texts = {lang: read(lang) for lang in read("languages")}
    en = texts["en"]
    for lang, own in texts.items():
        if own.keys() != en.keys():
            raise ValueError(f"{lang}.json: unmatched keys: {sorted(own.keys() ^ en.keys())}")
        for key in en:
            if signature(key, en[key], "en") != signature(key, own[key], lang):
                raise ValueError(f"{lang}.{key}: different type, placeholders or array length")
    return texts


def i18n(template):
    # The source import lets Node tests use the module directly.
    marker = "import { EN, LANGUAGES } from '../text/load.mjs'"
    if template.count(marker) != 1:
        raise ValueError("missing dictionary import in i18n.js")
    code = f"const EN = {small(dictionaries()['en'])}\nconst LANGUAGES = {small(read('languages'))}"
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
        table[ident] = {"account": portal.get("account", ""), "examples": portal.get("examples", {})}
    return template.replace(marker, "const SERVICES = " + small(table)).encode()


ICONS = "app-icons.json"
ART = os.path.join(ROOT, "components", "ui", "icons")


def app_icons():
    """The icon of each app in colour, for the Store, as components/ui draws it on the device."""
    icons = {}
    for ident in sorted(os.listdir(os.path.join(ROOT, "apps"))):
        path = os.path.join(ART, ident + ".svg")
        if os.path.exists(os.path.join(ROOT, "apps", ident, "app.json")) and os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                icons[ident] = f.read().strip()
    return small(icons).encode()


def window_icons():
    """The icons of the Portal's own windows and of the ones it carries. The live screen has its own in WEB."""
    with open(CARRIED, encoding="utf-8") as f:
        windows = CORE - {"screen", "launcher", "poll", "cancel"} | set(json.load(f))
    return [f"icons/{ident}.svg" for ident in sorted(windows)]


def served():
    """What the browser can ask for: the files of WEB, the icons of the windows and the apps, and the
    languages but English."""
    return files() + window_icons() + [ICONS] + [f"text/{lang}.json" for lang in sorted(read("languages")) if lang != "en"]


def content(rel):
    if rel == ICONS:
        return app_icons()
    if rel.startswith("text/"):
        return small(dictionaries()[rel[5:-5]]).encode()
    if rel in window_icons():
        with open(os.path.join(ART, rel[6:]), encoding="utf-8") as f:
            return f.read().strip().encode()
    with open(os.path.join(WEB, rel), "rb") as f:
        data = f.read()
    if rel == "store-package.js" and os.environ.get("S3_STORE_CHANNEL") == "dev":
        root = b"https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/"
        if data.count(root) != 1:
            raise ValueError("Missing Store source in store-package.js")
        return data.replace(root, root.replace(b"/HEAD/", b"/dev/"))
    made = {"i18n.js": i18n, "services.js": services}.get(rel)
    return made(data.decode()) if made else data


def later():
    """Scripts, and styles of the same name, that no browser fetches before a window asks for them,
    and the icons that only the Store shows."""
    static, dynamic = {}, set()
    for rel in files():
        if rel.endswith(".js"):
            code = content(rel).decode()
            static[rel] = set(re.findall(r"""(?:from|^import) '\./([^']+)'""", code, re.M))
            dynamic |= set(re.findall(r"""\bimport\('\./([^']+)'\)""", code))

    def reach(names):
        seen, left = set(), list(names)
        while left:
            name = left.pop()
            if name not in seen:
                seen.add(name)
                left += static[name]
        return seen

    # A worker starts from an address and not from an import, so it counts with the start.
    apart = reach(dynamic) - reach(static.keys() - reach(dynamic))
    index = content("index.html").decode()
    return apart | {ICONS} | {rel for rel in files() if rel.endswith(".css") and
                    rel[:-4] + ".js" in apart and "/" + rel not in index}


def extensions():
    """Id and gzipped files of each window the firmware carries, checked as the device reads them."""
    portal = tool("apps", "portal")
    with open(CARRIED, encoding="utf-8") as f:
        ids = json.load(f)
    if not isinstance(ids, list) or len(set(ids)) != len(ids) or len(ids) > 16:
        raise ValueError("extensions.json is a list of up to 16 different app ids")
    out = []
    for ident in ids:
        if not isinstance(ident, str) or not re.fullmatch("[a-z0-9-]{1,15}", ident) or ident in CORE:
            raise ValueError(f"{ident!r} cannot be the id of a carried window")
        try:
            data = portal.pack(os.path.join(ROOT, "apps", ident))
            found = portal.parse(data)
            if found["id"] != ident:
                raise ValueError(f"the window of {ident} is made for another id")
        except (OSError, portal.Refused) as why:
            raise ValueError(f"the window of {ident}: {why}")
        out.append((ident, found["files"]))
    return out


def array(name, data):
    rows = [", ".join(f"0x{b:02x}" for b in data[at:at + 16]) for at in range(0, len(data), 16)]
    return f"static const uint8_t {name}[{len(data)}] = {{\n    " + ",\n    ".join(rows) + ",\n};\n"


def main():
    if sys.argv[1:2] == ["--show"]:
        sys.stdout.buffer.write(content(sys.argv[2]))
        return
    out = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else OUT
    table, data, total, texts, apart, opened = [], [], 0, [0], later(), 0
    for i, rel in enumerate(served()):
        kind = TYPES.get(os.path.splitext(rel)[1].lower())
        if not kind:
            sys.exit(f"pack.py: no content type for {rel}")
        packed = gzip.compress(content(rel), compresslevel=LEVEL, mtime=0)
        etag = '"' + hashlib.sha256(packed).hexdigest()[:16] + '"'
        if rel.startswith("text/"):
            texts.append(len(packed))
        elif rel in apart:
            opened += len(packed)
        else:
            total += len(packed)
        print(f"{len(packed):8d}  {rel}")
        data.append(array(f"file_{i}", packed))
        table.append(f"    {{{c_string('/' + rel)}, {c_string(kind)}, file_{i}, {len(packed)}, {c_string(etag)}}},")
    most = total + max(texts)
    print(f"{total + opened + sum(texts):8d}  total, gzipped")
    print(f"{most:8d}  the most one browser loads at the start (budget {BUDGET})")
    print(f"{opened:8d}  fetched when a window opens (budget {LATER_BUDGET})")
    if most > BUDGET:
        sys.exit(f"pack.py: one browser starts with {most} bytes gzipped, over the budget of {BUDGET}")
    if opened > LATER_BUDGET:
        sys.exit(f"pack.py: windows fetch {opened} bytes gzipped, over the budget of {LATER_BUDGET}")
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
