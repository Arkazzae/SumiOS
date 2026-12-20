/* Native cold boot. Report raw counts only, without assuming a CPU clock. */
#include "bench.h"
#include "boot/loader/trial.h"
#include "boot/uart.h"
#include "format.h"

/* QEMU esp-develop-9.2.2-20260417 subtracts four from the indexed
 * address. Detect it with two distinct words, independently of gfx_white. */
uint32_t bench_ldxq_adjust;

static bool indexed_load(void)
{
    static const uint32_t words[] = {0x01234567, 0x89abcdef, 0x55555555};
    uint32_t value;
    __asm__ volatile ("ee.zero.q q0\n"
                      "ee.ldxq.32 q1, q0, %1, 0, 0\n"
                      "ee.movi.32.a q1, %0, 0"
                      : "=a"(value) : "a"(words + 1) : "memory");
    if (value == words[0]) {
        bench_ldxq_adjust = 4;
        emit("ldxq: -4\n");
        return true;
    }
    if (value != words[1])
        return false;
    emit("ldxq: 0\n");
    return true;
}

void bench_report(const char *name, uint32_t cycles, int count, const char *unit)
{
    char line[120];
    s3_snprintf(line, sizeof line, "bench: %s %u cycles %d %s\n",
                name, (unsigned)cycles, count, count ? unit : "-");
    emit(line);
}

void bench_check(const char *name, int differences)
{
    emit(differences ? "!mismatch " : "@same ");
    emit(name);
    emit("\n");
}

void probe(void)
{
    s3_confirm_boot();
    extern volatile uint32_t stack_guard[];
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
    if (!indexed_load()) {
        emit("!ldxq\n");
        return;
    }
    bench();
    for (unsigned i = 0; i < 16; ++i)
        if (stack_guard[i] != 0xace0face) {
            emit("!stack\n");
            return;
        }
    emit("@bench-done\n");
}
