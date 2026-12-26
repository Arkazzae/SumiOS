"""Pack the same classic icons for test_launcher as for the installed apps."""
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/apps"))
import build


def entry(identifier, label, icon):
    data = ",".join(map(str, icon))
    print(f'    {{{json.dumps(identifier)}, {json.dumps(label, ensure_ascii=False)}, '
          f'(const uint8_t[]){{{data}}}}},')


for manifest in sorted((ROOT / "apps").glob("*/app.json")):
    folder = manifest.parent
    app = build.about(folder)
    entry(app["id"], app.get("names", {}).get("pl", app["name"]),
          build.icon_bytes(folder, app["icon"]))

for key, title in (("games", "Gry"), ("emulators", "Emulatory"),
                   ("store", "Sklep"), ("settings", "Ustawienia")):
    entry("@" + key, title, build.icon_bytes(ROOT / "brand/icons", key + ".svg"))
