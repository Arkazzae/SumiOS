#!/usr/bin/env python3
"""Give every large static buffer one address, shared only by buffers never alive together."""
import argparse
import bisect
import json
import re
import sys
from pathlib import Path
from typing import NamedTuple

HERE = Path(__file__).resolve().parent
MADE_BY = "Made by tools/ram/plan.py. Do not edit."
MAX_MODES = 4096
MAX_FLAGS = 64
EXACT = 7           # Up to this many movable buffers every arrangement is tried.
PASSES = 500        # Greedy passes at most. Counted, not timed, so that results repeat.
EFFORT = 16000      # Passes times buffers at most, as each pass grows with the buffers.
# The memory at these data-bus addresses also answers on the instruction bus, IBUS higher.
ALIASED = (0x3FC88000, 0x3FCF0000)
IBUS = 0x6F0000
SMALL = 256         # Static data below this is counted together, by the rest buffer.
NAME = re.compile(r"[a-z0-9-]+")


class Refused(Exception):
    """Wrong input. The message names the file, the entry and the reason."""


class NoFit(Exception):
    """The buffers do not fit. The message is the whole report."""


class Segment(NamedTuple):
    lo: int
    hi: int
    uses: frozenset


class Buffer(NamedTuple):
    name: str
    size: int
    align: int
    when: tuple
    use: str
    dma: bool
    at: object          # Address or None.
    grow: bool
    symbols: tuple
    mask: int           # One bit for each allowed mode in which it is alive.
    rest: bool          # Stands for the small static data that no buffer names.


class Model(NamedTuple):
    ranges: list        # (name, start, end, uses, tested)
    holes: list         # (start, end)
    modes: list         # Each a sorted tuple of flags.
    buffers: list       # Sorted by name.
    dropped: list


# Input

def unique(pairs):
    keys = [k for k, _ in pairs]
    for key in keys:
        if keys.count(key) > 1:
            raise ValueError(f"key {key!r} appears twice")
    return dict(pairs)


def read(directory, name):
    try:
        return json.loads((directory / name).read_text(encoding="utf-8"), object_pairs_hook=unique)
    except (OSError, ValueError) as error:
        raise Refused(f"{name}: file: {error}") from None


def fields(where, entry, required, optional=()):
    if not isinstance(entry, dict):
        raise Refused(f"{where}: not an object")
    for key in entry:
        if key not in required and key not in optional:
            raise Refused(f"{where}: unknown key {key!r}")
    for key in required:
        if key not in entry:
            raise Refused(f"{where}: key {key!r} is missing")


def need(where, good, reason):
    if not good:
        raise Refused(f"{where}: {reason}")


def named(value):
    return isinstance(value, str) and NAME.fullmatch(value) is not None


def integer(value):
    return isinstance(value, int) and not isinstance(value, bool)


def strings(value):
    return isinstance(value, list) and all(isinstance(v, str) for v in value)


def address(where, value):
    need(where, isinstance(value, str) and re.fullmatch(r"0x[0-9A-Fa-f]{1,8}", value),
         f"address must be a string such as \"0x3FC88000\", not {value!r}")
    return int(value, 16)


