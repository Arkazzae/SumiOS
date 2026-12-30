#!/usr/bin/env python3
"""Signing for an SSH login, in the code compiled for the chip: no branch and no address may depend on
the key.

The project's sources are compiled with its compiler and options and linked at a fixed address. The
instructions become a C program of the host, which runs them with a stack and memory of its own and
hashes the address of every instruction and of every byte read or written. Many keys sign one message.
Each signature has to be the one of OpenSSL, so what ran was signing, and each hash the same. Nothing
of the key may stay in memory. Then one more run with a branch on a key bit has to give another hash,
or the check itself is broken.

It counts instructions and addresses, and takes the chip's multiplier to need the same time for all
values. Nobody has measured time on a device.

Usage: ssh_time.py OUT_DIR. Skips without the Xtensa compiler.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ["ssh/ed25519.c", "tls/curve.c", "crypto/bn.c", "crypto/bn_soft.c", "crypto/sha512.c",
           "crypto/sha512_soft.c", "memory.c"]
# As in sources.sh.
FLAGS = ["-Os", "-ffreestanding", "-fno-tree-loop-distribute-patterns", "-mlongcalls", "-mtext-section-literals",
         "-ffunction-sections", "-fdata-sections"]
BASE = 0x10000
# What the C program calls. The last one is for the check of the check.
ENTRY = """
#include "ssh/ed25519.h"
void start(ed_sign_t *j, const uint8_t *seed) { ed_sign_start(j, seed); }
int step(ed_sign_t *j, const void *m, size_t n) { return ed_sign_step(j, m, n, 32); }
int result(ed_sign_t *j, const void *m, size_t n, uint8_t *out) { return ed_sign_result(j, m, n, out, out + 32); }
void leak(const uint8_t *seed, volatile uint8_t *out) { if (seed[7] & 1) *out = 1; }
"""


def signed(value):
    return f"(int32_t)({value})"


def translate(listing):
    """The body of a switch over the program counter, a case for each instruction."""
    code, last, open_loops = [], None, {}
    for line in listing.splitlines():
        m = re.match(r"\s*([0-9a-f]+):\t[0-9a-f ]+\t(\S+)(?:\s+(.*))?$", line)
        if m:
            last = (int(m[1], 16), m[2], [a.strip() for a in re.sub(r"<.*?>|\(.*?\)", "", m[3] or "").split(",")])
            code.append(last)
    out = []
    for i, (pc, op, args) in enumerate(code):
        after = code[i + 1][0] if i + 1 < len(code) else pc + 3
        r = [f"R({a[1:]})" if re.fullmatch(r"a\d+", a) else a for a in args]
        text = instruction(op.removesuffix(".n"), r, after, open_loops)
        # The end of a zero-overhead loop is where the instruction before it falls through.
        back = f" if (pc == loop_end && loops) {{ --loops; pc = loop_start; }}" if after in open_loops else ""
        out.append(f"case {pc:#x}: pc = {after:#x}; {text}{back} break;")
    return "\n".join(out)


def instruction(op, r, after, loops):
    jump = lambda condition, to: f"if ({condition}) pc = 0x{to};"
    binary = {"add": "{1} + {2}", "sub": "{1} - {2}", "and": "{1} & {2}", "or": "{1} | {2}", "xor": "{1} ^ {2}",
              "addx2": "{1} * 2 + {2}", "addx4": "{1} * 4 + {2}", "addx8": "{1} * 8 + {2}", "subx2": "{1} * 2 - {2}",
              "subx4": "{1} * 4 - {2}", "subx8": "{1} * 8 - {2}", "mull": "{1} * {2}",
              "muluh": "(uint32_t)((uint64_t){1} * {2} >> 32)", "mul16u": "({1} & 65535) * ({2} & 65535)",
              "saltu": "{1} < {2}", "salt": "(int32_t){1} < (int32_t){2}", "minu": "{1} < {2} ? {1} : {2}",
              "maxu": "{1} > {2} ? {1} : {2}", "addi": "{1} + (uint32_t){2}", "addmi": "{1} + (uint32_t){2}",
              "mov": "{1}", "movi": "(uint32_t){1}", "neg": "0 - {1}", "slli": "{1} << {2}", "srli": "{1} >> {2}",
              "srai": "(uint32_t)((int32_t){1} >> {2})", "extui": "{1} >> {2} & ((1u << {3}) - 1)",
              "src": "(uint32_t)(((uint64_t){1} << 32 | {2}) >> sar)",
              "sll": "(uint32_t)((uint64_t){1} << (32 - sar))", "srl": "(uint32_t)((uint64_t){1} >> sar)",
              "sra": "(uint32_t)((int64_t)(int32_t){1} >> sar)", "nsau": "{1} ? (uint32_t)__builtin_clz({1}) : 32"}
    if op in binary:
        return f"{r[0]} = " + binary[op].format(*r) + ";"
    test = {"beq": "{0} == {1}", "bne": "{0} != {1}", "bltu": "{0} < {1}", "bgeu": "{0} >= {1}",
            "blt": "(int32_t){0} < (int32_t){1}", "bge": "(int32_t){0} >= (int32_t){1}", "beqi": "{0} == (uint32_t){1}",
            "bnei": "{0} != (uint32_t){1}", "bltui": "{0} < {1}", "bgeui": "{0} >= {1}",
            "blti": "(int32_t){0} < {1}", "bgei": "(int32_t){0} >= {1}", "bany": "{0} & {1}", "bnone": "!({0} & {1})",
            "ball": "!(~{0} & {1})", "bnall": "~{0} & {1}", "bbci": "!({0} >> {1} & 1)", "bbsi": "{0} >> {1} & 1",
            "bbc": "!({0} >> ({1} & 31) & 1)", "bbs": "{0} >> ({1} & 31) & 1",
            "beqz": "!{0}", "bnez": "{0}", "bltz": "(int32_t){0} < 0", "bgez": "(int32_t){0} >= 0", "j": "1"}
    if op in test:
        return jump(test[op].format(*r), r[-1])
    move = {"movnez": "{2}", "moveqz": "!{2}", "movltz": "(int32_t){2} < 0", "movgez": "(int32_t){2} >= 0"}
    if op in move:
        return f"if ({move[op].format(*r)}) {r[0]} = {r[1]};"
    size = {"l8ui": 1, "l16ui": 2, "l32i": 4}
    if op in size:
        return f"{r[0]} = load({r[1]} + {r[2]}, {size[op]});"
    if op == "l16si":
        return f"{r[0]} = (uint32_t)(int16_t)load({r[1]} + {r[2]}, 2);"
    if op == "l32r":
        return f"{r[0]} = load(0x{r[1]}, 4);"
    size = {"s8i": 1, "s16i": 2, "s32i": 4}
    if op in size:
        return f"store({r[1]} + {r[2]}, {size[op]}, {r[0]});"
    if op in ("call8", "callx8"):
        to = "0x" + r[0] if op == "call8" else r[0]
        return f"{{ uint32_t to = {to}; R(8) = {after:#x}; turn = 8; pc = to; }}"
    if op == "entry":
        return f"{{ uint32_t sp = R(1) - {r[1]}; frames[depth++] = turn; ar += turn; R(1) = sp; }}"
    if op == "retw":
        return "{ pc = R(0); ar -= frames[--depth]; }"
    if op in ("loop", "loopnez", "loopgtz"):
        end = int(r[1], 16)
        loops[end] = True
        skip = {"loop": "", "loopnez": f"if (!{r[0]}) pc = {end:#x};", "loopgtz": f"if ({signed(r[0])} <= 0) pc = {end:#x};"}
        return f"loops = {r[0]} - 1; loop_start = {after:#x}; loop_end = {end:#x}; {skip[op]}"
    shift = {"ssai": "{0}", "ssr": "{0} & 31", "ssl": "32 - ({0} & 31)", "ssa8l": "({0} & 3) * 8"}
    if op in shift:
        return f"sar = {shift[op].format(*r)};"
    if op in ("nop", "memw", "extw"):
        return ""
    return f'stop("{op}", {after:#x});'  # Data between functions looks like code too.


PROGRAM = r"""
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "symbols.h"

