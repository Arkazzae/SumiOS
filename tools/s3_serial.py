"""ESP32-S3 ROM framing, reset and identification for USB Serial/JTAG."""
import struct
import os
from pathlib import Path
import tempfile
import time
from contextlib import contextmanager, nullcontext

SYNC, READ_REG, INFO = 8, 0x0a, 0x14
HEADER = struct.Struct("<BBHI")
SYNC_WORD = b"\x07\x07\x12\x20"


def claim(port):
    """Keep the descriptor open while using the board or waiting for it to restart."""
    if os.name == "nt":
        return nullcontext()  # Windows opens a COM port exclusively.
    import fcntl
    lock = open(Path(tempfile.gettempdir()) / f"sumios-{Path(port).name}.lock", "a")
    fcntl.flock(lock, fcntl.LOCK_EX)
    return lock


def send(port, op, payload=b"", checksum=0):
    packet = HEADER.pack(0, op, len(payload), checksum) + payload
    escaped = packet.replace(b"\xdb", b"\xdb\xdd").replace(b"\xc0", b"\xdb\xdc")
    frame = b"\xc0" + escaped + b"\xc0"
    if port.write(frame) != len(frame):
        raise RuntimeError("Incomplete ROM command")


def reply(port, op, length=0, timeout=1):
    # Read exactly one bounded SLIP packet. Only SYNC may follow a boot log.
    deadline = time.monotonic() + timeout
    packet = bytearray()
    started = escaped = False
    pending = b""
    while time.monotonic() < deadline:
        if not pending:
            # At least this many bytes are still needed even without escapes.
            # Never consume the first byte of another reply or a boot marker.
            need = HEADER.size + length + 4 + 1 - len(packet) if started else 1
            pending = port.read(need)
            if not pending:
                continue
        byte, pending = pending[:1], pending[1:]
        if not started:
            if byte == b"\xc0":
                started = True
            elif op != SYNC:
                raise RuntimeError("Expected a ROM packet")
            continue
        if escaped:
            if byte not in (b"\xdc", b"\xdd"):
                raise RuntimeError("Malformed ROM escape")
            byte = b"\xc0" if byte == b"\xdc" else b"\xdb"
            escaped = False
        elif byte == b"\xdb":
            escaped = True
            continue
        elif byte == b"\xc0":
            break
        packet.extend(byte)
        if len(packet) > HEADER.size + length + 4:
            raise RuntimeError("Oversized ROM packet")
    else:
        raise TimeoutError(f"No complete ROM response to {op:#x}")

    # S3 ROM ends each response with four status bytes. A stub sends only two.
    size = length + 4
    if len(packet) != HEADER.size + size or HEADER.unpack_from(packet)[:3] != (1, op, size):
        raise RuntimeError(f"Unexpected ESP32-S3 ROM response to {op:#x}")
    if packet[-4]:
        raise RuntimeError(f"ROM command {op:#x} failed with {packet[-3]:#x}")
    if op == SYNC and packet[4:8] != SYNC_WORD:
        raise RuntimeError("Missing ESP32-S3 ROM sync echo")
    if op == READ_REG:
        # READ_REG returns a word in the header, before the status bytes.
        return packet[4:8]
    return packet[HEADER.size:-4]


def identify(port):
    # Walk the USB bridge through idle, G0 asserted, reset, G0 released,
    # then release reset. DTR and RTS are both active low.
    for dtr, rts in [(False, False), (True, False), (True, True), (False, True), (False, False)]:
        port.dtr = dtr
        port.rts = rts
        if not (dtr and rts):
            time.sleep(0.1)
    for attempt in range(3):
        port.reset_input_buffer()
        send(port, SYNC, SYNC_WORD + b"\x55" * 32)
        try:
            for _ in range(8):
                reply(port, SYNC)
            break
        except TimeoutError:
            if attempt == 2:
                raise
    send(port, INFO)
    flags, crypt, chip = struct.unpack_from("<IB7xI", reply(port, INFO, 20))
    if chip != 9 or flags & 4:
        raise RuntimeError("ESP32-S3 ROM with normal download enabled required")
    return flags, crypt


def hard_reset(port):
    port.dtr = False
    try:
        port.rts = True
        time.sleep(0.2)
    finally:
        port.rts = False
    time.sleep(0.2)


def open_line(port, *, write_timeout=1):
    if os.name == "posix":
        from s3_tty import Line
        return Line(port, write_timeout)

    # Keep COM port support on Windows.
    import serial

    line = serial.Serial(baudrate=115200, timeout=0.1, write_timeout=write_timeout)
    line.port = port
    line.dtr = line.rts = False
    line.open()
    return line


@contextmanager
def connect(port):
    with open_line(port) as line:
        try:
            flags, crypt = identify(line)
        except BaseException:
            hard_reset(line)
            raise
        yield line, flags, crypt
