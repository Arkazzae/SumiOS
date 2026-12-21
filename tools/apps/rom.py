"""ESP32-S3 rev0 ROM call gates used by SumiOS packages.

Addresses come from __call_<name> in esp-rom-elfs 20260528, esp32s3_rev0_rom.elf.
The file's SHA-256 is c0ce0f338d1de1bdc6efbef1591779a2a42c1ab7d759d3c6ae8ae63a7dd34cfd.
Run this module with the ELF path to verify the pinned entries. The functions apps may call are in docs/reference/c-library.md.
"""

# Only functions that operate on caller-provided data. For example, strdup allocates
# and strtol uses the ROM's errno, so neither belongs in an app.
LIBC = {
    "memset": 0x400011e8,
    "memcpy": 0x400011f4,
    "memmove": 0x40001200,
    "memcmp": 0x4000120c,
    "bzero": 0x40001260,
    "memccpy": 0x40001338,
    "memchr": 0x40001344,
    "strcpy": 0x40001218,
    "strncpy": 0x40001224,
    "strcmp": 0x40001230,
    "strncmp": 0x4000123c,
    "strlen": 0x40001248,
    "strnlen": 0x400013f8,
    "strstr": 0x40001254,
    "strcat": 0x40001374,
    "strncat": 0x400013e0,
    "strchr": 0x4000138c,
    "strrchr": 0x40001404,
    "strcspn": 0x40001398,
    "strspn": 0x4000141c,
    "strlcat": 0x400013b0,
    "strlcpy": 0x400013bc,
    "strsep": 0x40001410,
    "strtok_r": 0x40001428,
    "abs": 0x40001458,
    "labs": 0x40001470,
    "div": 0x40001464,
    "ldiv": 0x4000147c,
    "qsort": 0x40001488,
}

LIBGCC = {
    "__absvdi2": 0x4000216c,
    "__absvsi2": 0x40002178,
    "__adddf3": 0x40002184,
    "__addsf3": 0x40002190,
    "__addvdi3": 0x4000219c,
    "__addvsi3": 0x400021a8,
    "__ashldi3": 0x400021b4,
    "__ashrdi3": 0x400021c0,
    "__bswapdi2": 0x400021cc,
    "__bswapsi2": 0x400021d8,
    "__clear_cache": 0x400021e4,
    "__clrsbdi2": 0x400021f0,
    "__clrsbsi2": 0x400021fc,
    "__clzdi2": 0x40002208,
    "__clzsi2": 0x40002214,
    "__cmpdi2": 0x40002220,
    "__ctzdi2": 0x4000222c,
    "__ctzsi2": 0x40002238,
    "__divdc3": 0x40002244,
    "__divdf3": 0x40002250,
    "__divdi3": 0x4000225c,
    "__divsc3": 0x40002268,
    "__divsf3": 0x40002274,
    "__divsi3": 0x40002280,
    "__eqdf2": 0x4000228c,
    "__eqsf2": 0x40002298,
    "__extendsfdf2": 0x400022a4,
    "__ffsdi2": 0x400022b0,
    "__ffssi2": 0x400022bc,
    "__fixdfdi": 0x400022c8,
    "__fixdfsi": 0x400022d4,
    "__fixsfdi": 0x400022e0,
    "__fixsfsi": 0x400022ec,
    "__fixunsdfsi": 0x400022f8,
    "__fixunssfdi": 0x40002304,
    "__fixunssfsi": 0x40002310,
    "__floatdidf": 0x4000231c,
    "__floatdisf": 0x40002328,
    "__floatsidf": 0x40002334,
    "__floatsisf": 0x40002340,
    "__floatundidf": 0x4000234c,
    "__floatundisf": 0x40002358,
    "__floatunsidf": 0x40002364,
    "__floatunsisf": 0x40002370,
    "__gcc_bcmp": 0x4000237c,
    "__gedf2": 0x40002388,
    "__gesf2": 0x40002394,
    "__gtdf2": 0x400023a0,
    "__gtsf2": 0x400023ac,
    "__ledf2": 0x400023b8,
    "__lesf2": 0x400023c4,
    "__lshrdi3": 0x400023d0,
    "__ltdf2": 0x400023dc,
    "__ltsf2": 0x400023e8,
    "__moddi3": 0x400023f4,
    "__modsi3": 0x40002400,
    "__muldc3": 0x4000240c,
    "__muldf3": 0x40002418,
    "__muldi3": 0x40002424,
    "__mulsc3": 0x40002430,
    "__mulsf3": 0x4000243c,
    "__mulsi3": 0x40002448,
    "__mulvdi3": 0x40002454,
    "__mulvsi3": 0x40002460,
    "__nedf2": 0x4000246c,
    "__negdf2": 0x40002478,
    "__negdi2": 0x40002484,
    "__negsf2": 0x40002490,
    "__negvdi2": 0x4000249c,
    "__negvsi2": 0x400024a8,
    "__nesf2": 0x400024b4,
    "__paritysi2": 0x400024c0,
    "__popcountdi2": 0x400024cc,
    "__popcountsi2": 0x400024d8,
    "__powidf2": 0x400024e4,
    "__powisf2": 0x400024f0,
    "__subdf3": 0x400024fc,
    "__subsf3": 0x40002508,
    "__subvdi3": 0x40002514,
    "__subvsi3": 0x40002520,
    "__truncdfsf2": 0x4000252c,
    "__ucmpdi2": 0x40002538,
    "__udiv_w_sdiv": 0x40002568,
    "__udivdi3": 0x40002544,
    "__udivmoddi4": 0x40002550,
    "__udivsi3": 0x4000255c,
    "__umoddi3": 0x40002574,
    "__umodsi3": 0x40002580,
    "__unorddf2": 0x4000258c,
    "__unordsf2": 0x40002598,
}


def verify(path):
    from pathlib import Path
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from xtensa_elf import Elf

    calls = {}
    for symbol in Elf(Path(path).read_bytes()).symbols():
        if symbol.name.startswith("__call_"):
            calls.setdefault(symbol.name[7:], []).append(symbol.value)
    for name, address in {**LIBC, **LIBGCC}.items():
        if calls.get(name) != [address]:
            raise SystemExit(f"{path}: expected __call_{name} at {address:#x}")


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    verify(parser.parse_args().elf)