enum { MEMORY = 1 << 20, STACK = 0xf0000, JOB = 0xf4000, SEED = 0xf8000, MESSAGE = 0xf8100, OUT = 0xf9000, SIZE = 180 };
static uint8_t memory[MEMORY];
static uint32_t file[4096], *ar = file, sar, loops, loop_start, loop_end;
static unsigned turn, frames[64], depth;
static uint64_t trace, count;
#define R(n) ar[n]

static void stop(const char *what, uint32_t pc)
{
    printf("Stopped at %s, %#x\n", what, pc);
    exit(2);
}

static void note(uint32_t v)
{
    trace = (trace ^ v) * 0x9e3779b97f4a7c15u;
    trace ^= trace >> 29;
}

static uint32_t load(uint32_t at, unsigned size)
{
    uint32_t v = 0;
    if (at < BASE || at > MEMORY - size || at % size)
        stop("a load", at);
    note(at);
    memcpy(&v, memory + at, size);
    return v;
}

static void store(uint32_t at, unsigned size, uint32_t v)
{
    if (at < IMAGE_END || at > MEMORY - size || at % size)
        stop("a store", at);
    note(at);
    memcpy(memory + at, &v, size);
}

/* Calls a function with up to four arguments. */
static uint32_t call(uint32_t pc, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    ar = file;
    depth = 0;
    turn = 8;
    R(1) = STACK;
    R(8) = 0;
    R(9) = STACK; /* The caller of `entry` has the stack where the callee looks. */
    R(10) = a, R(11) = b, R(12) = c, R(13) = d;
    ar += 8;
    turn = 0;
    while (pc) {
        note(pc);
        ++count;
        switch (pc) {
#include "code.h"
        default:
            stop("nothing", pc);
        }
    }
    return R(2);
}

