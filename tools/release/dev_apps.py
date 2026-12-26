"""Publish the dev Store with its own key, list and sequence, independent of releases."""
import argparse
from pathlib import Path

import apps_list as lists
from public_keys import source_keys

PUBLISHED = "updates/dev/sumios-apps.list"
PUBLIC = lists.ROOT / "targets/s3/update/dev_apps_key.h"


def publish(root, key=None):
    path = root / PUBLISHED
    keys = source_keys(PUBLIC)
    lists.whole_history(root)
    problems = lists.numbers(root, PUBLISHED)
    if problems:
        raise ValueError(", ".join(problems))
    sequence, previous = lists.current(path, keys)
    index = root / "sumios.json"
    packages = lists.from_index(index, root, whole=True)
    entries = lists.lineup(packages, previous or [], lists.withdrawals(index, root))
    if entries != previous:
        if key is None:
            raise ValueError("the dev list needs signing")
        data = lists.render(entries, sequence + 1)
        lists.write(path, data, key, keys)
        sequence, _ = lists.current(path, keys)
    print(f"Dev Store list {sequence}, {len(packages)} current packages.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--key", type=Path, help="update the list when needed, otherwise only check")
    args = parser.parse_args()
    publish(lists.ROOT, args.key)
