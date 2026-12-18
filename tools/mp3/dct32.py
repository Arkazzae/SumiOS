#!/usr/bin/env python3
"""Writes the body of mp3_dct32 in components/audio/src/mp3_filter.c as straight code.

    python3 tools/mp3/dct32.py

Lee's algorithm on 32 values is five steps of sums and scaled differences of mirrored values, then
five steps that put the halves back together. As loops, the steps pass two arrays back and forth and
set up an inner loop 62 times a call. Here each value is a variable, named after the array of the
loop version it would be in and its index there: a after the cut, b to f after the splits of 32 to 2
values, then g, h and m after the merges of 4, 8 and 16. The merges only rename values, except for
their sums. The order is depth first, so that each half of a step is done before the next one starts
and fewer values wait in memory. Every operation of the loop version is here once, on the same
values, so the result is the same to the bit.
"""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "components" / "audio" / "src" / "mp3_filter.c"
SIGNATURE = "void mp3_dct32(int32_t *v, int slot, const int32_t *x)"

SPLIT = {32: "b", 16: "c", 8: "d", 4: "e", 2: "f"}
MERGE = {4: "g", 8: "h", 16: "m"}
K = {32: 0, 16: 16, 8: 24, 4: 28, 2: 30}  # Where each size's factors start in mp3_dct32_k.


def lee(lines, names, o, n):
    """Transforms names[o] to names[o + n - 1] in place. names holds the variable of each index."""
    h = n // 2
    old = names[o : o + n]
    for i in range(h):
        a, b = old[i], old[n - 1 - i]
        if n == 32:  # The inputs, read where they are first needed.
            p, q = 18 * i, 18 * (31 - i)
            lines.append(f"int32_t {a} = cut(x[{p}], 4 << 23), {b} = cut(x[{q}], 4 << 23);")
        s, d = f"{SPLIT[n]}{o + i}", f"{SPLIT[n]}{o + h + i}"
        lines.append(f"int32_t {s} = {a} + {b}, {d} = mul27({a} - {b}, k[{K[n] + i}]);")
        names[o + i], names[o + h + i] = s, d
    if n == 2:
        return
    lee(lines, names, o, h)
    lee(lines, names, o + h, h)
    out = []
    for i in range(h - 1):
        out.append(names[o + i])
        out.append(f"{names[o + h + i]} + {names[o + h + i + 1]}")
    out += [names[o + h - 1], names[o + n - 1]]
    for i, value in enumerate(out):
        if "+" in value and n < 32:
            lines.append(f"int32_t {MERGE[n]}{o + i} = {value};")
            value = f"{MERGE[n]}{o + i}"
        names[o + i] = value


def body():
    lines = ["const int32_t *k = mp3_dct32_k;"]
    names = [f"a{i}" for i in range(32)]
    lee(lines, names, 0, 32)
    lines.append("v += slot;")
    for i, value in enumerate(names):
        lines.append(f"v[{i} * MP3_SLOTS] = {value};")
    return "".join(f"    {line}\n" for line in lines)


def main():
    text = SOURCE.read_text()
    start = text.index(SIGNATURE + "\n{\n") + len(SIGNATURE) + 3
    end = text.index("\n}\n", start - 1) + 1
    SOURCE.write_text(text[:start] + body() + text[end:])


if __name__ == "__main__":
    main()