static uint64_t sign(const uint8_t seed[32], int bad)
{
    /* The same memory for each, so that nothing of the last one counts. */
    memset(memory + IMAGE_END, 0xa5, MEMORY - IMAGE_END);
    memset(file, 0, sizeof file);
    memcpy(memory + SEED, seed, 32);
    for (int i = 0; i < SIZE; ++i)
        memory[MESSAGE + i] = (uint8_t)(i * 7);
    trace = count = sar = loops = loop_end = 0;
    call(START, JOB, SEED, 0, 0);
    while (!(uint8_t)call(STEP, JOB, MESSAGE, SIZE, 0))
        ;
    if (!(uint8_t)call(RESULT, JOB, MESSAGE, SIZE, OUT))
        stop("a signature", 0);
    if (bad)
        call(LEAK, SEED, OUT + 200, 0, 0);
    EVP_PKEY *key = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, NULL, seed, 32);
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    uint8_t want[96];
    size_t public = 32, size = 64;
    if (!key || EVP_PKEY_get_raw_public_key(key, want, &public) != 1 || EVP_DigestSignInit(c, NULL, NULL, NULL, key) != 1 ||
        EVP_DigestSign(c, want + 32, &size, memory + MESSAGE, SIZE) != 1 || memcmp(want, memory + OUT, 96)) {
        puts("The signature is not the one of OpenSSL");
        exit(1);
    }
    EVP_MD_CTX_free(c);
    EVP_PKEY_free(key);
    /* Nothing below the caller has a part of the key or of what it is hashed to. */
    unsigned hashed = 64;
    uint8_t parts[96];
    memcpy(parts, seed, 32);
    if (EVP_Digest(seed, 32, parts + 32, &hashed, EVP_sha512(), NULL) != 1)
        exit(2);
    for (uint32_t at = IMAGE_END; seed[8] && at + 8 <= MEMORY; ++at)
        for (unsigned i = 0; i + 8 <= sizeof parts; i += 4)
            if ((at < SEED || at >= SEED + 32) && !memcmp(memory + at, parts + i, 8))
                stop("a copy of the key", at);
    return trace;
}

