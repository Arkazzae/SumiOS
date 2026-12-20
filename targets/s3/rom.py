"""Cardputer ADV USB Serial/JTAG transport. Only the ROM RAM download protocol.

https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/serial-protocol.html
"""
import struct
import sys
from contextlib import contextmanager
from pathlib import Path

from image import DRAM, IRAM

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import s3_serial as wire

BEGIN, END, DATA = 5, 6, 7


def _send(port, op, payload=b"", checksum=0):
    if op not in (BEGIN, DATA, END):
        raise ValueError("Unsupported ROM command")
    wire.send(port, op, payload, checksum)


class _ROM:
    block_size = 4096

    def __init__(self, port):
        self.port = port
        self.destinations = (DRAM, IRAM)
        self.remaining = 0

    def mem_begin(self, length, blocks, size, address):
        if (not self.destinations or address != self.destinations[0] or self.remaining
                or not 0 < length <= 65536 or length % 4 or (address == IRAM and length <= 12)
                or size != self.block_size or blocks != (length + size - 1) // size):
            raise ValueError("Unexpected RAM segment")
        _send(self.port, BEGIN, struct.pack("<4I", length, blocks, size, address))
        wire.reply(self.port, BEGIN)
        self.destinations = self.destinations[1:]
        self.remaining = length
        self.index = 0

    def mem_block(self, data, index):
        if not self.remaining or len(data) != min(self.remaining, self.block_size) or index != self.index:
            raise ValueError("Unexpected RAM block")
        checksum = 0xef
        for byte in data:
            checksum ^= byte
        _send(self.port, DATA, struct.pack("<4I", len(data), index, 0, 0) + data, checksum)
        wire.reply(self.port, DATA)
        self.remaining -= len(data)
        self.index += 1

    def start(self, entry):
        if self.destinations != () or self.remaining or entry != IRAM + 12:
            raise ValueError("Unexpected RAM entry or incomplete download")
        self.destinations = None
        # The first telemetry marker can arrive alongside the final ACK.
        _send(self.port, END, struct.pack("<II", 0, entry))

    def hard_reset(self):
        self.destinations = None
        self.remaining = 0
        wire.hard_reset(self.port)

    def identify(self):
        """Return from a completed RAM probe to the ROM for the next image."""
        if self.destinations is not None or self.remaining:
            raise ValueError("RAM download in progress")
        wire.identify(self.port)
        self.destinations = (DRAM, IRAM)


@contextmanager
def connect(port):
    with wire.connect(port) as (line, _, _):
        # The caller requests one hard reset and checks the installed boot log.
        yield _ROM(line)
