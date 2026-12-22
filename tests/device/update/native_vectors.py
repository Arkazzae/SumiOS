"""Frozen public vectors. The disposable test signing key was never saved."""
import hashlib
import json
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[3]
TEST_KEY = bytes.fromhex(
    "0411c3e6d315c55944200eeedd2a6220e295e85bf939461bf46d410ef5ceb78e75"
    "e53cedc01454f53ee91408287c64c1d3e8101a493ee3b5c525ab302f4f1dfebb")
SIGNATURE = bytes.fromhex(
    "f2437bfcd45f08a045e8f2e3987278cdf7630be8849da90d6fad9f435e52cefa"
    "6aa00c0ffbbf5bf6a8fb228763e6afd2c7959f1d70348af4dc16fbf34348522f")


def fixture():
    # Deliberately nonbootable test pattern. The release description is at 0x20.
    body = bytearray((i * 73 + 29) & 255 for i in range(8493))
    body[0] = 0xe9
    struct.pack_into("<I", body, 32, 0xabcd5432)
    body[48:80] = b"1.2.3-rc.7".ljust(32, b"\0")
    metadata = dict(format=1, version="1.2.3-rc.7", board="cardputer-adv", api_min=1, api_max=3,
                    size=len(body), sha256=hashlib.sha256(body).hexdigest(),
                    url="https://example.invalid/fixture.bin")
    text = json.dumps(metadata, separators=(",", ":")).encode()
    signature = bytes([1, 2]) + SIGNATURE
    return (b"SUMIOSUP" + struct.pack("<IIII", 1, len(text), len(signature), len(body)) +
            text + signature + body)


def vector(name, raw):
    print(f"static const uint8_t {name}[] = {{")
    for start in range(0, len(raw), 16):
        print("    " + ", ".join(f"0x{v:02x}" for v in raw[start:start + 16]) + ",")
    print("};")


if __name__ == "__main__":
    if sys.argv[1:] == ["--key"]:
        print("#define SUMIOS_TEST_KEY " + ",".join(f"0x{v:02x}" for v in TEST_KEY))
    elif sys.argv[1:] == ["--file"]:
        sys.stdout.buffer.write(fixture())
    elif not sys.argv[1:]:
        vector("release_text", (ROOT / "tests/data/signed_list.json").read_bytes())
        vector("release_signature", (ROOT / "tests/data/signed_list.json.sig").read_bytes())
        vector("sample_update", fixture())
        # RFC 6979 A.2.5, message "sample" under P-256 and SHA-256.
        vector("sample_key", bytes.fromhex(
            "04" "60FED4BA255A9D31C961EB74C6356D68C049B8923B61FA6CE669622E60F29FB6"
            "7903FE1008B8BC99A41AE9E95628BC64F2F1B20C2D7E9F5177A3C294D4462299"))
        vector("sample_signature", bytes.fromhex(
            "EFD48B2AACB6A8FD1140DD9CD45E81D69D2C877B56AAF991C34D0EA84EAF3716"
            "F7CB1C942D657C41D436C7A1B6E29F65F3E900DBB9AFF4064DC4AB2F843ACDA8"))
        vector("group_order", bytes.fromhex(
            "FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551"))
        data = fixture()
        vector("hashes", b"".join(hashlib.sha256(data[:i]).digest() for i in range(131)))
    else:
        sys.exit("usage: native_vectors.py [--key | --file]")
