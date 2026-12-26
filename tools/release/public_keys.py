"""Read the public update keys without loading a signing implementation."""
from pathlib import Path
import re

SOURCE = Path(__file__).resolve().parents[2] / "components/update/include/update/keys.h"


def source_keys(source=SOURCE):
    """The public keys in the source by their number, None where there is none yet."""
    table = re.search(r"KEYS\[\]\[65\] = \{(.*?)^(#|\};)", source.read_text(), re.S | re.M)
    rows = re.findall(r"\{([^{}]*)\}", re.sub(r"/\*.*?\*/", "", table[1], flags=re.S))
    keys = []
    for row in rows:
        point = bytes(int(x, 0) for x in row.replace(",", " ").split())
        keys.append(point if len(point) == 65 and point[0] == 4 else None)
    return keys
