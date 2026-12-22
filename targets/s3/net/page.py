"""Build the self-contained USB page and embed it with the CSP digest of its one script.

index.html is the page. The form for accounts is the full Portal's own file, with the texts and
the fields it needs, in place of the line that names it."""
import base64
import hashlib
import json
from pathlib import Path
import re
import sys

here = Path(__file__).resolve().parent
root = here.parents[2]
portal = root / "components/portal"


def read(path):
    return path.read_text(encoding="utf-8").replace("\r\n", "\n")


def plain(source):
    """A module's code for a page with one script."""
    source = re.sub(r"^import .*\n", "", source, flags=re.M)
    source = re.sub(r"^\s*//.*\n", "", source, flags=re.M)
    return re.sub(r"^export ", "", source, flags=re.M).strip()


def services():
    """The fields and the help of the services that have a form, from their app.json."""
    found = {}
    for name in json.loads(read(portal / "extensions.json")):
        declared = json.loads(read(root / "apps" / name / "app.json"))["portal"]
        found[name] = {key: declared[key] for key in ("account", "examples", "help") if key in declared}
    return found


def bundle(script):
    helper = re.search(r"^export function h\(.*?^}\n", read(portal / "web/dom.js"), re.M | re.S)
    form = plain(read(portal / "web/account-form.js"))
    texts = [json.loads(read(portal / "text" / f"{lang}.json")) for lang in ("en", "pl")]
    keys = {key for key in texts[0] if key.startswith("netField_")}
    keys.update(key for key in re.findall(r"'(\w+)'", form + script)
                if key in texts[0] and re.match("net|save$|cancel$", key))
    text = {key: [language[key] for language in texts] for key in sorted(keys)}
    dump = lambda value: json.dumps(value, ensure_ascii=False, separators=(",", ":"))
    return "\n".join([
        f"const TEXT={dump(text)};", f"const SERVICES={dump(services())};",
        "const t=(key,vars={})=>(TEXT[key]||[key,key])[pl?1:0].replace(/\\{(\\w+)\\}/g,(_,k)=>vars[k]??'');",
        plain(helper[0]), form])


def build():
    page = read(here / "index.html")
    mark = "/* account-form.js */"
    if page.count("<script>") != 1 or page.count("</script>") != 1 or page.count(mark) != 1:
        raise ValueError("Expected one embedded script and one place for the form")
    page = page.replace(mark, bundle(page.split("<script>")[1]))
    if "\0" in page or page.count("</script>") != 1 or re.search(r"^\s*(import|export) ", page, re.M):
        raise ValueError("The form does not fit into one script")
    return page.encode()


def digest(page):
    script = page.split(b"<script>")[1].split(b"</script>")[0]
    return base64.b64encode(hashlib.sha256(script).digest()).decode()


def main():
    page = build()
    version = read(root / "version.txt").strip()
    lines = [f'#define PAGE_DIGEST "{digest(page)}"', f'#define PAGE_VERSION {json.dumps(version)}',
             'static const unsigned char page_html[] = {']
    for i in range(0, len(page), 32):
        lines.append("    " + ",".join(str(x) for x in page[i:i + 32]) + ",")
    lines.append("    0};")
    Path(sys.argv[1]).write_text("\n".join(lines) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
