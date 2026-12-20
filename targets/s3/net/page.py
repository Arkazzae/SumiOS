"""Embed a self-contained USB page and the CSP digest of its one script."""
import base64
import hashlib
import json
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
page = (here / "index.html").read_bytes().replace(b"\r\n", b"\n")
if page.count(b"<script>") != 1 or page.count(b"</script>") != 1 or b"\0" in page:
    raise ValueError("Expected one embedded script")
script = page.split(b"<script>")[1].split(b"</script>")[0]
digest = base64.b64encode(hashlib.sha256(script).digest()).decode()
version = (here.parents[2] / "version.txt").read_text().strip()
lines = [f'#define PAGE_DIGEST "{digest}"', f'#define PAGE_VERSION {json.dumps(version)}',
         'static const unsigned char page_html[] = {']
for i in range(0, len(page), 32):
    lines.append("    " + ",".join(str(x) for x in page[i:i + 32]) + ",")
lines.append("    0};")
Path(sys.argv[1]).write_text("\n".join(lines) + "\n", encoding="ascii")
