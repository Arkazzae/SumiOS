"""A connection's keys on their way into the MAC, in the model of the CPU (vendor_port.py).

    python3 targets/s3/tests/vendor_keys.py primary.elf

The closed library writes them with the image's own memcpy. The MAC's registers take whole words, so
a copy byte by byte leaves another key there, and nothing says so: the join succeeds, and then every
frame is lost. The product's own functions run here, and the key has to be found where they put it."""
from pathlib import Path
import sys

import vendor_port as port
from vendor_silence import FLASH, RAM, Cpu, Image

ENTRY, SIZE, KEY = 0x60034400, 40, 8        # the MAC's table, one entry of it, and where in it the key is
TOP, FROM, TO, WHO = 0x3fcf7f00, 0x3fcf6000, 0x3fcf6100, 0x3fcf6200


def call(cpu, name, *words):
    cpu.call(cpu.image.symbol[name], TOP)
    end = cpu.a(8) & 0x3fffffff     # where the function returns to
    for i, v in enumerate(words):
        cpu.set(10 + i, v)
    for _ in range(20000):
        if cpu.pc & 0x3fffffff == end:
            return
        cpu.step()
    raise port.Stop(f"{name} does not return")


def bytes_at(cpu, at, n):
    return bytes(cpu.load(at + i, 1) for i in range(n))


def check(image, index, size, cipher):
    cpu = Cpu(image, index, RAM + FLASH)
    key = bytes((37 * i + index + 1) & 255 for i in range(size))
    who = bytes((0, cipher, 0, 2, 0, 0, 0, 0, 1))
    for at, raw in ((FROM, key), (WHO, who)):
        for i, b in enumerate(raw):
            cpu.store(at + i, b, 1)
    call(cpu, "hal_crypto_set_key_entry", index, FROM, size, WHO)
    first = ENTRY + SIZE * index + KEY
    there = b"".join(cpu.port.get(first + i, 0).to_bytes(4, "little") for i in range(0, size, 4))
    if there != key:
        sys.exit(f"entry {index} of the MAC holds another key")
    call(cpu, "hal_crypto_get_key_entry", index, TO, size, WHO + 16)
    if bytes_at(cpu, TO, size) != key:
        sys.exit(f"entry {index} reads back as another key")


def main(path):
    image = Image(Path(path))
    for index, size, cipher in ((4, 16, 3), (1, 16, 3), (2, 16, 3), (24, 16, 5)):
        try:
            check(image, index, size, cipher)
        except port.Stop as e:
            sys.exit(f"a key does not reach the MAC: {e}")
    print("keys: what the library gives the MAC arrives there in whole words")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
