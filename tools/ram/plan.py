#!/usr/bin/env python3
"""Give every large static buffer one address, shared only by buffers never alive together."""
import argparse
import itertools
import json
import os
import re
import sys
from collections import namedtuple
from pathlib import Path

HERE = Path(__file__).resolve().parent
MADE_BY = "Made by tools/ram/plan.py. Do not edit."
MAX_MODES = 4096
TRIES = 20          # Passes for each order and way to fit. Counted, so that results repeat.
# The memory at these data-bus addresses also answers on the instruction bus, IBUS higher.
ALIASED = (0x3FC88000, 0x3FCF0000)
IBUS = 0x6F0000
SMALL = 256         # Static data below this is counted together, by the rest buffer.
JOIN = 16           # Buffers to clear share a row if fewer bytes than this lie between them.
# The build's running number in an object name.
NUMBER = re.compile(r"(?:(?<=-)|^)\d+-")

Segment = namedtuple("Segment", "lo hi uses")
# at is None for a buffer that may move. mask has a bit for each allowed mode in which it is alive.
# A rest buffer stands for the small static data that no buffer names. check is what the linker must
# assert about a buffer that another linker script places.
Buffer = namedtuple("Buffer", "name size align when use dma at grow symbols mask rest check")
# ranges are (name, start, end, uses), holes (start, end), modes sorted tuples of flags.
Model = namedtuple("Model", "ranges holes modes buffers")


class Refused(Exception):
    """Wrong input. The message names the file, the entry and the reason."""


class NoFit(Exception):
    """The buffers were not placed. The message is the whole report."""


# Input

def need(where, good, reason):
    if not good:
        raise Refused(f"{where}: {reason}")


def unique(pairs):
    if len(dict(pairs)) < len(pairs):
        raise ValueError(f"a key appears twice among {[key for key, _ in pairs]}")
    return dict(pairs)


def read(directory, name, keys):
    try:
        top = json.loads((directory / name).read_text(encoding="utf-8"), object_pairs_hook=unique)
    except (OSError, ValueError) as error:
        raise Refused(f"{name}: file: {error}") from None
    fields(f"{name}: file", top, keys)
    return top


def fields(where, entry, required, optional=""):
    required, optional = set(required.split()), set(optional.split())
    need(where, isinstance(entry, dict) and required <= set(entry) <= required | optional,
         f"keys must be {sorted(required)}" + (f", and may be {sorted(optional)}" if optional else ""))


def strings(value):
    return isinstance(value, list) and all(isinstance(v, str) for v in value)


def address(where, value):
    need(where, isinstance(value, str) and re.fullmatch(r"0x[0-9A-Fa-f]{1,8}", value),
         f"address must be a string such as \"0x3FC88000\", not {value!r}")
    return int(value, 16)


def load_chip(directory):
    top = read(directory, "chip.json", "ranges holes")
    ranges, holes = [], []
    for kind, keys in (("ranges", "name start end use note"), ("holes", "name start end note")):
        for index, entry in enumerate(top[kind]):
            fields(f"chip.json: {kind}[{index}]", entry, keys)
            where = f"chip.json: {entry['name']}"
            start, end = address(where, entry["start"]), address(where, entry["end"])
            need(where, start < end, "start must be below end")
            if kind == "holes":
                holes.append((start, end))
                continue
            use = entry["use"]
            need(where, strings(use) and set(use) <= {"data", "dma", "code"}, "use must list data, dma or code")
            ranges.append((entry["name"], start, end, frozenset(use)))
    ranges.sort(key=lambda r: r[1])
    for a, b in zip(ranges, ranges[1:]):
        need(f"chip.json: {b[0]}", a[2] <= b[1], f"overlaps range {a[0]}")
    for name, start, end, _ in ranges:
        for other, low, high, _ in ranges:
            twice = (ALIASED[0] + IBUS < end and start < ALIASED[1] + IBUS
                     and low < end - IBUS and start - IBUS < high)
            need(f"chip.json: {name}", not twice, f"is the same memory as range {other}, seen from the instruction bus")
    return ranges, holes