def load_chip(directory):
    top = read(directory, "chip.json")
    fields("chip.json: file", top, ("ranges", "holes"))
    need("chip.json: file", isinstance(top["ranges"], list) and isinstance(top["holes"], list),
         "ranges and holes must be lists")
    ranges, holes, seen = [], [], set()
    for kind, keys in (("ranges", ("name", "start", "end", "use", "tested", "note")),
                       ("holes", ("name", "start", "end", "note"))):
        for index, entry in enumerate(top[kind]):
            fields(f"chip.json: {kind}[{index}]", entry, keys)
            name = entry["name"]
            where = f"chip.json: {name}"
            need(where, named(name), "name must be lower case letters, digits and -")
            need(where, name not in seen, "name is used twice")
            seen.add(name)
            start, end = address(where, entry["start"]), address(where, entry["end"])
            need(where, start < end, "start must be below end")
            need(where, isinstance(entry["note"], str), "note must be a string")
            if kind == "holes":
                holes.append((start, end))
                continue
            use = entry["use"]
            need(where, strings(use) and use and len(set(use)) == len(use)
                 and set(use) <= {"data", "dma", "code"}, "use must list data, dma or code")
            need(where, isinstance(entry["tested"], bool), "tested must be true or false")
            ranges.append((name, start, end, frozenset(use), entry["tested"]))
    need("chip.json: file", ranges, "there is no range")
    ranges.sort(key=lambda r: r[1])
    for a, b in zip(ranges, ranges[1:]):
        need(f"chip.json: {b[0]}", a[2] <= b[1], f"overlaps range {a[0]}")
    for name, start, end, _, _ in ranges:
        for other, low, high, _, _ in ranges:
            need(f"chip.json: {name}",
                 not (ALIASED[0] + IBUS < end and start < ALIASED[1] + IBUS
                      and low < end - IBUS and start - IBUS < high),
                 f"is the same memory as range {other}, seen from the instruction bus")
    return ranges, sorted(holes)


def load_modes(directory):
    top = read(directory, "modes.json")
    where = "modes.json: file"
    fields(where, top, ("flags", "one-of", "never", "needs"))
    flags = top["flags"]
    need("modes.json: flags", isinstance(flags, dict) and flags, "must be an object with flags")
    need("modes.json: flags", len(flags) <= MAX_FLAGS, f"more than {MAX_FLAGS} flags")
    for flag, text in flags.items():
        need(f"modes.json: {flag}", named(flag) and flag != "always", "not a usable flag name")
        need(f"modes.json: {flag}", isinstance(text, str), "description must be a string")

    def group(entry, value):
        need(entry, strings(value) and value, "must be a list of flags")
        for flag in value:
            need(entry, flag in flags, f"unknown flag {flag!r}")
        need(entry, len(set(value)) == len(value), "a flag is listed twice")
        return frozenset(value)

    for key in ("one-of", "never"):
        need(f"modes.json: {key}", isinstance(top[key], list), "must be a list of lists")
    one_of = [group(f"modes.json: one-of[{i}]", g) for i, g in enumerate(top["one-of"])]
    never = [group(f"modes.json: never[{i}]", g) for i, g in enumerate(top["never"])]
    need("modes.json: needs", isinstance(top["needs"], dict), "must be an object")
    needs = {}
    for flag, value in top["needs"].items():
        need(f"modes.json: needs.{flag}", flag in flags, "unknown flag")
        needs[flag] = group(f"modes.json: needs.{flag}", value)
    return allowed_modes(sorted(flags), one_of, never, needs)


def allowed_modes(flags, one_of, never, needs):
    """Decide flag after flag and drop a branch as soon as a rule can no longer hold."""
    modes, on, off = [], set(), set()

    def broken():
        return (any(len(g & on) > 1 or g <= off for g in one_of)
                or any(s <= on for s in never)
                or any(flag in on and wanted & off for flag, wanted in needs.items()))

    def decide(index):
        if index == len(flags):
            modes.append(tuple(sorted(on)))
            need("modes.json: file", len(modes) <= MAX_MODES, f"more than {MAX_MODES} allowed modes")
            return
        for chosen in (off, on):
            chosen.add(flags[index])
            if not broken():
                decide(index + 1)
            chosen.discard(flags[index])

    decide(0)
    need("modes.json: file", modes, "no mode is allowed")
    return sorted(modes, key=lambda m: (len(m), m)), set(flags)


