"""Write the bytes of a bundled file as a C array initializer, without a terminator."""
import sys
from pathlib import Path


def embed(source, target):
    data = source.read_bytes()
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text("".join(", ".join(map(str, data[i:i + 16])) + ",\n"
                              for i in range(0, len(data), 16)), encoding="ascii")


if __name__ == "__main__":
    embed(Path(sys.argv[1]), Path(sys.argv[2]))
