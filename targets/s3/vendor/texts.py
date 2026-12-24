"""The shell's texts with those that only the closed driver needs.

    python3 targets/s3/vendor/texts.py OUT    <code>.json files for tools/text/make.py
"""
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
SHELL = HERE.parents[2] / "components/shell/text"


def main(out):
    out.mkdir(parents=True, exist_ok=True)
    for path in sorted(SHELL.glob("*.json")):
        texts = json.loads(path.read_text(encoding="utf-8"))
        more = HERE / "text" / path.name
        ours = json.loads(more.read_text(encoding="utf-8")) if more.exists() else {}
        if texts.keys() & ours.keys():
            sys.exit(f"{more}: the shell has {', '.join(texts.keys() & ours.keys())} already")
        body = json.dumps(texts | ours, indent=2, ensure_ascii=False) + "\n"
        if not (out / path.name).exists() or (out / path.name).read_text(encoding="utf-8") != body:
            (out / path.name).write_text(body, encoding="utf-8")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(Path(sys.argv[1]))