def load_modes(directory):
    """Every allowed mode, and the flags."""
    top = read(directory, "modes.json", "flags one-of never needs")
    flags = set(top["flags"])

    def group(where, value):
        need(f"modes.json: {where}", strings(value) and set(value) <= flags, f"unknown flag in {value!r}")
        return set(value)

    one_of = [group("one-of", g) for g in top["one-of"]]
    never = [group("never", g) for g in top["never"]]
    group("needs", list(top["needs"]))
    needs = {flag: group(f"needs.{flag}", g) for flag, g in top["needs"].items()}
    names, modes, on, off = sorted(flags), [], set(), set()

    def broken():
        return (any(len(g & on) > 1 or g <= off for g in one_of)
                or any(s <= on for s in never)
                or any(flag in on and wanted & off for flag, wanted in needs.items()))

    def decide(index):
        """Decide flag after flag and drop a branch as soon as a rule can no longer hold."""
        if index == len(names):
            modes.append(tuple(sorted(on)))
            need("modes.json: file", len(modes) <= MAX_MODES, f"more than {MAX_MODES} allowed modes")
            return
        for chosen in (off, on):
            chosen.add(names[index])
            if not broken():
                decide(index + 1)
            chosen.discard(names[index])

    decide(0)
    need("modes.json: file", modes, "no mode is allowed")
    return sorted(modes, key=lambda m: (len(m), m)), flags


def load_buffers(directory, modes, flags):
    result = []
    for index, entry in enumerate(read(directory, "buffers.json", "buffers")["buffers"]):
        label = entry.get("name", index) if isinstance(entry, dict) else index
        fields(f"buffers.json: {label}", entry,
               "name owner size align when dma symbols why", "use at grow rest assert")
        name, size, align, when = entry["name"], entry["size"], entry["align"], entry["when"]
        use, dma, symbols = entry.get("use", "data"), entry["dma"], entry["symbols"]
        grow, rest, check = entry.get("grow", False), entry.get("rest", False), entry.get("assert")
        where = f"buffers.json: {name}"
        # The name becomes a C identifier and a linker symbol.
        need(where, isinstance(name, str) and re.fullmatch(r"[a-z0-9-]+", name),
             "name must be lower case letters, digits and -")
        need(where, name not in [b.name for b in result], "name is used twice")
        need(where, type(size) is int and size > 0, "size must be a positive integer")
        need(where, type(align) is int and align > 0 and not align & (align - 1), "align must be a power of two")
        need(where, use in ("data", "code"), "use must be data or code")
        need(where, all(type(v) is bool for v in (dma, grow, rest)), "dma, grow and rest must be true or false")
        at = address(where, entry["at"]) if "at" in entry else None
        need(where, at is None or not (at % align or grow), "at must be aligned, and a grow buffer has none")
        need(where, strings(when) and set(when) <= flags | {"always"}, f"unknown flag in {when!r}")
        need(where, strings(symbols), "symbols must be a list of strings")
        need(where, check is None or isinstance(check, str) and not symbols and at is not None,
             "assert needs a fixed address and no symbols")
        need(where, not rest or not symbols and not any(b.rest for b in result),
             "one rest buffer at most, and it names no symbols")
        mask = sum(1 << bit for bit, mode in enumerate(modes) if "always" in when or set(when) & set(mode))
        need(where, mask, "alive in no allowed mode")
        need(where, not (grow and any(b.grow and b.mask & mask for b in result)), "two grow buffers in one mode")
        result.append(Buffer(name, size, align, sorted(when), use, dma, at, grow, symbols, mask, rest, check))
    return sorted(result, key=lambda b: b.name)


def load(directory):
    ranges, holes = load_chip(directory)
    modes, flags = load_modes(directory)
    buffers = load_buffers(directory, modes, flags)
    segments = segments_of(ranges, holes)
    fixed = [b for b in buffers if b.at is not None]
    for index, b in enumerate(fixed):
        need(f"buffers.json: {b.name}", any(s.lo <= b.at and b.at + b.size <= s.hi for s in eligible(b, segments)),
             "at is not inside a usable range, or covers a hole")
        for a in fixed[:index]:
            crosses = a.at < b.at + b.size and b.at < a.at + a.size
            need(f"buffers.json: {b.name}", not (crosses and a.mask & b.mask),
                 f"its fixed place overlaps {a.name}, alive in the same mode")
            need(f"buffers.json: {b.name}", not (crosses and a.symbols and b.symbols),
                 f"its fixed place overlaps {a.name}, and two linker sections cannot overlap")
    return Model(ranges, holes, modes, buffers)


# Placement

def segments_of(ranges, holes):
    """Join touching ranges of equal use, then cut the holes out."""
    blocks = []
    for _, start, end, uses in ranges:
        if blocks and blocks[-1].hi == start and blocks[-1].uses == uses:
            start = blocks.pop().lo
        blocks.append(Segment(start, end, uses))
    for low, high in holes:
        sides = [(Segment(s.lo, min(s.hi, low), s.uses), Segment(max(s.lo, high), s.hi, s.uses)) for s in blocks]
        blocks = [s for pair in sides for s in pair if s.lo < s.hi]
    return blocks


