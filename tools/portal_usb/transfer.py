"""Single local transfer to an open native SumiOS USB screen. No resets."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import secrets
import stat
import struct
import sys
import tempfile
import time
import zlib

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
from s3_serial import claim

HEAD = struct.Struct("<4sBIH")
CRC = struct.Struct("<I")
CHUNK = 1024
PUT, GET, APP, DATA, PULL, FINISH = range(1, 7)
ERRORS = {
    1: "Frame rejected", 2: "Declined on device", 3: "Device timed out",
    4: "Private or invalid name", 5: "Card I/O failed", 6: "Destination exists",
    7: "File digest mismatch", 8: "Package does not match this build or slot",
}


def packet(op, offset, payload=b""):
    if len(payload) > CHUNK or not 0 <= offset <= 0xffffffff:
        raise ValueError("Invalid packet size or position")
    body = HEAD.pack(b"SFT1", op, offset, len(payload)) + payload
    return body + CRC.pack(zlib.crc32(body))


def fingerprint(raw):
    return f"{int.from_bytes(hashlib.sha256(raw[:-4]).digest()[:4], 'little') % 1000000:06d}"


def exact(port, size, deadline):
    data = bytearray()
    while len(data) < size:
        if time.monotonic() >= deadline:
            raise TimeoutError("No complete reply. Check the USB screen and cable.")
        data += port.read(size - len(data))
    return bytes(data)


def exchange(port, op, offset, payload=b"", *, offer=False):
    request = packet(op, offset, payload)
    if offer:
        print("Match this code on the Cardputer and press Enter there:", fingerprint(request),
              flush=True)
    if port.write(request) != len(request):
        raise OSError("Short write")
    deadline = time.monotonic() + (65 if offer else 15)
    header = exact(port, HEAD.size, deadline)
    magic, reply, at, n = HEAD.unpack(header)
    if magic != b"SFT1" or n > CHUNK:
        raise ValueError("Unexpected USB protocol")
    body = exact(port, n, deadline)
    if exact(port, 4, deadline) != CRC.pack(zlib.crc32(header + body)):
        raise ValueError("USB checksum mismatch")
    if reply == 255:
        raise ValueError(ERRORS.get(at, "Device refused the request"))
    if reply != (op | 128):
        raise ValueError("Unexpected reply")
    return at, body


def offer(port, op, size, digest, name):
    encoded = name.encode("utf-8")
    if not 1 <= len(encoded) <= 255 or b"\x00" in encoded:
        raise ValueError("Invalid remote name")
    length, reply = exchange(port, op, size, secrets.token_bytes(16) + digest + encoded, offer=True)
    if reply or (op != GET and length != size):
        raise ValueError("Unexpected transfer size")
    return length


def finish(port, size, digest):
    if exchange(port, FINISH, size) != (size, digest):
        raise ValueError("Final digest or size mismatch")


def package(source, size):
    from apps.build import HEADER, MAGIC, FORMAT, PAGE
    source.seek(0)
    if not HEADER.size <= size <= PAGE:
        raise ValueError("Expected a single-page app")
    values = HEADER.unpack(source.read(HEADER.size))
    name = values[11].rstrip(b"\0")
    if values[:4] != (MAGIC, FORMAT, HEADER.size, size) or not re.fullmatch(rb"[a-z]+", name):
        raise ValueError("Expected a native package header")
    return name.decode("ascii")


def upload(port, path, remote=None):
    with path.open("rb") as source:
        info = os.fstat(source.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_size > 0xffffffff:
            raise ValueError("Expected a regular file within FAT size limits")
        size = info.st_size
        op = PUT if remote is not None else APP
        if op == APP:
            remote = package(source, size)
            source.seek(0)
        sha = hashlib.sha256()
        for block in iter(lambda: source.read(65536), b""):
            sha.update(block)
        source.seek(0)
        offer(port, op, size, sha.digest(), remote)
        pos = 0
        while pos < size:
            block = source.read(min(CHUNK, size - pos))
            if not block or exchange(port, DATA, pos, block) != (pos + len(block), b""):
                raise ValueError("Short file or invalid acknowledgement")
            pos += len(block)
        finish(port, size, sha.digest())
        return pos


def download(port, remote, path):
    if os.path.lexists(path):
        raise FileExistsError(path)
    size = offer(port, GET, 0, bytes(32), remote)
    sha = hashlib.sha256()
    pos = 0
    # Link only after verification. An existing name, including a symlink,
    # always wins even if created while the transfer is running.
    with tempfile.NamedTemporaryFile(dir=path.parent) as tmp:
        while pos < size:
            at, data = exchange(port, PULL, pos)
            if not data or at != pos + len(data) or at > size:
                raise ValueError("Unexpected read position")
            tmp.write(data)
            sha.update(data)
            pos = at
        finish(port, size, sha.digest())
        tmp.flush()
        os.fsync(tmp.fileno())
        os.link(tmp.name, path)
    return pos


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    sub = parser.add_subparsers(dest="action", required=True)
    put = sub.add_parser("put", help="create a new file on the card")
    put.add_argument("source", type=Path)
    put.add_argument("remote")
    get = sub.add_parser("get", help="download to a new local file")
    get.add_argument("remote")
    get.add_argument("output", type=Path)
    app = sub.add_parser("app", help="install a package pinned by this firmware")
    app.add_argument("source", type=Path)
    args = parser.parse_args()
    import serial
    with claim(args.port):
        line = serial.Serial(baudrate=115200, timeout=0.1, write_timeout=5)
        line.port = args.port
        line.dtr = line.rts = False
        with line:
            line.reset_input_buffer()
            if args.action == "get":
                n = download(line, args.remote, args.output)
            else:
                n = upload(line, args.source, getattr(args, "remote", None))
    print(f"Verified {n} bytes")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        sys.exit(f"Transfer stopped. {error}")
