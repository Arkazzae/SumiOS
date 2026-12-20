"""Deterministic USB fixtures for the host screen and scripted Xtensa test."""
import hashlib
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/portal_usb"))
from transfer import packet, fingerprint, PUT, APP, DATA, FINISH, CHUNK


def array(name, data):
    print(f"static const uint8_t {name}[] = {{")
    for pos in range(0, len(data), 24):
        print("    " + ", ".join(map(str, data[pos:pos+24])) + ",")
    print("};")


def vectors(path):
    nonce = bytes(range(16))
    print("#ifdef HOST")
    name = "/dokumenty/Światła uliczne i cień.txt".encode()
    offer = packet(PUT, 12345, nonce + hashlib.sha256(bytes(12345)).digest() + name)
    array("sample", offer)
    print("#else")
    data = path.read_bytes()
    size = len(data)
    digest = hashlib.sha256(data).digest()
    offer = packet(APP, size, nonce + digest + b"level")
    requests = bytearray(offer)
    replies = bytearray(packet(APP | 128, size))
    for pos in range(0, size, CHUNK):
        part = data[pos:pos+CHUNK]
        requests += packet(DATA, pos, part)
        replies += packet(DATA | 128, pos + len(part))
    requests += packet(FINISH, size)
    replies += packet(FINISH | 128, size, digest)
    array("requests", requests)
    array("replies", replies)
    array("declined", packet(255, 2))
    print("#endif")
    # The host and Xtensa fixtures use different offers.
    print(f'#define APP_CODE "{fingerprint(offer)}"')


if __name__ == "__main__":
    vectors(Path(sys.argv[1]))