def eligible(buffer, segments):
    return [s for s in segments if buffer.use in s.uses and (not buffer.dma or "dma" in s.uses)]


def gaps(segment, align, taken):
    """The free stretches of a segment, lowest first, each from an aligned start.
    The intervals in taken are sorted by start."""
    low = segment.lo
    for start, end in taken + [(segment.hi, segment.hi)]:
        at = (low + align - 1) & -align
        if min(start, segment.hi) > at:
            yield at, min(start, segment.hi)
        low = max(low, end)


def widest(segments, align, taken):
    """The largest aligned free block as (bytes, start)."""
    blocks = [(end - at, at) for s in segments for at, end in gaps(s, align, taken)]
    return max(blocks, key=lambda block: block[0], default=(0, 0))


def may_share(a, b):
    """Never alive together, and not both linker sections: ld refuses those on top of each other."""
    return not (a.mask & b.mask or a.symbols and b.symbols)


def fill(buffers, segments, order, fit):
    """Put each buffer of the order at a free place, then give the grow buffers what is left.
    fit is "lowest" or "highest" for the first place from that end, or "tightest" for the smallest
    free stretch that holds the buffer. Returns (placed, None) or (None, (buffer, bytes short))."""
    placed = {b.name: (b.at, b.size) for b in buffers if b.at is not None}
    for b in order + [b for b in buffers if b.grow]:
        taken = sorted((placed[o.name][0], sum(placed[o.name])) for o in buffers
                       if o.name != b.name and o.name in placed and not may_share(o, b))
        # Ranges with fewer uses first, so that the versatile ones stay free.
        choices = sorted(eligible(b, segments), key=lambda s: (len(s.uses), -s.lo if fit == "highest" else s.lo))
        length, at = widest(choices, b.align, taken)
        if length < b.size:
            return None, (b, b.size - length)
        if not b.grow:
            length = b.size
            if fit == "tightest":
                # Of equal stretches the lowest. The largest one stays whole for a grow buffer.
                at = min((high - low, low) for s in choices for low, high in gaps(s, b.align, taken)
                         if high - low >= length)[1]
            else:
                for s in choices:
                    fits = [(low, high) for low, high in gaps(s, b.align, taken) if high - low >= length]
                    if fits:
                        at = (fits[-1][1] - length) & -b.align if fit == "highest" else fits[0][0]
                        break
        placed[b.name] = (at, length)
    return placed, None


def living(buffers, bit):
    return [b for b in buffers if b.mask >> bit & 1]


def mode_name(mode):
    return "+".join(mode) or "no flags"


def place(model):
    """Return {name: (address, size)} or raise NoFit. A few orders and ways to fit, and what fails moves
    to the front. The layout with the most for the grow buffers wins, the earlier one of equals.

    This can miss a layout that exists. It never gives a wrong one, as check() sees each result."""
    buffers, segments = model.buffers, segments_of(model.ranges, model.holes)
    free = [b for b in buffers if b.at is None and not b.grow]
    grows = [b for b in buffers if b.grow]
    orders = (sorted(free, key=lambda b: -b.size),
              # What shares a mode with a grow buffer last, so that it is what stays at the edges.
              sorted(free, key=lambda b: (not any(g.mask & b.mask for g in grows), -bin(b.mask).count("1"), -b.size)))
    best, grown, miss = None, -1, None
    # "tightest" comes after all the others, so that it replaces their layout only by giving more.
    passes = [(first, fit) for first in orders for fit in ("lowest", "highest")]
    passes += [(first, "tightest") for first in orders]
    for order, fit in passes:
        for _ in range(TRIES):
            placed, failed = fill(buffers, segments, order, fit)
            if placed:
                total = sum(placed[g.name][1] for g in grows)
                if total > grown:
                    best, grown = placed, total
                break
            if miss is None or failed[1] < miss[1]:
                miss = failed
            order = sorted(order, key=lambda b: b != failed[0])
    if best is not None:
        return best
    buffer, short = miss
    alive = [living(buffers, bit) for bit in range(len(model.modes))]
    bit = max((i for i in range(len(alive)) if buffer in alive[i]), key=lambda i: sum(b.size for b in alive[i]))
    top = sorted(alive[bit], key=lambda b: -b.size)[:5]
    raise NoFit(f"does not fit: mode {mode_name(model.modes[bit])}: {short} bytes missing for {buffer.name}; "
                "the search is simple, \"at\" can fix a place by hand\n"
                "largest living buffers: " + ", ".join(f"{b.name} {b.size}" for b in top))


