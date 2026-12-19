"""Exercise the prepared MicroLink reassembler offline with host sanitizers."""
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
coord = here.parents[1] / "build/vpn-deps/microlink/src/ml_coord.c"
if not coord.exists() or "static void lp_trim(" not in coord.read_text():
    raise SystemExit("Run python tools/vpn/prepare.py first")
source = coord.read_text()


def section(first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


# Use the actual frame parser and buffer management. The test stops at the JSON boundary.
with tempfile.TemporaryDirectory() as name:
    folder = Path(name)
    (folder / "stream.h").write_text(
        section("static int map_json_offset(", "static int do_fetch_peers(")
        + section("#define LP_H2_MAX_FRAME", "static void log_map_health")
        + section("typedef struct {\n    uint32_t data_bytes;", "/* Handle every complete length-prefixed")
    )
    subprocess.run(["cc", "-std=c17", "-O1", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-I", folder, here / "test_buffers.c",
                    "-o", folder / "test"], check=True)
    subprocess.run([folder / "test"], check=True)