int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb");
    int keys = argc > 2 ? atoi(argv[2]) : 16, other = 0;
    if (!f || !fread(memory + BASE, 1, IMAGE_END - BASE, f))
        return 2;
    fclose(f);
    uint8_t seed[32] = {0};
    uint64_t first = sign(seed, 0), instructions = count;
    for (int k = 1; k < keys; ++k) {
        memset(seed, k == 1 ? 0xff : 0, 32);
        if (k == 2)
            seed[0] = 1;
        if (k > 2 && RAND_bytes(seed, 32) != 1)
            return 2;
        seed[8] |= k > 2; /* Not all zeros, to look for it. */
        other += sign(seed, 0) != first || count != instructions;
    }
    memset(seed, 0, 32);
    uint64_t even = sign(seed, 1);
    seed[7] = 1;
    if (even == sign(seed, 1)) {
        puts("A branch on the key goes unseen");
        return 1;
    }
    if (other) {
        printf("Signing took another way for %d of %d keys\n", other, keys);
        return 1;
    }
    printf("SSH signing: %d keys, %.1f million instructions of the chip and every address the same\n", keys,
           (double)instructions / 1e6);
    return 0;
}
"""


def main():
    out = Path(sys.argv[1]).resolve()
    path = os.pathsep.join([os.environ["PATH"], *map(str, Path.home().glob("*esp*/tools/**/xtensa-esp-elf/bin"))])
    gcc = shutil.which("xtensa-esp32s3-elf-gcc", path=path)
    if not gcc:
        print("skip  SSH signing time: no Xtensa compiler")
        return 0
    tool = lambda name: gcc.removesuffix("gcc") + name
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    run = lambda *a: subprocess.run([str(x) for x in a], check=True, capture_output=True, text=True, cwd=ROOT).stdout
    try:
        (out / "entry.c").write_text(ENTRY)
        run(gcc, *FLAGS, "-I.", "-nostdlib", f"-Wl,-Ttext={BASE:#x},--gc-sections,-e,start,-u,step,-u,result,-u,leak",
            out / "entry.c", *SOURCES, "-lgcc", "-o", out / "sign.elf")
        run(tool("objcopy"), "-O", "binary", out / "sign.elf", out / "sign.bin")
        names = {line.split()[2]: int(line.split()[0], 16) for line in run(tool("nm"), out / "sign.elf").splitlines()}
        size = BASE + (out / "sign.bin").stat().st_size
        (out / "symbols.h").write_text("".join(f"#define {n.upper()} {names[n]:#x}\n" for n in ("start", "step", "result", "leak"))
                                       + f"#define BASE {BASE:#x}\n#define IMAGE_END {(size + 15) & ~15:#x}\n")
        (out / "code.h").write_text(translate(run(tool("objdump"), "-d", "-z", out / "sign.elf")))
        (out / "run.c").write_text(PROGRAM)
        run(os.environ.get("CC", "cc"), "-O1", "-w", *os.environ.get("OPENSSL_FLAGS", "").split(), out / "run.c", "-o", out / "run",
            "-lcrypto")
    except subprocess.CalledProcessError as error:
        print(" ".join(map(str, error.cmd[:3])), error.stderr[-3000:])
        return 1
    return subprocess.run([out / "run", out / "sign.bin", *sys.argv[2:]]).returncode


if __name__ == "__main__":
    sys.exit(main())
