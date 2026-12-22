"""The linker's statement for what stays in internal RAM (boot/resident.list),
and with --map the check that each name of the list was among what was
linked. Run by the build (sources.sh)."""
import argparse
import fnmatch
import re
import sys
from pathlib import Path

# An input section in ld's map, also a discarded one. The name may stand alone on its line.
SECTION = re.compile(r"^ (\.\S+)(?:\s+|\s*\n\s+)0x[0-9a-f]+\s+0x[0-9a-f]+ (\S+)$", re.M)


# What some link names as a source. Its object's name says nothing about it.
BY_NAME = {"effects.c", "flash.c", "i2s.c", "idle.S", "memory.c", "ram_start.c", "scheduler.c", "start.S"}


def entries(text):
    """(file, name) of the list. A library's member has no name."""
    for line in text.splitlines():
        words = line.split("#")[0].split()
        if not words:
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


def statement(listed):
    lines = ["/* Made by resident.py from resident.list. */", "SECTIONS {", "    .text : {",
             "        *(.text.boot)"]
    files = {}
    # The vectors last: what stands before their 1 KiB boundary fills the gap.
    for file, name in sorted(listed, key=lambda e: bool(e[1]) and e[1].startswith(".")):
        files.setdefault((file, bool(name) and name.startswith(".")), []).extend(sections(name))
    for (file, _), names in files.items():
        for pattern in objects(file):
            # The shell's objects run from flash whole, whatever their functions are called.
            without = "" if file.startswith("libgcc:") else "EXCLUDE_FILE(*s3shell-*.o) "
            lines.append(f"        {pattern}({without}{' '.join(names)})")
    # ram.ld's own .text takes nothing, and makes no section as long as this
    # one ends where it would align to.
    return "\n".join(lines + ["        . = ALIGN(4);", "    } >iram", "}"]) + "\n"


def missing(listed, text):
    """The entries of the list that no input section of this map answers to."""
    found = [(section, obj) for section, obj in SECTION.findall(text) if "s3shell-" not in obj]
    wrong = []
    for file, name in listed:
        if file.startswith("libgcc:"):
            there = any(obj.endswith(f"libgcc.a({file.partition(':')[2]})") for _, obj in found)
        else:
            there = any(any(fnmatch.fnmatchcase(obj, p) for p in objects(file)) and
                        any(fnmatch.fnmatchcase(section, p) for p in sections(name))
                        for section, obj in found)
        if not there:
            wrong.append(f"{file}: {name or 'the member'}")
    return wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("list", type=Path)
    parser.add_argument("--map", type=Path, help="check the list against this link map")
    args = parser.parse_args()
    listed = list(entries(args.list.read_text()))
    if not args.map:
        sys.stdout.write(statement(listed))
        return 0
    wrong = missing(listed, args.map.read_text())
    for line in wrong:
        print(f"resident: {line} is in the list and not in the image", file=sys.stderr)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
