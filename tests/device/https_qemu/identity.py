"""Turn the Portal identity made by portal-tls.sh into a C header for the
QEMU probe. The header lives in the build directory only."""
import sys
from pathlib import Path


def array(name, data):
    rows = [", ".join(str(b) for b in data[i:i + 24]) for i in range(0, len(data), 24)]
    return f"static uint8_t {name}[{len(data)}] = {{\n    " + ",\n    ".join(rows) + "\n};\n"


def main():
    folder, out = Path(sys.argv[1]), Path(sys.argv[2])
    text = "/* Made by identity.py for one build of the QEMU HTTPS probe. */\n"
    text += array("portal_crt", (folder / "portal.crt").read_bytes())
    text += array("portal_key", (folder / "portal.key").read_bytes())
    out.write_text(text)


if __name__ == "__main__":
    main()