def widen(model, placed, room):
    """Room for the test data of an emulator session: the rest buffer grows by room and what is fixed
    right behind it moves up. Every other buffer stays unless these now cover it; a covered grow buffer
    gives up its lower end. Returns (model, placed)."""
    rest = next((b for b in model.buffers if b.rest), None)
    need("--room", rest, "no buffer has rest")
    end = sum(placed[rest.name])
    behind = [b.name for b in model.buffers if b.at == end]
    need("--room", behind, f"no fixed buffer starts at the end of {rest.name}")
    segments = segments_of(model.ranges, model.holes)
    buffers, changed, kept = [], [], dict(placed)
    for b in model.buffers:
        at, size = placed[b.name]
        if b.rest or b.name in behind:
            at, size = at if b.rest else at + room, size + room if b.rest else size
            b = b._replace(size=size, at=None if b.at is None else at)
            kept[b.name] = (at, size)
            changed.append(b)
            if not any(s.lo <= at and at + size <= s.hi for s in eligible(b, segments)):
                raise NoFit(f"does not fit: {b.name} with --room {room} leaves its range or covers a hole")
        buffers.append(b)
    covered = set()
    for b in buffers:
        at, size = kept[b.name]
        ends = [sum(kept[c.name]) for c in changed
                if b not in changed and not may_share(b, c) and at < sum(kept[c.name]) and kept[c.name][0] < at + size]
        if not ends:
            continue
        if b.grow:
            start = (max(ends) + b.align - 1) & -b.align
            left = at + size - start
            if left < b.size:
                raise NoFit(f"does not fit: --room leaves {b.name} {max(left, 0)} bytes, less than its {b.size}")
            kept[b.name] = (start, left)
        elif b.at is not None:
            raise NoFit(f"does not fit: --room covers {b.name}, which has a fixed address")
        else:
            covered.add(b.name)
    # The placement's own first fit, with every other buffer pinned where it is.
    pinned = [b._replace(grow=False, at=None) if b.name in covered else
              b._replace(grow=False, at=kept[b.name][0], size=kept[b.name][1]) for b in buffers]
    moved, failed = fill(pinned, segments, sorted((b for b in pinned if b.at is None), key=lambda b: -b.size),
                         "lowest")
    if failed:
        raise NoFit(f"does not fit: {failed[1]} bytes missing for {failed[0].name}, which --room covers")
    return model._replace(buffers=buffers), moved


def differences(product, placed, room, covered):
    lines = [f"Differs from the product's plan with --room {room}",
             f"  {'name':<20}{'old start':<12}{'new start':<12}{'old size':>8}{'new size':>10}"]
    lines += [f"  {name:<20}0x{at:08X}  0x{placed[name][0]:08X}  {size:>8}{placed[name][1]:>10}{'  covered' if name in covered else ''}"
              for name, (at, size) in sorted(product.items(), key=lambda item: item[1]) if placed[name] != (at, size)]
    return "\n".join(lines) + "\n\n"


# Check. Shares nothing with the placement above.

def check(model, placed):
    """List everything that is wrong with a layout."""
    wrong = []
    for b in model.buffers:
        if b.name not in placed:
            wrong.append(f"{b.name}: has no address")
            continue
        at, size = placed[b.name]
        if at % b.align:
            wrong.append(f"{b.name}: not aligned")
        if size < b.size or (size != b.size and not b.grow):
            wrong.append(f"{b.name}: wrong size")
        if b.at is not None and at != b.at:
            wrong.append(f"{b.name}: moved from its fixed address")
        for low, high in model.holes:
            if at < high and low < at + size:
                wrong.append(f"{b.name}: uses a hole")
        # Walk through ranges of one kind that touch, until the buffer is covered.
        covered, kind = at, None
        for _, start, end, uses in sorted(model.ranges, key=lambda r: r[1]):
            if start <= covered < end and kind in (None, uses) and b.use in uses and (not b.dma or "dma" in uses):
                covered, kind = end, uses
        if covered < at + size:
            wrong.append(f"{b.name}: outside its ranges")
    # Modes do not matter between linker sections.
    sections = [b.name for b in model.buffers if b.symbols and b.name in placed]
    for first, second in itertools.combinations(sections, 2):
        if placed[first][0] < sum(placed[second]) and placed[second][0] < sum(placed[first]):
            wrong.append(f"{second}: its section overlaps the section of {first}")
    for mode in model.modes:
        alive = [b.name for b in model.buffers
                 if b.name in placed and ("always" in b.when or any(f in mode for f in b.when))]
        alive.sort(key=lambda n: (placed[n][0], n))
        end, owner = 0, None
        for name in alive:
            at, size = placed[name]
            if at < end:
                wrong.append(f"{name}: overlaps {owner} in mode {mode_name(mode)}")
            if at + size > end:
                end, owner = at + size, name
    return wrong


