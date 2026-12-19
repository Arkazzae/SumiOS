"""Run the standalone S3 comparison in RAM. The board resets twice."""

import sys
import time
from pathlib import Path

import esptool

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import ROOT, build, claim

BUILD = ROOT / "build" / "core_ram"
RAM = ((0x3FC88000, 0x3FD00000), (0x40370000, 0x403E0000), (0x50000000, 0x50002000))


def read_until(port, marker, seconds):
    port.timeout = 0.1
    end = time.monotonic() + seconds
    text = ""
    while time.monotonic() < end:
        part = port.read(4096).decode("utf-8", "replace")
        print(part, end="", flush=True)
        text += part
        if marker in text or "core: FAIL" in text:
            break
    return text


def main(port):
    build(HERE, BUILD)
    data = (BUILD / "core_ram.bin").read_bytes()
    image = esptool.bin_image.LoadFirmwareImage("esp32s3", data)
    for segment in image.segments:
        if not any(lo <= segment.addr and segment.addr + len(segment.data) <= hi for lo, hi in RAM):
            sys.exit("Unexpected address")
    if not 0x40370000 <= image.entrypoint < 0x403E0000:
        sys.exit("Unexpected entry point")

    with claim(port):
        try:
            with esptool.detect_chip(port) as esp:
                if esp.CHIP_NAME != "ESP32-S3":
                    sys.exit("Expected ESP32-S3")
                esptool.load_ram(esp, data)
                text = read_until(esp._port, "core: done", 25)
        finally:
            with esptool.detect_chip(port) as rom:
                rom.hard_reset()
                boot = read_until(rom._port, "Returned from app_main", 15)
            if "slots: SumiOS " not in boot:
                sys.exit("Could not verify the return to SumiOS")
    markers = ("core: graphics same", "core: rate same", "core: done")
    if "FAIL" in text or not all(marker in text for marker in markers):
        sys.exit("RAM test failed")


if __name__ == "__main__":
    main(sys.argv[1])
