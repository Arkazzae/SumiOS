"""Signed lists of official packages for the native verifier tests.

    python vectors.py <folder>

Makes a disposable P-256 key and a second, foreign one in <folder>, signs
lists made by tools/release/apps_list.py and changed copies of them with
the openssl command. Writes vectors.h with the lists and their signatures,
and key.h with SUMIOS_TEST_KEY, which only test builds trust. Nothing here is ever
committed or used for a release.
"""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/release"))
from apps_list import MAX, from_index, render  # noqa: E402
from public_keys import source_keys  # noqa: E402


def openssl(*args, data=None):
    return subprocess.run(["openssl", *args], input=data, check=True, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE).stdout


def make_key(path):
    path.write_bytes(openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout"))
    path.chmod(0o600)
    point = openssl("ec", "-in", str(path), "-pubout", "-outform", "DER")[-65:]
    if len(point) != 65 or point[0] != 4 or point in source_keys():
        raise ValueError("Unexpected test key")
    return point


def integers(der):
    """r and s of a DER ECDSA signature."""
    if der[0] != 0x30:
        raise ValueError("Not a DER signature")
    at, values = 2 if der[1] < 0x80 else 3, []
    for _ in range(2):
        if der[at] != 2:
            raise ValueError("Not a DER signature")
        n = der[at + 1]
        values.append(int.from_bytes(der[at + 2:at + 2 + n], "big"))
        at += 2 + n
    return values


def sign(key, data, slot):
    r, s = integers(openssl("dgst", "-sha256", "-sign", str(key), data=data))
    return bytes([1, slot]) + r.to_bytes(32, "big") + s.to_bytes(32, "big")


def upper_hex(data):
    """The last letter of the last SHA-256 in upper case."""
    at = len(data) - 2
    while not 0x61 <= data[at] <= 0x66:
        at -= 1
    return data[:at] + bytes([data[at] - 32]) + data[at + 1:]


def vector(out, name, raw):
    out.append(f"static const uint8_t {name}[] = {{")
    for start in range(0, len(raw), 16):
        out.append("    " + ", ".join(f"0x{v:02x}" for v in raw[start:start + 16]) + ",")
    if not raw:
        out.append("    0")
    out.append("};")


def main():
    folder = Path(sys.argv[1])
    folder.mkdir(parents=True, exist_ok=True)
    key, foreign = folder / "key.pem", folder / "foreign.pem"
    point = make_key(key)
    make_key(foreign)
    slot = len(source_keys())  # SUMIOS_TEST_KEY follows the keys of the source.

    entries = from_index()
    app = entries[0]
    portal = ("portal", app[1], app[2], 4096, "ab" * 32)
    first = render(entries, 5)
    second = render(entries + [portal], 6)
    # The changed copies are of a short list: the whole one grows with every app, and the board's
    # test holds all of this in 64 KB.
    short = render(entries[:4], 5)
    lines = short.split(b"\n")
    body = b"\n".join(lines[1:])
    long_id = ("app", "a" * 16, "1.0.0", 1, "cd" * 32)
    big = [("app", f"x{i:03d}", "1.0.0", 100 + i, f"{i:064x}") for i in range(100)]

    # Signed by the test key, so only the grammar may refuse them.
    malformed = {
        "crlf": short.replace(b"\n", b"\r\n"),
        "trailing_space": short.replace(b"\n", b" \n", 2),
        "header_space": short.replace(b"\n", b" \n", 1),
        "duplicate": b"\n".join(lines[:2] + lines[1:]),
        "same_version": b"\n".join(lines[:2] + [lines[1][:-64] + b"0" * 64] + lines[2:]),
        "unsorted": b"\n".join([lines[0], lines[2], lines[1]] + lines[3:]),
        "long_id": short + " ".join(map(str, long_id)).encode() + b"\n",
        "long_list": b"sumios-apps 1 5\n" + b"".join(
            " ".join(map(str, e)).encode() + b"\n" for e in big),
        "uppercase_hex": upper_hex(short),
        "truncated": short[:-1],
        "empty_line": short + b"\n",
        "leading_zero": b"sumios-apps 1 05\n" + body,
        "zero": b"sumios-apps 1 0\n" + body,
        "too_large": b"sumios-apps 1 4294967296\n" + body,
        "other_format": b"sumios-apps 2 5\n" + body,
        "other_kind": short + b"apps zz 1.0.0 1 " + b"ef" * 32 + b"\n",
        "update_list": (ROOT / "tests/data/signed_list.json").read_bytes(),
    }
    if len(malformed["long_list"]) <= MAX:
        raise ValueError("The long list fits")

    (folder / "key.h").write_text("#define SUMIOS_TEST_KEY " + ",".join(map(str, point)) + "\n")
    out = ["/* Made by tests/device/official/vectors.py. */", f"enum {{ TEST_SLOT = {slot} }};"]
    named = {
        "first": first, "second": second, "older": render(entries[1:], 4),
        "conflict": render(entries[1:], 5), "newest": render(entries[2:], 7),
    }
    for name, data in named.items():
        vector(out, f"{name}_list", data)
        vector(out, f"{name}_sig", sign(key, data, slot))
    vector(out, "foreign_sig", sign(foreign, second, slot))
    vector(out, "spare_sig", sign(key, second, 1))
    vector(out, "update_sig", sign(key, malformed["update_list"], slot))
    vector(out, "app_sha", bytes.fromhex(app[4]))
    out.append(f"enum {{ APP_SIZE = {app[3]} }};")
    out.append(f'#define APP_ID "{app[1]}"')
    vector(out, "portal_sha", bytes.fromhex(portal[4]))
    out.append("typedef struct { const char *name; const uint8_t *list; unsigned n; "
               "const uint8_t *sig; } malformed_t;")
    for name, data in malformed.items():
        vector(out, f"bad_{name}", data)
        vector(out, f"bad_{name}_sig", sign(key, data, slot))
    out.append("static const malformed_t malformed[] = {")
    for name in malformed:
        out.append(f'    {{"{name}", bad_{name}, sizeof bad_{name}, bad_{name}_sig}},')
    out.append("};")
    (folder / "vectors.h").write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
