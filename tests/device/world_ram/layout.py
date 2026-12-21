"""Check the World1 layout of a linked probe from its `nm -n` listing.

World1 may execute only [w1_start, w1_end) and touch only w1_data. Both
edges are split lines, so they sit on 256-byte boundaries, and the World1
vector table needs 1 KiB alignment (VECBASE_OVERRIDE holds bits 31:10)."""
import sys

W1_SIZE = 256 + 2048


def main(path):
    sym = {}
    for row in open(path):
        parts = row.split()
        if len(parts) == 3:
            sym[parts[2]] = int(parts[0], 16)
    start, end, data = sym["w1_start"], sym["w1_end"], sym["w1_data"]
    problems = []
    if sym["w1_vectors"] % 1024 or sym["w1_vectors"] != start:
        problems.append("the World1 vectors are not 1 KiB aligned at w1_start")
    if start % 256 or end % 256 or not start < end <= 0x40390000:
        problems.append("the World1 code region is not on split line boundaries in IRAM")
    if not start <= sym["w1_probe"] < end:
        problems.append("w1_probe is outside the World1 code region")
    if not start <= sym["w1_message_at"] < end:
        problems.append("the gates' message address word is outside World1's readable code")
    if data % 256 or not 0x3fca0000 <= data < data + W1_SIZE <= 0x3fcc0000:
        problems.append("w1_data is not a 256-byte aligned block in the RAM image's data")
    for name, value in sym.items():
        if name.startswith("w0_gate_") and name != "w0_gate_stack":
            if start <= value < end:
                problems.append(f"{name} is inside the World1 code region")
            if value <= sym["w1_message_at"] or value - sym["w1_message_at"] >= 1 << 18:
                problems.append(f"{name} cannot reach w1_message_at with l32r")
    for name in ("w0_save", "w0_launch_context", "w0_gate_stack", "w0_wcl"):
        if data <= sym[name] < data + W1_SIZE:
            problems.append(f"{name} is inside World1's data")
    if problems:
        sys.exit("\n".join(problems))
    print(f"world1 code {start:#x}-{end:#x} data {data:#x}-{data + W1_SIZE:#x}")


if __name__ == "__main__":
    main(sys.argv[1])
