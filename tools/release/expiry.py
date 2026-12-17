#!/usr/bin/env python3
"""Fails when a list of updates in updates/ expires within some days, 30 unless given.

    python tools/release/expiry.py [days]

Devices stop believing a list once it expires, so it has to be signed again before then:
python tools/release/sign.py --renew. With no list published there is nothing to check.
"""

import json
import sys
import time
from pathlib import Path

CHANNELS = Path(__file__).resolve().parents[2] / "updates"


def main():
    days = int(sys.argv[1]) if len(sys.argv) > 1 else 30
    soon = time.time() + days * 86400
    late = 0
    for path in sorted(CHANNELS.glob("*.json")):
        expires = json.loads(path.read_text()).get("expires", 0)
        when = time.strftime("%Y-%m-%d", time.gmtime(expires))
        ok = isinstance(expires, int) and expires > soon
        late += not ok
        print(f"{path.name}: expires {when}" + ("" if ok else f", within {days} days: renew it"))
    sys.exit(late)


if __name__ == "__main__":
    main()
