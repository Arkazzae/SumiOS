"""Build the same dev Store tables for host tests, without the cross-compiler."""
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "targets/s3/boot/catalog"))
import bind

apps = {a["id"]: (ROOT / a["versions"][0]["file"]).read_bytes()
        for a in json.loads((ROOT / "sumios.json").read_text())["apps"]}
rows = bind.known(apps)
bind.table(rows)
bind.dev_versions(apps, rows)