def load_buffers(directory, modes, flags):
    top = read(directory, "buffers.json")
    fields("buffers.json: file", top, ("buffers",))
    need("buffers.json: file", isinstance(top["buffers"], list) and top["buffers"],
         "buffers must be a list with entries")
    result, seen, symbols_seen = [], set(), {}
    for index, entry in enumerate(top["buffers"]):
        name = entry.get("name") if isinstance(entry, dict) else None
        where = f"buffers.json: {name if isinstance(name, str) else f'buffers[{index}]'}"
        fields(where, entry, ("name", "owner", "size", "align", "when", "dma", "symbols", "why"),
               ("use", "at", "grow", "rest"))
        need(where, named(name), "name must be lower case letters, digits and -")
        need(where, name not in seen, "name is used twice")
        seen.add(name)
        size, align, when = entry["size"], entry["align"], entry["when"]
        use, dma, grow = entry.get("use", "data"), entry["dma"], entry.get("grow", False)
        rest = entry.get("rest", False)
        need(where, isinstance(entry["owner"], str) and isinstance(entry["why"], str),
             "owner and why must be strings")
        need(where, integer(size) and size > 0, "size must be a positive integer")
        need(where, integer(align) and align > 0 and not align & (align - 1),
             "align must be a power of two")
        need(where, use in ("data", "code"), "use must be data or code")
        need(where, all(isinstance(v, bool) for v in (dma, grow, rest)), "dma, grow and rest must be true or false")
        at = address(where, entry["at"]) if "at" in entry else None
        need(where, at is None or not at % align, "at is not aligned")
        need(where, at is None or not grow, "a grow buffer cannot have a fixed address")
        need(where, strings(when) and when, "when must be a list of flags")
        need(where, "always" not in when or when == ["always"], "always stands alone")
        for flag in when:
            need(where, flag == "always" or flag in flags, f"unknown flag {flag!r}")
        need(where, strings(entry["symbols"]), "symbols must be a list of strings")
        need(where, not (rest and entry["symbols"]), "a rest buffer names no symbols")
        need(where, not (rest and grow), "a rest buffer cannot grow")
        need(where, not (rest and any(b.rest for b in result)), "a second rest buffer")
        for symbol in entry["symbols"]:
            parts = symbol.rpartition(":")
            need(where, parts[0] and parts[2], f"symbol {symbol!r} is not object:section")
            key = (plain_object(parts[0]), parts[2])
            need(where, key not in symbols_seen, f"symbol {symbol!r} is already named by {symbols_seen.get(key)}")
            symbols_seen[key] = name
        mask = 0
        for bit, mode in enumerate(modes):
            if "always" in when or set(when) & set(mode):
                mask |= 1 << bit
        need(where, mask, "alive in no allowed mode")
        result.append(Buffer(name, size, align, tuple(sorted(when)), use, dma, at, grow,
                             tuple(entry["symbols"]), mask, rest))
    result.sort(key=lambda b: b.name)
    growing = [b for b in result if b.grow]
    for index, a in enumerate(growing):
        for b in growing[index + 1:]:
            need(f"buffers.json: {b.name}", not a.mask & b.mask, f"grows in a mode where {a.name} grows too")
    return result


def load(directory, without=()):
    ranges, holes = load_chip(directory)
    modes, flags = load_modes(directory)
    buffers = load_buffers(directory, modes, flags)
    for name in without:
        need(f"chip.json: {name}", name in [r[0] for r in ranges], "--without names no such range")
    full = segments_of(ranges, holes)
    fixed = [b for b in buffers if b.at is not None]
    for b in fixed:
        need(f"buffers.json: {b.name}", any(s.lo <= b.at and b.at + b.size <= s.hi for s in eligible(b, full)),
             "at is not inside a usable range, or covers a hole")
    for index, a in enumerate(fixed):
        for b in fixed[index + 1:]:
            need(f"buffers.json: {b.name}",
                 not (a.mask & b.mask and a.at < b.at + b.size and b.at < a.at + a.size),
                 f"its fixed place overlaps {a.name}, alive in the same mode")
    return Model([r for r in ranges if r[0] not in without], holes, modes, buffers, sorted(without))


# Placement

def segments_of(ranges, holes):
    """Join touching ranges of equal use, then cut the holes out."""
    blocks = []
    for _, start, end, uses, _ in ranges:
        if blocks and blocks[-1].hi == start and blocks[-1].uses == uses:
            blocks[-1] = Segment(blocks[-1].lo, end, uses)
        else:
            blocks.append(Segment(start, end, uses))
    for low, high in holes:
        cut = []
        for s in blocks:
            if s.lo < low:
                cut.append(Segment(s.lo, min(s.hi, low), s.uses))
            if s.hi > high:
                cut.append(Segment(max(s.lo, high), s.hi, s.uses))
        blocks = cut
    return blocks


