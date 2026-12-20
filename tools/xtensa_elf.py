"""Sections, symbols and RELA entries in the little-endian ELF32 files we build."""
import struct
from typing import NamedTuple

HEADER = struct.Struct("<16sHH5I6H")
SECTION = struct.Struct("<10I")
SYMBOL = struct.Struct("<IIIBBH")
RELOCATION = struct.Struct("<IIi")
OBJECT, EXECUTABLE = 1, 2
PROGBITS, SYMTAB, STRTAB, RELA, NOBITS, REL = 1, 2, 3, 4, 8, 9
UNDEFINED, ABSOLUTE, COMMON = 0, 0xfff1, 0xfff2


class Section(NamedTuple):
    name: str
    kind: int
    flags: int
    address: int
    offset: int
    size: int
    link: int
    info: int
    alignment: int
    stride: int


class Symbol(NamedTuple):
    name: str
    value: int
    kind: int
    section: int
    size: int


def string(table, offset):
    end = table.find(b"\0", offset)
    if end < 0:
        raise ValueError("Invalid ELF string offset or terminator")
    return table[offset:end].decode("utf-8")


class Elf:
    def __init__(self, data, kind=EXECUTABLE):
        if len(data) < HEADER.size or data[:7] != b"\x7fELF\1\1\1":
            raise ValueError("Expected a little-endian ELF32 file")
        (_, file_type, machine, version, self.entry, programs, table, _, header_size,
         program_stride, program_count, stride, count, names) = HEADER.unpack_from(data)
        if (file_type, machine, version, header_size) != (kind, 94, 1, HEADER.size):
            raise ValueError("Unexpected Xtensa ELF type, architecture or version")
        self.kind = kind
        if (stride != SECTION.size or names >= count or table < HEADER.size
                or table + count * stride > len(data)):
            raise ValueError("Invalid ELF section table")
        protected = [(0, HEADER.size), (table, table + count * stride)]
        if program_count:
            end = programs + program_count * program_stride
            if (program_stride != 32 or end > len(data) or
                    any(programs < b and a < end for a, b in protected)):
                raise ValueError("Invalid ELF program table")
            protected.append((programs, end))
        rows = [SECTION.unpack_from(data, table + i * stride) for i in range(count)]
        for _, tag, _, _, offset, size, *_ in rows:
            if tag != NOBITS and size and (offset + size > len(data) or
                    any(offset < b and a < offset + size for a, b in protected)):
                raise ValueError("Invalid ELF section extent")
        self.data = data
        strings = b"\0"
        if names:
            if rows[names][1] != STRTAB:
                raise ValueError("Invalid section name table")
            start, size = rows[names][4:6]
            strings = data[start:start + size]
        self.sections = [Section(string(strings, row[0]), *row[1:]) for row in rows]

    def contents(self, section):
        if section.kind == NOBITS:
            raise ValueError("An uninitialized ELF section has no file contents")
        return self.data[section.offset:section.offset + section.size]

    def section(self, name):
        matches = [s for s in self.sections if s.name == name]
        if len(matches) != 1:
            raise ValueError(f"Expected one ELF section named {name}")
        return matches[0]

    def symbols(self):
        table = self.section(".symtab")
        if (table.kind != SYMTAB or table.stride != SYMBOL.size or table.size % SYMBOL.size
                or table.link >= len(self.sections) or self.sections[table.link].kind != STRTAB):
            raise ValueError("Invalid ELF symbol table")
        strings = self.contents(self.sections[table.link])
        for name, value, size, info, _, index in SYMBOL.iter_unpack(self.contents(table)):
            if index >= len(self.sections) and index not in (ABSOLUTE, COMMON):
                raise ValueError("Invalid symbol section index")
            yield Symbol(string(strings, name), value, info & 15, index, size)

    def constant(self, name):
        """Return the bytes of a single defined read-only object by name."""
        found = [s for s in self.symbols() if s.name == name and s.kind == 1]
        if len(found) != 1 or not 0 < found[0].section < len(self.sections):
            raise ValueError(f"Expected a single defined ELF object {name}")
        value = found[0]
        section = self.sections[value.section]
        start = value.value - (section.address if self.kind == EXECUTABLE else 0)
        if (section.kind != PROGBITS or section.flags & 1 or not value.size or
                start < 0 or start + value.size > section.size):
            raise ValueError(f"Invalid ELF constant {name}")
        return self.contents(section)[start:start + value.size]

    def relocations(self):
        table = self.section(".symtab")
        symbols = list(self.symbols())
        for s in self.sections:
            if s.kind not in (REL, RELA):
                continue
            if (s.kind != RELA or s.stride != RELOCATION.size or s.size % s.stride
                    or s.info >= len(self.sections) or s.link >= len(self.sections)
                    or self.sections[s.link] != table):
                raise ValueError("Invalid or unsupported relocation table")
            for offset, info, addend in RELOCATION.iter_unpack(self.contents(s)):
                if info >> 8 >= len(symbols):
                    raise ValueError("Invalid relocation symbol")
                yield self.sections[s.info], offset, info & 255, symbols[info >> 8], addend
