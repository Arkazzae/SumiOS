"""The linker's statement for what stays in internal RAM (boot/resident.list),
and with --map the check that each name of the list was among what was
linked. With --sram0, for an image with a RAM plan, what follows the line
@sram0 goes to SRAM0 instead of the window. Run by the build (sources.sh)."""
import argparse
import fnmatch
import re
import sys
from pathlib import Path

# An input section in ld's map, also a discarded one. The name may stand alone on its line.
SECTION = re.compile(r"^ (\.\S+)(?:\s+|\s*\n\s+)0x([0-9a-f]+)\s+0x[0-9a-f]+ (\S+)$", re.M)


# What some link names as a source. Its object's name says nothing about it.
BY_NAME = {"effects.c", "enter.c", "flash.c", "i2s.c", "idle.S", "memory.c", "ram_start.c", "scheduler.c", "start.S"}
MARK = "@sram0"
# Where the two output sections may lie (memory.ld).
WINDOW = (0x40380000, 0x40390000)
SRAM0 = (0x40374000, 0x40378000)


def entries(text):
    """(file, name) of the list, without the marker. A library's member has no name."""
    for line in text.splitlines():
        words = line.split("#")[0].split()
        if not words or words == [MARK]:
            continue
        file, names = words[0].removesuffix(":"), words[1:]
        if file.startswith("libgcc:") and not names:
            yield file, None
        elif words[0].endswith(":") and names:
            for name in names:
                yield file, name
        else:
            raise ValueError(f"resident.list: cannot read: {line}")


def objects(file):
    """The patterns of the objects that a file is compiled to: numbered for
    the board, plain for the services, and the compiler's own temporary name
    for a source that a link names."""
    if file.startswith("libgcc:"):
        return ["*libgcc.a:" + file.partition(":")[2]]
    if file.endswith(".a"):
        return [f"*/{file}:"]
    named = [f"*-{file}.o", f"*/{file.removesuffix('.c')}.o"]
    return named + ["*cc??????.o"] if file in BY_NAME else named


def sections(name):
    """The patterns of a function's sections with their constants: its own,
    what the compiler split off it and its cold part."""
    if name is None:
        return [".literal", ".literal.*", ".text", ".text.*"]
    if name.startswith("."):
        return [name]
    return [f"{kind}{part}" for kind in (".literal", ".text") for part in
            (f".{name}", f".{name}.*", f".{name}$*", f".unlikely.{name}", f".unlikely.{name}.*", f".unlikely.{name}$*")]


def split(text):
    """The entries before the marker and those behind it."""
    lines = text.splitlines()
    marks = [i for i, line in enumerate(lines) if line.split("#")[0].split() == [MARK]]
    if len(marks) > 1:
        raise ValueError(f"resident.list: {MARK} twice")
    at = marks[0] if marks else len(lines)
    return list(entries("\n".join(lines[:at]))), list(entries("\n".join(lines[at + 1:])))


def inputs(listed):
    """The input statements of these entries."""
    lines, files = [], {}
    # The vectors last: what stands before their 1 KiB boundary fills the gap.
    for file, name in sorted(listed, key=lambda e: bool(e[1]) and e[1].startswith(".")):
        files.setdefault((file, bool(name) and name.startswith(".")), []).extend(sections(name))
    for (file, _), names in files.items():
        for pattern in objects(file):
            # The shell's objects run from flash whole, whatever their functions are called.
            without = "" if file.startswith("libgcc:") else "EXCLUDE_FILE(*s3shell-*.o) "
            lines.append(f"        {pattern}({without}{' '.join(names)})")
    return lines


def statement(window, sram0=None):
    """sram0 is None for an image that has the window alone."""
    # ram.ld's own .text takes nothing, and makes no section as long as this
    # one ends where it would align to.
    lines = ["/* Made by resident.py from resident.list. */", "SECTIONS {", "    .text : {",
             "        *(.text.boot)", *inputs(window), "        . = ALIGN(4);", "    } >iram"]
    if sram0 is not None:
        lines += ["    .sram0 : {", *inputs(sram0), "        . = ALIGN(4);", "    } >sram0"]
    return "\n".join(lines + ["}"]) + "\n"


def missing(listed, text, place=None):
    """What is wrong with these entries in this map: no input section answers
    to one, or, with a place, none of those that were linked lies in it."""
    found = [(section, int(at, 16), obj) for section, at, obj in SECTION.findall(text) if "s3shell-" not in obj]
    wrong = []
    for file, name in listed:
        if file.startswith("libgcc:"):
            hits = [at for _, at, obj in found if obj.endswith(f"libgcc.a({file.partition(':')[2]})")]
        else:
            # The map has the member of a library behind its name.
            hits = [at for section, at, obj in found
                    if any(fnmatch.fnmatchcase(obj, p.replace(".a:", ".a(*)")) for p in objects(file)) and
                    any(fnmatch.fnmatchcase(section, p) for p in sections(name))]
        what = f"{file}: {name or 'the member'}"
        if not hits:
            wrong.append(f"{what} is in the list and not in the image")
        # The linker lists what it discarded at address zero.
        elif place and any(hits) and not any(place[0] <= at < place[1] for at in hits):
            wrong.append(f"{what} is at 0x{max(hits):08X}, not in the section that the list gives it")
    return wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("list", type=Path)
    parser.add_argument("--map", type=Path, help="check the list against this link map")
    parser.add_argument("--sram0", action="store_true", help="what follows @sram0 goes to SRAM0")
    args = parser.parse_args()
    text = args.list.read_text()
    window, sram0 = split(text) if args.sram0 else (list(entries(text)), None)
    if not args.map:
        sys.stdout.write(statement(window, sram0))
        return 0
    mapped = args.map.read_text()
    wrong = missing(window, mapped, WINDOW if args.sram0 else None)
    if sram0 is not None:
        wrong += missing(sram0, mapped, SRAM0)
    for line in wrong:
        print(f"resident: {line}", file=sys.stderr)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
