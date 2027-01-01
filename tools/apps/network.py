#!/usr/bin/env python3
"""Checks and packs the `network` key of an app.json: the hosts an app may ask with os_http, the
fields of its account and the header the system adds.

    python tools/apps/network.py apps/example          the packed section as a C array

    "network": {"hosts": ["api.example.com", "{server}"],
                "account": "server token*",
                "auth": {"header": "Authorization", "value": "Bearer {token}",
                         "hosts": ["api.example.com"]}}

    "network": {"web": true}                    read any HTTPS site
    "network": {"web": true, "send": true}      and send forms and cookies

build.py puts the section into the package. The simulator and the tests take the C array.
targets/s3/svc/rules.h describes the section and reads it on the device.
"""

import json
import re
import sys
from pathlib import Path

HOSTS = FIELDS = 8
AUTH_TEXT = 192  # RULES_AUTH_TEXT
KEYS = {"hosts", "account", "auth"}
AUTH_KEYS = {"header", "value", "hosts"}
FIELD = re.compile(r"([a-z]{1,15})([?!*]{0,2})")
LABEL = r"[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?"
TOP = r"[a-z](?:[a-z0-9-]{0,61}[a-z0-9])?"  # Starts with a letter, so an IPv4 address never fits.
HOST = re.compile(rf"((?:{LABEL}\.)*{TOP})(?::([1-9][0-9]{{0,4}}))?")
SLOT = re.compile(r"\{([a-z]{1,15})(?:,([a-z]{1,15}):basic)?\}")
TOKEN = re.compile(r"[A-Za-z0-9!#$%&'*+.^_`|~-]+")
SECRET = {"password", "token"}
USED = {"name", "keep", "stored"}  # The Portal's form has these of its own.
RESERVED = {"accept-encoding", "connection", "content-length", "cookie", "expect", "host",
            "keep-alive", "te", "trailer", "transfer-encoding", "upgrade"}


class Refused(Exception):
    """A sentence that says why the key cannot be used."""


def known(what, value, keys):
    if not isinstance(value, dict):
        raise Refused(f"{what} has to be an object in {{ }}")
    if set(value) - keys:
        raise Refused(f"{what} has unknown keys: {', '.join(sorted(set(value) - keys))}")


def fields_of(account):
    """Name and marks of each field, in the order of the form."""
    if not isinstance(account, str):
        raise Refused('"account" is a field list such as "server user? token*"')
    fields = {}
    for spec in account.split(" "):
        match = FIELD.fullmatch(spec)
        if not match or match[2] not in ("", "?", "!", "*", "?*", "*?"):
            raise Refused(f'"{spec}" is not a field such as server, user?, token* or all!')
        name, marks = match[1], set(match[2])
        if name in USED:
            raise Refused(f'a field cannot be called "{name}"')
        if name in fields:
            raise Refused(f'the field "{name}" is there twice')
        if name in SECRET:
            if "!" in marks:
                raise Refused(f'"{name}" is always a secret and cannot be a yes or no')
            marks.add("*")
        fields[name] = "".join(mark for mark in "?!*" if mark in marks)
    if len(fields) > FIELDS:
        raise Refused(f'"account" has {len(fields)} fields, the most is {FIELDS}')
    return fields


def check_host(host, fields):
    if not isinstance(host, str):
        raise Refused('"hosts" is a list of texts such as "api.example.com"')
    slot = re.fullmatch(r"\{([a-z]{1,15})\}", host)
    if slot:
        if slot[1] not in fields:
            raise Refused(f'the host "{host}" needs a field "{slot[1]}" in "account"')
        if set(fields[slot[1]]) & {"*", "!"}:
            raise Refused(f'the host "{host}" cannot be a secret or a yes or no')
        return
    match = HOST.fullmatch(host)
    if not match or len(match[1]) > 253 or (match[2] and int(match[2]) > 65535):
        raise Refused(f'"{host}" is not a host such as api.example.com or api.example.com:8443. '
                      "It has no https://, no path, no * and no IP address, and is in lower case")


def host_list(what, hosts):
    if not isinstance(hosts, list) or not hosts:
        raise Refused(f'{what} is a list of at least one host')
    if len(hosts) > HOSTS:
        raise Refused(f"{what} has {len(hosts)} hosts, the most is {HOSTS}")
    if any(hosts.count(host) > 1 for host in hosts):
        raise Refused(f"{what} has a host twice")
    return hosts