def eligible(buffer, segments):
    return [s for s in segments if buffer.use in s.uses and (not buffer.dma or "dma" in s.uses)]


def align_up(value, align):
    return (value + align - 1) & -align


def lowest(lo, hi, size, align, taken):
    """Lowest aligned place in lo..hi clear of the intervals in taken, sorted by start."""
    at = align_up(lo, align)
    for start, end in taken:
        if end <= at:
            continue
        if start >= at + size:
            break
        at = (end + align - 1) & -align
    return at if at + size <= hi else None


def highest(lo, hi, size, align, taken):
    at = (hi - size) & -align
    for start, end in sorted(taken, key=lambda t: -t[1]):
        if start >= at + size:
            continue
        if end <= at:
            break
        at = (start - size) & -align
    return at if at >= lo else None


def widest(segments, align, taken):
    """Largest aligned free block as (bytes, start)."""
    best = (0, 0)
    for s in segments:
        low = s.lo
        for start, end in taken + [(s.hi, s.hi)]:
            at = align_up(low, align)
            length = min(start, s.hi) - at
            if length > best[0]:
                best = (length, at)
            low = max(low, end)
    return best


class Problem:
    def __init__(self, buffers, segments):
        self.segments = segments
        self.buffers = {b.name: b for b in buffers}
        self.where = {b.name: eligible(b, segments) for b in buffers}
        self.against = {a.name: [b.name for b in buffers if b is not a and a.mask & b.mask]
                        for a in buffers}
        self.near = {name: set(others) for name, others in self.against.items()}
        self.fixed = {b.name: (b.at, b.size) for b in buffers if b.at is not None}
        self.free = [b for b in buffers if b.at is None and not b.grow]
        self.growing = [b for b in buffers if b.grow]

    def taken(self, name, placed):
        return sorted((placed[n][0], placed[n][0] + placed[n][1]) for n in self.against[name] if n in placed)

    def pass_over(self, order, policy):
        """Put each buffer at the first place it finds. Returns (placed, None) or (None, (name, short))."""
        by_size, top = policy
        placed = dict(self.fixed)
        # Everything placed, kept sorted by address: sorting it for each buffer is too slow.
        row = sorted((at, at + size, name) for name, (at, size) in placed.items())
        for name in order:
            b, near = self.buffers[name], self.near[name]
            taken = [(start, end) for start, end, other in row if other in near]
            # Ranges with fewer uses first, so that the versatile ones stay free.
            choices = sorted(self.where[name], key=lambda s: (len(s.uses), s.hi - s.lo if by_size else 0,
                                                             -s.lo if top else s.lo))
            for s in choices:
                at = (highest if top else lowest)(s.lo, s.hi, b.size, b.align, taken)
                if at is not None:
                    placed[name] = (at, b.size)
                    bisect.insort(row, (at, at + b.size, name))
                    break
            else:
                return None, (name, b.size - widest(choices, b.align, taken)[0])
        for b in self.growing:
            length, at = widest(self.where[b.name], b.align, self.taken(b.name, placed))
            if length < b.size:
                return None, (b.name, b.size - length)
            placed[b.name] = (at, length)
        return placed, None

    def grown(self, placed):
        return sum(placed[b.name][1] for b in self.growing)

    def greedy(self):
        """Several orders and directions, each repaired by moving what failed to the front."""
        free = self.free
        near = {n for b in self.growing for n in self.against[b.name]}
        keys = (lambda b: (-b.size,),
                lambda b: (-bin(b.mask).count("1"), -b.size),
                lambda b: (-len(self.against[b.name]), -b.size),
                lambda b: (b.name not in near, -bin(b.mask).count("1"), -b.size),
                lambda b: (-b.align, -b.size),
                lambda b: (-b.size * bin(b.mask).count("1"),))
        policies = ((False, False), (True, False), (False, True), (True, True))
        orders = [[b.name for b in sorted(free, key=lambda b: (key(b), b.name))] for key in keys]
        best, miss, passes = None, None, 0
        bound = self.bound()
        queue = [(order, policy) for order in orders for policy in policies]
        seen = set()
        limit = min(PASSES, max(len(queue), EFFORT // max(1, len(self.buffers))))
        while queue and passes < limit:
            order, policy = queue.pop(0)
            if (tuple(order), policy) in seen:
                continue
            seen.add((tuple(order), policy))
            placed, failed = self.pass_over(order, policy)
            passes += 1
            if placed is None:
                if miss is None or failed[1] < miss[1]:
                    miss = failed
                if failed[0] in order:
                    queue.append(([failed[0]] + [n for n in order if n != failed[0]], policy))
                continue
            if best is None or self.grown(placed) > self.grown(best):
                best = placed
                if self.grown(best) >= bound:
                    break
                # Try to push what stands beside a grow buffer out of its way.
                for name in order:
                    if name in near:
                        rest = [n for n in order if n != name]
                        queue += [([name] + rest, policy), (rest + [name], policy)]
        return best, miss

    def bound(self):
        """No grow buffer can be larger: its segment less what must be alive in it beside it."""
        total = 0
        for g in self.growing:
            best = 0
            for s in self.where[g.name]:
                forced = 0
                for bit in range(g.mask.bit_length()):
                    if not g.mask >> bit & 1:
                        continue
                    inside = movable = 0
                    elsewhere = set()
                    for name in self.against[g.name]:
                        b = self.buffers[name]
                        if not b.mask >> bit & 1:
                            continue
                        others = [t for t in self.where[name] if t != s]
                        if b.at is not None:
                            inside += b.size if s.lo <= b.at < s.hi else 0
                        elif not others:
                            inside += b.size
                        else:
                            movable += b.size
                            elsewhere.update(others)
                    room = sum(t.hi - t.lo for t in elsewhere)
                    forced = max(forced, inside + max(0, movable - room))
                best = max(best, s.hi - s.lo - forced)
            total += best
        return total

    def exact(self, sizes):
        """Try every arrangement of the movable buffers with these sizes. Complete.

        In a layout where nothing can move lower, placing in address order, each buffer
        at the lowest place of its segment, rebuilds that layout. Only that is searched."""
        names = sorted(sizes)
        dead = set()

        def search(placed, left, last):
            if not left:
                return placed
            above = []
            for name in left:
                b = self.buffers[name]
                taken = self.taken(name, placed)
                if all(lowest(max(s.lo, last[0]), s.hi, sizes[name], b.align, taken) is None
                       for s in self.where[name]):
                    return None
                above.append(tuple(t for t in taken if t[1] > last[0]))
            state = (left, last, tuple(above))
            if state in dead:
                return None
            tried = set()
            for name in left:
                b = self.buffers[name]
                kind = (sizes[name], b.align, b.use, b.dma, b.mask)
                if kind in tried:
                    continue
                tried.add(kind)
                taken = self.taken(name, placed)
                for s in self.where[name]:
                    at = lowest(s.lo, s.hi, sizes[name], b.align, taken)
                    if at is None or (at, name) < last:
                        continue
                    found = search({**placed, name: (at, sizes[name])},
                                   tuple(n for n in left if n != name), (at, name))
                    if found:
                        return found
            dead.add(state)
            return None

        return search(dict(self.fixed), tuple(names), (0, ""))

    def solve(self):
        best, miss = self.greedy()
        if len(self.free) > EXACT:
            return best, miss, False
        sizes = {b.name: b.size for b in self.free + self.growing}
        if best is None:
            best = self.exact(sizes)
            if best is None:
                return None, miss, True
        for g in self.growing:
            low, high = best[g.name][1], self.bound()
            sizes.update({b.name: best[b.name][1] for b in self.growing})
            while low < high:
                sizes[g.name] = (low + high + 1) // 2
                found = self.exact(sizes)
                if found:
                    best, low = found, sizes[g.name]
                else:
                    high = sizes[g.name] - 1
        return best, None, True


def living(buffers, bit):
    return [b for b in buffers if b.mask >> bit & 1]


def mode_name(mode):
    return "+".join(mode) or "no flags"


def no_fit(model, bit, short, headline):
    top = sorted(living(model.buffers, bit), key=lambda b: (-b.size, b.name))[:5]
    without = f" without {', '.join(model.dropped)}" if model.dropped else ""
    lines = [f"does not fit{without}: mode {mode_name(model.modes[bit])}: {short} bytes missing: {headline}",
             "largest living buffers: " + ", ".join(f"{b.name} {b.size}" for b in top)]
    raise NoFit("\n".join(lines))


def shortage(model, problem):
    """The mode in which more must be alive than the ranges it can use hold, if there is one."""
    worst = None
    sets = sorted({tuple(problem.where[b.name]) for b in model.buffers},
                  key=lambda t: [(s.lo, s.hi) for s in t])
    for bit in range(len(model.modes)):
        for usable in sets:
            alive = sum(b.size for b in living(model.buffers, bit)
                        if set(problem.where[b.name]) <= set(usable))
            short = alive - sum(s.hi - s.lo for s in usable)
            if short > 0 and (worst is None or short > worst[1]):
                worst = (bit, short)
    return worst


def place(model):
    """Return {name: (address, size)} or raise NoFit."""
    problem = Problem(model.buffers, segments_of(model.ranges, model.holes))
    deficit = shortage(model, problem)
    if deficit:
        no_fit(model, *deficit, "more is alive than the usable ranges hold")
    for b in model.buffers:
        if b.at is not None and not any(s.lo <= b.at and b.at + b.size <= s.hi for s in problem.where[b.name]):
            bit = (b.mask & -b.mask).bit_length() - 1
            inside = sum(max(0, min(b.at + b.size, s.hi) - max(b.at, s.lo)) for s in problem.where[b.name])
            no_fit(model, bit, b.size - inside, f"{b.name} is fixed at 0x{b.at:08X}, outside what is left")
    placed, miss, proven = problem.solve()
    if placed is None:
        name, short = miss
        buffer = problem.buffers[name]
        bit = max((i for i in range(len(model.modes)) if buffer.mask >> i & 1),
                  key=lambda i: (sum(b.size for b in living(model.buffers, i)), -i))
        verdict = "no arrangement exists" if proven else "no arrangement was found"
        no_fit(model, bit, short, f"{verdict}, {name} is that much larger than the largest gap left")
    return placed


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
        for _, start, end, uses, _ in sorted(model.ranges, key=lambda r: r[1]):
            if start <= covered < end and kind in (None, uses) and b.use in uses and (not b.dma or "dma" in uses):
                covered, kind = end, uses
        if covered < at + size:
            wrong.append(f"{b.name}: outside its ranges")
    for mode in model.modes:
        alive = [b.name for b in model.buffers
                 if b.name in placed and (b.when == ("always",) or any(f in mode for f in b.when))]
        alive.sort(key=lambda n: (placed[n][0], n))
        end, owner = 0, None
        for name in alive:
            at, size = placed[name]
            if at < end:
                wrong.append(f"{name}: overlaps {owner} in mode {mode_name(mode)}")
            if at + size > end:
                end, owner = at + size, name
    return wrong


# Reports

def report(model, placed):
    segments = segments_of(model.ranges, model.holes)
    data = [s for s in segments if "data" in s.uses]
    total = sum(s.hi - s.lo for s in data)
    lines = [f"{len(model.buffers)} buffers, {len(model.modes)} allowed modes, {total} bytes of data RAM"]
    if model.dropped:
        lines.append("left out: " + ", ".join(model.dropped))
    code_only = sum(s.hi - s.lo for s in segments if "data" not in s.uses)
    if code_only:
        lines.append(f"code only, not counted below: {code_only} bytes")
    rows = {}
    for bit, mode in enumerate(model.modes):
        alive = living(model.buffers, bit)
        taken = sorted((placed[b.name][0], placed[b.name][0] + placed[b.name][1]) for b in alive)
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
        marks += [f"untested {r[0]}" for r in model.ranges if not r[4] and at < r[2] and r[1] < at + size]
        tail = f"  [{', '.join(marks)}]" if marks else ""
        lines.append(f"0x{at:08X} 0x{at + size:08X} {size:>8}  {b.name:<20}{' '.join(b.when)}{tail}")
    problem = Problem(model.buffers, segments)
    for g in problem.growing:
        at, size = placed[g.name]
        lines += ["", f"Grow: {g.name} gets {size} bytes at 0x{at:08X}, at least {g.size} were asked"]
    if problem.growing:
        bound = problem.bound()
        lines.append(f"Upper bound for grow buffers {bound}, short of it by {bound - problem.grown(placed)}")
    return "\n".join(lines) + "\n"


def outputs(model, placed):
    """A data buffer gets ram_ on the data bus. Code gets iram_ too, on the instruction bus."""
    ld = [f"/* {MADE_BY} */"]
    header = [f"/* {MADE_BY} */", "#ifndef RAM_PLAN_H", "#define RAM_PLAN_H", ""]
    for b in model.buffers:
        at, size = placed[b.name]
        symbol = b.name.replace("-", "_")
        macro = f"RAM_{symbol.upper()}_SIZE"
        views = [] if in_code(at) else [(f"ram_{symbol}", at)]
        if b.use == "code" and in_code(at):
            views.append((f"iram_{symbol}", at))
        elif b.use == "code" and ALIASED[0] <= at < ALIASED[1]:
            views.append((f"iram_{symbol}", at + IBUS))
        header.append(f"#define {macro} {size}")
        for view, where in views:
            ld.append(f"{view} = 0x{where:08X};")
            header.append(f"extern _Alignas({b.align}) unsigned char {view}[{macro}];")
    header += ["", "#endif"]
    return {"ram_plan.ld": "\n".join(ld) + "\n", "ram_plan.h": "\n".join(header) + "\n"}


# The link map

def plain_object(path):
    """File name without the build's running number, which changes between builds."""
    name = path.rsplit("/", 1)[-1]
    member = re.search(r"\((.+)\)$", name)
    return re.sub(r"(^|-)\d+-", r"\1", member[1] if member else name)


def read_map(path):
    """Output sections (name, address, size) and input sections
    (output, section, address, size, object, padding the linker put in front)."""
    try:
        text = Path(path).read_text(encoding="utf-8", errors="replace")
    except OSError as error:
        raise Refused(f"{Path(path).name}: file: {error.strerror}") from None
    _, found, body = text.partition("Linker script and memory map")
    need(f"{Path(path).name}: file", found, "not a GNU ld link map")
    outputs_, inputs, current, pending, fill = [], [], None, None, 0
    for line in body.splitlines():
        # A long name stands alone and its numbers follow on the next line.
        if pending:
            line, pending = f"{pending} {line.strip()}", None
        if re.fullmatch(r" ?(\.\S+|COMMON)", line):
            pending = line
            continue
        top = re.match(r"(\.\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)", line)
        if top:
            current, fill = top[1], 0
            outputs_.append((current, int(top[2], 16), int(top[3], 16)))
            continue
        if line and not line[0].isspace():
            current = None
        padding = re.match(r" \*fill\*\s+0x[0-9a-f]+\s+0x([0-9a-f]+)", line)
        if padding:
            # Kept for the next input section. Fill with none behind it, as the
            # room for the stack is, never counts.
            fill += int(padding[1], 16)
        part = re.match(r" (\.\S+|COMMON)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$", line)
        if part and current and int(part[3], 16):
            inputs.append((current, part[1], int(part[2], 16), int(part[3], 16), plain_object(part[4]), fill))
            fill = 0
    return outputs_, inputs


def in_data(at):
    return 0x3FC80000 <= at < 0x3FD00000


def in_code(at):
    return 0x40370000 <= at < 0x403E0000


def compare(model, path):
    """The text, and whether the map holds anything that buffers.json does not say."""
    tops, parts = read_map(path)
    data = [(n, s) for n, a, s in tops if in_data(a) and s]
    code = [(n, s) for n, a, s in tops if in_code(a) and s]
    need(f"{Path(path).name}: file", data, "no output section in internal RAM")
    lines = ["Link map: static RAM today"]
    lines += [f"  {kind} {name:<12}{size:>9}" for kind, group in (("code", code), ("data", data))
              for name, size in group]
    lines.append(f"  today's total {sum(s for _, s in code + data):>12}")
    lines.append(f"  declared total {sum(b.size for b in model.buffers):>11}  (every buffer, nothing shared)")
    claimed, differ, gone = {}, [], []
    for b in model.buffers:
        size, missing = 0, []
        for symbol in b.symbols:
            obj, _, section = symbol.rpartition(":")
            wanted = plain_object(obj)
            hits = [i for i, p in enumerate(parts) if p[1] == section and wanted in ("*", p[4])]
            where = f"buffers.json: {b.name}"
            if obj == "*":
                found = ", ".join(f"{parts[i][4]} at 0x{parts[i][2]:08X}, {parts[i][3]} bytes" for i in hits)
                need(where, len(hits) == 1,
                     f"symbol {symbol!r} must match one input section, it matches {len(hits)}: {found or 'none'}")
            for i in hits:
                need(where, i not in claimed, f"symbol {symbol!r} is already counted for {claimed.get(i)}")
                claimed[i] = b.name
            size += sum(parts[i][3] for i in hits)
            if not hits:
                missing.append(symbol)
        gone += [f"  {b.name}: {symbol}" for symbol in missing]
        if b.symbols and not missing and size != b.size:
            differ.append(f"  {b.name}: declared {b.size}, map {size}, {size - b.size:+}")
    for b in model.buffers:
        if b.rest:
            small = sum(p[3] + p[5] for i, p in enumerate(parts)
                        if i not in claimed and in_data(p[2]) and p[3] < SMALL)
            lines.append(f"  {b.name}: {small} bytes of small static data, budget {b.size}")
            if small > b.size:
                differ.append(f"  {b.name}: budget {b.size}, map {small}, {small - b.size:+}")
    unnamed = sorted(((p[3], p[4], p[1]) for i, p in enumerate(parts)
                      if i not in claimed and in_data(p[2]) and p[3] >= SMALL),
                     key=lambda u: (-u[0], u[1], u[2]))
    for title, group in (("Declared size differs", differ), ("Declared symbol not in the map", gone),
                         (f"Static data of {SMALL} bytes or more that no buffer names, {sum(u[0] for u in unnamed)} bytes",
                          [f"  {size:>7}  {obj}:{section}" for size, obj, section in unnamed])):
        lines += ["", title] + (group or ["  none"])
    return "\n".join(lines) + "\n", bool(differ or gone or unnamed)


def main(argv=None, directory=HERE):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", metavar="DIR", help="write ram_plan.ld and ram_plan.h")
    parser.add_argument("--map", metavar="FILE", help="compare with a link map")
    parser.add_argument("--strict", action="store_true", help="with --map: exit 1 on any difference")
    parser.add_argument("--data", metavar="DIR", help="read chip.json, modes.json and buffers.json from here")
    parser.add_argument("--without", metavar="NAME", action="append", default=[], help="leave a range out")
    args = parser.parse_args(argv)
    try:
        need("--strict", args.map or not args.strict, "only together with --map")
        model = load(Path(args.data) if args.data else directory, args.without)
        placed = place(model)
        wrong = check(model, placed)
        if wrong:
            for line in wrong:
                print(f"planner bug: {line}", file=sys.stderr)
            return 3
        text, stale = compare(model, args.map) if args.map else (None, False)
        if args.strict and stale:
            sys.stdout.write(text)
            print("buffers.json does not match the link map", file=sys.stderr)
            return 1
        if args.write:
            try:
                out = Path(args.write)
                out.mkdir(parents=True, exist_ok=True)
                for name, body in outputs(model, placed).items():
                    (out / name).write_text(body, encoding="utf-8")
            except OSError as error:
                raise Refused(f"{args.write}: --write: {error.strerror}") from None
        if text:
            sys.stdout.write(text)
        elif not args.write:
            sys.stdout.write(report(model, placed))
    except Refused as error:
        print(error, file=sys.stderr)
        return 2
    except NoFit as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
