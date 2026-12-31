"""Embed the Wasm UI, unsigned feed and report for a completely offline preview."""
from base64 import b64encode
from html import escape
import json
from pathlib import Path
import re
import os

root = Path(__file__).resolve().parents[1]
def read(name):
    return (root/name).read_text(encoding="utf-8")

def data(path):
    return json.dumps(json.loads(read(path)), ensure_ascii=True).replace("<", "\\u003c")

project = Path(os.environ.get("SUMIOS_ROOT", root.parents[1])).resolve()
card = (project/"brand/icons/card.svg").read_text().strip()
parts = {
    "BRAND": b64encode((project/"brand/wordmark-white.svg").read_bytes()).decode(),
    "ICON": b64encode(card.encode()).decode(),
    "CARD": card.replace("<svg ", '<svg aria-hidden="true" '),
    "CSS":read("ui/page.css"), "MODEL":read("ui/model.js"), "MAIN":read("ui/main.js"),
    "WASM":b64encode((root/"private/screen.wasm").read_bytes()).decode(),
    "REPORT":data("report.json"), "CATALOG":data("catalog.json"),
    "LICENSE":escape(read("LICENSE")+"\n"+read("Inter-OFL.txt"))
}
text = re.sub(r"@@([A-Z]+)@@", lambda m:parts[m[1]], read("ui/page.html"))
(root/"index.html").write_text(text, encoding="utf-8")
