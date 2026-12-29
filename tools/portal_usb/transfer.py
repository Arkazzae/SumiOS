"""Single local transfer to an open native SumiOS USB screen. No resets."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import secrets
import stat
import struct
import subprocess
import sys
import tempfile
import time
import zlib

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
from s3_serial import claim, open_line

HEAD = struct.Struct("<4sBIH")
CRC = struct.Struct("<I")
CHUNK = 1024
APP_MAX = 64144  # S3_TRANSFER_MAX in targets/s3/transfer.h.
BUILDER = TOOLS / "apps/build.py"
PUT, GET, APP, DATA, PULL, FINISH = range(1, 7)
ERRORS = {
    1: "Frame rejected", 2: "Declined on device", 3: "Device timed out",
    4: "Private or invalid name", 5: "Card I/O failed", 6: "Destination exists",
    7: "File digest mismatch",
    8: "Package refused. It is damaged, it could not be written, or this system takes only its own",
    9: "The app is not from SumiOS and such apps are off. On the device open Settings, This device, "
       "Apps from outside SumiOS, and turn them on",
    10: "Only the official app may use this id. Choose another id in app.json",
    11: "No room on the device. Remove an app there and try again",
    12: "The app does not run on this version of SumiOS. Update the device, or build the app with "
        "the SDK of its version",
    13: "This version of the app is not on the Store's list. Take the newest one from the Store. "
        "For a build of your own turn on Settings, This device, Apps from outside SumiOS. Apps that "
        "work with accounts, such as mail, need another id in app.json",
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
    """The id of the app in an open package, after checking what the device would refuse."""
    from apps.build import HEADER, WIDER, WIDEST, MAGIC, FORMAT
    source.seek(0)
    head = source.read(HEADER.size)
    if len(head) < HEADER.size:
        raise ValueError("Expected an app package")
    values = HEADER.unpack(head)
    name = values[11].rstrip(b"\0")
    if (values[:2] != (MAGIC, FORMAT) or values[2] not in (HEADER.size, WIDER.size, WIDEST.size) or
            values[3] != size or not re.fullmatch(rb"[a-z0-9-]{1,15}", name)):
        raise ValueError("Expected an app package")
    if size > APP_MAX:
        raise ValueError(f"The app has {size} bytes and USB takes at most {APP_MAX}. Put the "
                         "package in the folder /apps on the card")
    return name.decode("ascii")


def build(folder, out):
    """Builds the app in `folder` and returns its package. The builder's own words say what is
    wrong with it."""
    done = subprocess.run([sys.executable, "-B", str(BUILDER), "--out", str(out), str(folder)],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8",
                          errors="replace")
    packages = list(Path(out).glob("*.app"))
    if done.returncode or len(packages) != 1:
        raise ValueError(done.stderr.strip() or "The app was not built")
    return packages[0]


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


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    sub = parser.add_subparsers(dest="action", required=True)
    put = sub.add_parser("put", help="create a new file on the card")
    put.add_argument("source", type=Path)
    put.add_argument("remote")
    get = sub.add_parser("get", help="download to a new local file")
    get.add_argument("remote")
    get.add_argument("output", type=Path)
    app = sub.add_parser("app", help="install an app")
    app.add_argument("source", type=Path, help="its package, or its folder, which is built first")
    args = parser.parse_args(argv)
    with tempfile.TemporaryDirectory() as out:
        if args.action == "app":
            # All that can go wrong here does before the port is opened.
            if args.source.is_dir():
                args.source = build(args.source, out)
            with args.source.open("rb") as source:
                package(source, os.fstat(source.fileno()).st_size)
        n = run(args)
    print(f"Verified {n} bytes")


def run(args):
    with claim(args.port), open_line(args.port, write_timeout=5) as line:
        line.reset_input_buffer()
        if args.action == "get":
            return download(line, args.remote, args.output)
        return upload(line, args.source, getattr(args, "remote", None))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        sys.exit(f"Transfer stopped. {error}")
