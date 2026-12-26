"""Prepare just the changed app manifests for the dev Store workflow."""
import json
import re
import sys

import publish


def next_version(version):
    """Increment a stable patch, or the counter of a prerelease on its own track."""
    counter = re.search(r"(?<=[.-])\d+$", version)
    if not counter:
        return version + ".1"
    return version[:counter.start()] + str(int(counter[0]) + 1)


def bumped(path, info):
    old = info["version"]
    new = next_version(old)
    if len(new.encode()) > 15:
        raise publish.Refused(f"{path}: choose a higher version that fits in 15 bytes")
    # Keep the author's formatting, including compact translations and portal settings.
    pattern = r'("version"\s*:\s*")' + re.escape(old) + '"'
    text, count = re.subn(pattern, lambda m: m[1] + new + '"', path.read_text(encoding="utf-8"))
    if count != 1 or json.loads(text) != dict(info, version=new):
        raise publish.Refused(f"{path}: cannot update the version unambiguously")
    return text


def prepare(root):
    """Compare every app with its last publication, even after several pushes."""
    index = publish.current(root)
    latest = {a["id"]: a["versions"][0] for a in index["apps"]}
    edits, waiting, seen = {}, [], set()
    for folder in publish.apps(root):
        info, state = publish.state(folder, root, index)
        ident = info["id"]
        if ident in seen:
            raise publish.Refused(f"{ident}: duplicate app id")
        seen.add(ident)
        if state == "published":
            continue
        if state != "new":
            old = latest.get(ident)
            if not old or old["version"] != info["version"] or old["sources"] == publish.sources(folder, root):
                raise publish.Refused(f"{ident}: {state}")
            path = folder / "app.json"
            edits[path] = bumped(path, info)
        waiting.append(ident)
    for path, text in edits.items():
        publish.write(path, text)
    return waiting


if __name__ == "__main__":
    try:
        waiting = prepare(publish.ROOT)
    except publish.Refused as error:
        sys.exit(str(error))
    print("build=yes" if waiting else "build=no")
