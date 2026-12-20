"""Exercise native USB with a fixed test file and a virtual FAT32 card."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path[:0] = [str(ROOT / "targets/s3"), str(ROOT / "targets/s3/tests"),
                str(ROOT / "tools/portal_usb")]
from image import decode
from run import download, receive, temporary
from transfer_vectors import array
import transfer as usb

# The last DATA frame, including its envelope, is exactly 64 bytes.
DATA = (bytes(range(256)) * 17)[:4 * usb.CHUNK + 49]
DIGEST = hashlib.sha256(DATA).digest()
NAME = "/docs/Próba USB.bin".encode()


def script():
    """Request, exact reply. The board rejects any other input byte."""
    for attempt in range(3):
        get = attempt == 2
        op = usb.GET if get else usb.PUT
        payload = bytes([attempt]) * 16 + (bytes(32) if get else DIGEST) + NAME
        request = usb.packet(op, 0 if get else len(DATA), payload)
        if not attempt:
            yield request, usb.packet(255, 2)
            continue
        yield request, usb.packet(op | 128, len(DATA))
        for pos in range(0, len(DATA), usb.CHUNK):
            block = DATA[pos:pos + usb.CHUNK]
            op = usb.PULL if get else usb.DATA
            yield (usb.packet(op, pos, b"" if get else block),
                   usb.packet(op | 128, pos + len(block), block if get else b""))
        yield usb.packet(usb.FINISH, len(DATA)), usb.packet(usb.FINISH | 128, len(DATA), DIGEST)


def vectors():
    requests, replies = zip(*script())
    array("requests", b"".join(requests))
    array("replies", b"".join(replies))
    print("static const char codes[][7] = {")
    for raw in requests:
        if raw[4] in (usb.PUT, usb.GET):
            print(f'    "{usb.fingerprint(raw)}",')
    print("};")


def test(esp, image):
    start = download(esp, image)
    port = esp.port
    receive(port, b"@file-ram\n", 4)
    for index, (request, reply) in enumerate(script()):
        _, op, offset, _ = usb.HEAD.unpack_from(request)
        try:
            at, payload = usb.exchange(port, op, offset, request[usb.HEAD.size:-4])
        except ValueError as exc:
            if index != 0 or str(exc) != usb.ERRORS[2]:
                raise
            print("Test offer declined", flush=True)
            continue
        if usb.packet(op | 128, at, payload) != reply:
            raise RuntimeError(f"Unexpected reply to frame {index}")
        if op == usb.FINISH:
            print(f"Verified {at} bytes and SHA-256", flush=True)
    receive(port, b"@file-done\n", 3)
    print(f"Round trip {time.perf_counter() - start:.3f} s including confirmation delays")


def main():
    if sys.argv[1:] == ["--vectors"]:
        vectors()
        return
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?")
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--expect-native", action="store_true")
    args = parser.parse_args()
    if args.expect_native and (args.expect_version is not None or args.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    subprocess.run(["sh", HERE / "build.sh"], cwd=ROOT, check=True)
    image = decode((ROOT / "build/transfer_ram/transfer.bin").read_bytes())
    if args.port:
        temporary(args, lambda esp: test(esp, image))


if __name__ == "__main__":
    main()
