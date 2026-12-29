#!/usr/bin/env python3
"""Checks and packs the `opens` key of an app.json: the endings of the files an app opens when the
owner chooses one in another app.

    "opens": ["epub", "txt"]

build.py puts the section into the package, sdk/package.h describes it, and openers.py makes the
system's table of the project's own apps from the same key.
"""

import re

ENDINGS = 8  # OS_OPENS_MAX
ENDING = re.compile(r"[a-z0-9]{1,4}")  # OS_ENDING_MAX


class Refused(Exception):
    """A sentence that says why the key cannot be used."""


def endings(info):
    """The endings in the order of app.json, none without `opens`."""
    if "opens" not in info:
        return []
    listed = info["opens"]
    if not isinstance(listed, list) or not listed:
        raise Refused('it is a list of at least one ending, such as ["epub", "txt"]')
    if len(listed) > ENDINGS:
        raise Refused(f"it has {len(listed)} endings, the most is {ENDINGS}")
    for ending in listed:
        if not isinstance(ending, str) or not ENDING.fullmatch(ending):
            raise Refused(f"{ending!r} is not an ending such as epub: 1 to 4 lower case letters "
                          "and digits, without the dot")
    if len(set(listed)) != len(listed):
        raise Refused("it has an ending twice")
    return listed


def pack(info):
    """The section for what app.json says, empty without `opens`."""
    listed = endings(info)
    return b"".join(ending.encode() + b"\0" for ending in listed) + b"\0" if listed else b""