def check_room(model, product, placed):
    """What --room may change: the rest buffer, what is fixed behind it, and a buffer whose place in the
    product's plan one of those now covers, in a common mode or as two linker sections. Of a covered grow
    buffer only the start may move, as far as needed. model and product are the product's own.
    Returns the covered names and what is wrong."""
    rest = next(b for b in model.buffers if b.rest)
    grown = [b for b in model.buffers if b.rest or b.at == sum(product[rest.name])]
    ends = {b.name: [sum(placed[g.name]) for g in grown
                     if b not in grown and (b.mask & g.mask or b.symbols and g.symbols)
                     and product[b.name][0] < sum(placed[g.name]) and placed[g.name][0] < sum(product[b.name])]
            for b in model.buffers}
    covered = {name for name in ends if ends[name]}
    free = covered | {g.name for g in grown}
    wrong = [f"{name}: --room changed it, and nothing covers it"
             for name in sorted(product) if placed[name] != product[name] and name not in free]
    for b in model.buffers:
        if b.grow and b.name in covered:
            start = -(-max(ends[b.name]) // b.align) * b.align
            if placed[b.name] != (start, sum(product[b.name]) - start):
                wrong.append(f"{b.name}: --room may only move its start, up to what covers it")
    return covered, wrong


# Reports

def report(model, placed):
    segments = segments_of(model.ranges, model.holes)
    data = [s for s in segments if "data" in s.uses]
    total = sum(s.hi - s.lo for s in data)
    lines = [f"{len(model.buffers)} buffers, {len(model.modes)} allowed modes, {total} bytes of data RAM"]
    code_only = sum(s.hi - s.lo for s in segments if "data" not in s.uses)
    if code_only:
        lines.append(f"code only, not counted below: {code_only} bytes")
    rows = {}
    for bit, mode in enumerate(model.modes):
        alive = living(model.buffers, bit)
        taken = sorted((placed[b.name][0], sum(placed[b.name])) for b in alive)
        used = sum(max(0, min(e, s.hi) - max(a, s.lo)) for a, e in taken for s in data)
        key = (total - used, widest(data, 1, taken)[0], sum(placed[b.name][1] for b in alive))
        rows.setdefault(key, []).append(mode)
    lines += ["", "Modes, tightest first", f"{'alive':>9}{'free':>9}{'largest':>9}  mode"]
    for (free, largest, alive), modes in sorted(rows.items()):
        more = f" and {len(modes) - 1} more" if len(modes) > 1 else ""
        lines.append(f"{alive:>9}{free:>9}{largest:>9}  {mode_name(modes[0])}{more}")
    lines += ["", "Buffers by address", f"{'start':<11}{'end':<11}{'bytes':>8}  {'name':<20}alive with"]
    for b in sorted(model.buffers, key=lambda b: (placed[b.name][0], b.name)):
        at, size = placed[b.name]
        marks = [m for m, on in (("fixed", b.at is not None), ("dma", b.dma), ("code", b.use == "code"),
                                 ("grow", b.grow), ("rest", b.rest)) if on]
        tail = f"  [{', '.join(marks)}]" if marks else ""
        lines.append(f"0x{at:08X} 0x{at + size:08X} {size:>8}  {b.name:<20}{' '.join(b.when)}{tail}")
    for b in model.buffers:
        if b.grow:
            at, size = placed[b.name]
            lines += ["", f"Grow: {b.name} gets {size} bytes at 0x{at:08X}, at least {b.size} were asked"]
    return "\n".join(lines) + "\n"


def input_of(symbol):
    """The linker's input statement. The build's number becomes one to three digits, so that
    *-files.c.o does not also take x-files.c.o."""
    obj, _, section = symbol.rpartition(":")
    if obj == "*":
        return f"*({section})"
    number = NUMBER.search(obj)
    names = [obj] if not number else [obj[:number.start()] + "[0-9]" * digits + "-" + obj[number.end():]
                                      for digits in (1, 2, 3)]
    return " ".join(f"*/{name}({section})" for name in names)


def data_ranges(model, placed):
    """(start, end) of the data RAM, holes left out. Code is cut out like a hole: nothing may be read over it."""
    code = [(placed[b.name][0], sum(placed[b.name])) for b in model.buffers if b.use == "code"]
    return [(s.lo, s.hi) for s in segments_of(model.ranges, model.holes + code) if "data" in s.uses]


def cleared(model, placed):
    """What the program clears at its start, as (address, bytes) in whole words: the buffers with
    symbols, joined across what alignment left between them. No row goes on into a hole, out of the
    ranges, or into a buffer without symbols, unless that one lies over buffers with symbols."""
    linked = sorted((*placed[b.name], b.name) for b in model.buffers if b.symbols)
    ranges = sorted((start, end) for _, start, end, _ in model.ranges)
    closed = model.holes + [(end, start) for (_, end), (start, _) in zip(ranges, ranges[1:]) if end < start]
    for b in model.buffers:
        at, size = placed[b.name]
        if not b.symbols and not any(low < at + size and at < low + length for low, length, _ in linked):
            closed.append((at, at + size))
    rows = []
    for at, size, name in linked:
        end = at + size + 3 & -4
        need(f"buffers.json: {name}", not any(low < end and high > at + size for low, high in closed),
             "its last word, which is cleared whole, reaches into what is not its own")
        if rows and at - rows[-1][1] < JOIN and not any(low < at and high > rows[-1][1] for low, high in closed):
            rows[-1][1] = end
        else:
            rows.append([at, end])
    return [(at, end - at) for at, end in rows]


def outputs(model, placed):
    """A buffer with symbols becomes a section at its address, and a part of the table to clear.
    One without gets ram_ on the data bus, and ram_..._end behind it. Code gets iram_ too, on the
    instruction bus."""
    ld = [f"/* {MADE_BY} */", "SECTIONS {"]
    header = [f"/* {MADE_BY} */",
              "/* An object compiled with this header can be linked with another plan, so take a size that",
              " * --room may change from the linker: ram_..._end - ram_... */",
              "#ifndef RAM_PLAN_H", "#define RAM_PLAN_H", ""]
    for b in model.buffers:
        at, size = placed[b.name]
        symbol = b.name.replace("-", "_")
        macro = f"RAM_{symbol.upper()}_SIZE"
        header.append(f"#define {macro} {size}")
        if b.symbols:
            # The section has no content, and boot clears it by words.
            need(f"buffers.json: {b.name}",
                 b.use == "data" and b.align >= 4 and all(".bss" in s for s in b.symbols),
                 "a buffer with symbols must be data, aligned to 4 or more, and its sections .bss")
            ld += [f"    .ram.{b.name} 0x{at:08X} (NOLOAD) : {{ {' '.join(map(input_of, b.symbols))} }}",
                   f'    ASSERT(SIZEOF(.ram.{b.name}) == {b.size}, "ram plan: {b.name} is not {b.size} bytes: '
                   'changed, gone, aligned higher or matched twice")']
            continue
        views = [("iram", at)] if in_code(at) else [("ram", at)]
        if b.use == "code" and ALIASED[0] <= at < ALIASED[1]:
            views.append(("iram", at + IBUS))
        for view, where in views:
            ld.append(f"    {view}_{symbol} = 0x{where:08X};")
            header.append(f"extern _Alignas({b.align}) unsigned char {view}_{symbol}[{macro}];")
            if view == "ram":
                ld.append(f"    ram_{symbol}_end = 0x{where + size:08X};")
                header.append(f"extern unsigned char ram_{symbol}_end[];")
        if b.check:
            text = b.check.replace("{at}", f"0x{at:08X}").replace("{end}", f"0x{at + size:08X}")
            ld.append(f'    ASSERT({text}, "ram plan: {b.name} is outside its place")')
    table = [f"X(0x{at:08X}u, {size}u)" for at, size in cleared(model, placed)]
    data = [f"X(0x{low:08X}u, 0x{high:08X}u)" for low, high in data_ranges(model, placed)]
    for comment, name, rows in (("Address and size of what to clear before first use, in whole words. Neighbours share a row.",
                                 "RAM_PLAN_BUFFERS", table),
                                ("Start and end of the data RAM, holes and code left out.", "RAM_DATA_RANGES", data)):
        header += ["", f"/* {comment} */", " \\\n    ".join([f"#define {name}(X)"] + rows)]
    ld.append("}")
    header += ["", "#endif"]
    return {"ram_plan.ld": "\n".join(ld) + "\n", "ram_plan.h": "\n".join(header) + "\n",
            "ram_link.opts": link_options(model, placed)}


def link_options(model, placed):
    """What memory.ld needs before it reads any script, as options of the compiler: the size of each
    place for resident code, under its buffer's name, and where the data begins, which is the rest
    buffer. The linker checks all of these buffers, so each has an assert."""
    options = [f"-Wl,--defsym={b.name.replace('-', '_')}={placed[b.name][1]}" for b in model.buffers
               if b.use == "code" and b.check]
    options += [f"-Wl,--defsym=resident_data=0x{placed[b.name][0]:08X}" for b in model.buffers
                if b.rest and b.check]
    return "".join(line + "\n" for line in options)


def put(path, body):
    """Leave a file alone that already says this: a compile may be reading it. Else replace it whole."""
    data = body.encode("utf-8")
    try:
        if path.read_bytes() == data:
            return
    except FileNotFoundError:
        pass
    part = path.with_name(f"{path.name}.{os.getpid()}.tmp")
    try:
        part.write_bytes(data)
        os.replace(part, path)
    finally:
        if part.exists():
            part.unlink()


# The link map

def plain_object(path):
    """File name without the build's running number, which changes between builds."""
    name = path.rsplit("/", 1)[-1]
    member = re.search(r"\((.+)\)$", name)
    return NUMBER.sub("", member[1] if member else name)


def read_map(path):
    """Output sections (name, address, size) and input sections
    (section, address, size, object, padding the linker put in front)."""
    try:
        text = Path(path).read_text(encoding="utf-8", errors="replace")
    except OSError as error:
        raise Refused(f"{Path(path).name}: file: {error.strerror}") from None
    _, found, body = text.partition("Linker script and memory map")
    need(f"{Path(path).name}: file", found, "not a GNU ld link map")
    tops, parts, inside, pending, fill = [], [], False, "", 0
    for line in body.splitlines():
        # A long name stands alone and its numbers follow on the next line.
        line, pending = f"{pending} {line.strip()}" if pending else line, ""
        if re.fullmatch(r" ?(\.\S+|COMMON)", line):
            pending = line
            continue
        if line and not line[0].isspace():
            inside, fill = False, 0
        top = re.match(r"(\.\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)", line)
        if top:
            inside = True
            tops.append((top[1], int(top[2], 16), int(top[3], 16)))
        # Fill is kept for the next input section. With none behind it, as the room for the stack, it is lost.
        padding = re.match(r" \*fill\*\s+0x[0-9a-f]+\s+0x([0-9a-f]+)", line)
        if padding:
            fill += int(padding[1], 16)
        part = re.match(r" (\.\S+|COMMON)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$", line)
        if part and inside and int(part[3], 16):
            parts.append((part[1], int(part[2], 16), int(part[3], 16), plain_object(part[4]), fill))
            fill = 0
    return tops, parts


def in_data(at):
    return 0x3FC80000 <= at < 0x3FD00000


def in_code(at):
    return 0x40370000 <= at < 0x403E0000


def compare(model, path, room=None):
    """The text, and whether the map holds anything that buffers.json does not say. With room, large
    data that no buffer names is the test's own and has to fit the rest buffer's budget."""
    tops, parts = read_map(path)
    data = [("data", name, size) for name, at, size in tops if in_data(at) and size]
    code = [("code", name, size) for name, at, size in tops if in_code(at) and size]
    need(f"{Path(path).name}: file", data, "no output section in internal RAM")
    lines = ["Link map: static RAM today"]
    lines += [f"  {kind} {name:<12}{size:>9}" for kind, name, size in code + data]
    lines.append(f"  today's total {sum(size for _, _, size in code + data):>12}")
    lines.append(f"  declared total {sum(b.size for b in model.buffers):>11}  (every buffer, nothing shared)")
    claimed, differ, gone = {}, [], []
    for b in model.buffers:
        size, missing = 0, []
        for symbol in b.symbols:
            obj, _, section = symbol.rpartition(":")
            wanted = plain_object(obj)
            hits = [i for i, p in enumerate(parts) if p[0] == section and wanted in ("*", p[3])]
            where = f"buffers.json: {b.name}"
            if obj == "*":
                found = ", ".join(f"{parts[i][3]} at 0x{parts[i][1]:08X}, {parts[i][2]} bytes" for i in hits)
                need(where, len(hits) == 1,
                     f"symbol {symbol!r} must match one input section, it matches {len(hits)}: {found or 'none'}")
            for i in hits:
                need(where, i not in claimed, f"symbol {symbol!r} is already counted for {claimed.get(i)}")
                claimed[i] = b.name
            size += sum(parts[i][2] for i in hits)
            if not hits:
                missing.append(symbol)
        gone += [f"  {b.name}: {symbol}" for symbol in missing]
        if b.symbols and not missing and size != b.size:
            differ.append(f"  {b.name}: declared {b.size}, map {size}, {size - b.size:+}")
    # Resident code against the places that the linker checks.
    for b in model.buffers:
        if b.use == "code" and b.check:
            low = b.at + IBUS if ALIASED[0] <= b.at < ALIASED[1] else b.at
            used = sum(length for _, at, length in tops if low <= at < low + b.size)
            lines.append(f"  {b.name}: {used} bytes of code, budget {b.size}")
            if used > b.size:
                differ.append(f"  {b.name}: budget {b.size}, map {used}, {used - b.size:+}")
    # What another linker script puts into the place that it is checked for belongs there.
    for b in model.buffers:
        if b.use == "data" and b.check and not b.rest:
            held = [i for i, p in enumerate(parts) if i not in claimed and b.at <= p[1] and p[1] + p[2] <= b.at + b.size]
            claimed.update(dict.fromkeys(held, b.name))
            if held:
                lines.append(f"  {b.name}: {sum(parts[i][2] + parts[i][4] for i in held)} bytes, budget {b.size}")
    loose = [p for i, p in enumerate(parts) if i not in claimed and in_data(p[1])]
    for b in model.buffers:
        if b.rest:
            small = sum(p[2] + p[4] for p in loose if room or p[2] < SMALL)
            what = "small static data and test data" if room else "small static data"
            lines.append(f"  {b.name}: {small} bytes of {what}, budget {b.size}")
            if small > b.size:
                differ.append(f"  {b.name}: budget {b.size}, map {small}, {small - b.size:+}")
    unnamed = sorted((p for p in loose if p[2] >= SMALL), key=lambda p: (-p[2], p[3], p[0]))
    title = f"Static data of {SMALL} bytes or more that no buffer names, {sum(p[2] for p in unnamed)} bytes"
    title += ", test data" if room else ""
    for heading, group in (("Declared size differs", differ), ("Declared symbol not in the map", gone),
                           (title, [f"  {p[2]:>7}  {p[3]}:{p[0]}" for p in unnamed])):
        lines += ["", heading] + (group or ["  none"])
    return "\n".join(lines) + "\n", bool(differ or gone or (unnamed and not room))


def main(argv=None, directory=HERE):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", metavar="DIR", help="write ram_plan.ld, ram_plan.h and ram_link.opts")
    parser.add_argument("--map", metavar="FILE", help="compare with a link map")
    parser.add_argument("--strict", action="store_true", help="with --map: exit 1 on any difference")
    parser.add_argument("--room", metavar="BYTES", type=int, help="more small static data, for test sessions")
    parser.add_argument("--data", metavar="DIR", help="read chip.json, modes.json and buffers.json from here")
    args = parser.parse_args(argv)
    try:
        need("--strict", args.map or not args.strict, "only together with --map")
        need("--room", args.room is None or args.room > 0 and not args.room % 64, "must be a positive multiple of 64")
        model = load(Path(args.data) if args.data else directory)
        placed, strays = place(model), []
        if args.room:
            own, product = model, placed
            model, placed = widen(own, product, args.room)
            covered, strays = check_room(own, product, placed)
            sys.stdout.write(differences(product, placed, args.room, covered))
        wrong = check(model, placed) + strays
        if wrong:
            print("\n".join(f"planner bug: {line}" for line in wrong), file=sys.stderr)
            return 3
        text, stale = compare(model, args.map, args.room) if args.map else (None, False)
        if args.strict and stale:
            sys.stdout.write(text)
            print("buffers.json does not match the link map", file=sys.stderr)
            return 1
        if args.write:
            out = Path(args.write)
            out.mkdir(parents=True, exist_ok=True)
            for name, body in outputs(model, placed).items():
                put(out / name, body)
        if text or not args.write:
            sys.stdout.write(text or report(model, placed))
    except (Refused, NoFit) as error:
        print(error, file=sys.stderr)
        return 2 if isinstance(error, Refused) else 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
