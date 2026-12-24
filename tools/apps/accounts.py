#!/usr/bin/env python3
"""The account form of the system's services, from their app.json, for the device.

    python3 tools/apps/accounts.py out.h

The Portal's table (tools/portal/pack.py) comes from the same `portal.account` and
`portal.examples` of the apps named in components/portal/extensions.json, so both forms have the same
fields. The package of an app does not carry them, which is why the firmware does.
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FIELD = re.compile(r"[a-z]{1,15}[?!]?")
FIELDS = 8  # As many as ACCOUNT_FIELDS in targets/s3/account.c has beside the name.


def service(ident, portal):
    """One row of the table, or an error that names the app."""
    fields = portal.get("account", "").split()
    names = [f.rstrip("?!") for f in fields]
    if not fields or len(fields) > FIELDS or len(set(names)) != len(names) or "name" in names or \
            not all(FIELD.fullmatch(f) for f in fields):
        raise ValueError(f"{ident}: account must have 1 to {FIELDS} different fields, not name")
    hints = ""
    for name, text in portal.get("examples", {}).items():
        if name not in names or not re.fullmatch(r"[^\x00-\x1f\"\\=]{1,64}", text):
            raise ValueError(f"{ident}: example {name} has no field or a character it must not have")
        hints += f"{name}={text}\\n"
    return f'    {{"{ident}", "{" ".join(fields)}", "{hints}"}},'


def table(root=ROOT):
    with open(os.path.join(root, "components", "portal", "extensions.json"), encoding="utf-8") as f:
        idents = json.load(f)
    rows = []
    for ident in idents:
        with open(os.path.join(root, "apps", ident, "app.json"), encoding="utf-8") as f:
            rows.append(service(ident, json.load(f).get("portal", {})))
    return "\n".join([
        "/* Made by tools/apps/accounts.py from apps/<id>/app.json. */",
        "static const struct {",
        "    char id[9];",
        "    const char *fields, *hints; /* As in app.json, and lines of name=example. */",
        "} account_services[] = {",
        *rows,
        "};",
        "",
    ])


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    try:
        text = table()
    except (OSError, ValueError) as e:
        sys.exit(f"accounts.py: {e}")
    os.makedirs(os.path.dirname(os.path.abspath(sys.argv[1])), exist_ok=True)
    with open(sys.argv[1], "w", encoding="utf-8") as f:
        f.write(text)