def auth_line(auth, fields):
    header, value = auth.get("header"), auth.get("value")
    if not isinstance(header, str) or not TOKEN.fullmatch(header):
        raise Refused('"header" of "auth" is the name of a header, such as "Authorization"')
    if header.lower() in RESERVED or header.lower().startswith("proxy-"):
        raise Refused(f'"auth" cannot set the header {header}')
    if not isinstance(value, str) or not re.fullmatch(r"[ -~]+", value) or value != value.strip():
        raise Refused('"value" of "auth" is a text such as "Bearer {token}"')
    names = [name for match in SLOT.finditer(value) for name in match.groups() if name]
    if not names or re.search(r"[{}]", SLOT.sub("", value)):
        raise Refused('"value" of "auth" needs fields as {token} or {user,password:basic}')
    for name in names:
        if name not in fields:
            raise Refused(f'"value" of "auth" uses the field "{name}", which "account" does not have')
    line = f"{header}: {value}"
    if len(line) > AUTH_TEXT:
        raise Refused(f'"auth" takes {len(line)} bytes, the most is {AUTH_TEXT}')
    return line


def pack(info):
    """The section for what app.json says, empty without `network`."""
    if "network" not in info:
        return b""
    network = info["network"]
    # A separate, consent-only permission, never a wildcard inside a host list.
    # "send" is a word of its own: the owner reads it, and agreeing to "web" alone never covers it.
    if isinstance(network, dict) and "web" in network:
        if set(network) - {"web", "send"} or any(word is not True for word in network.values()):
            raise Refused('"web" goes alone or with "send", and both can only be true')
        return b"h*\0h+\0\0" if "send" in network else b"h*\0\0"
    known('"network"', network, KEYS)
    fields = fields_of(network["account"]) if "account" in network else {}
    hosts = host_list('"hosts"', network.get("hosts"))
    for host in hosts:
        check_host(host, fields)
    auth, allowed, line = network.get("auth"), [], ""
    if "auth" in network:
        known('"auth"', auth, AUTH_KEYS)
        line = auth_line(auth, fields)
        allowed = host_list('"hosts" of "auth"', auth["hosts"]) if "hosts" in auth else hosts
        for host in allowed:
            if host not in hosts:
                raise Refused(f'"auth" names the host {json.dumps(host)}, which "hosts" does not have')
    parts = [f"f{name}{marks}" for name, marks in fields.items()]
    parts += [("H" if host in allowed else "h") + host for host in hosts]
    if line:
        parts.append("a" + line)
    return b"".join(part.encode() + b"\0" for part in parts) + b"\0"


def unpack(section):
    """What app.json says for a section that starts `section`, the other way round. Refuses bytes
    that pack() would not have made."""
    for network in ({"web": True}, {"web": True, "send": True}):
        if section.startswith(pack({"network": network})):
            return network
    end = section.find(b"\0\0")
    parts = [part.decode("ascii", "replace") for part in section[:max(end, 0)].split(b"\0")]
    of = {letter: [part[1:] for part in parts if part[:1] == letter] for letter in "fhHa"}
    network = {"hosts": [part[1:] for part in parts if part[:1] in ("h", "H")]}
    if of["f"]:
        network["account"] = " ".join(of["f"])
    if of["a"]:
        header, _, value = of["a"][0].partition(": ")
        network["auth"] = {"header": header, "value": value, "hosts": of["H"]}
    if end < 0 or pack({"network": network}) != section[:end + 2]:
        raise Refused("the section is not one that tools/apps/network.py makes")
    return network


def c_array(section):
    """The section as C, or a lone end, which is no section."""
    return ("static const char app_network[] = {" +
            ", ".join(str(byte) for byte in section or b"\0") + "};\n")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = Path(sys.argv[1])
    path = path / "app.json" if path.is_dir() else path
    try:
        info = json.loads(path.read_text(encoding="utf-8"))
        sys.stdout.write(c_array(pack(info)))
    except (OSError, ValueError, Refused) as why:
        sys.exit(f"{path}: {why}")


if __name__ == "__main__":
    main()
