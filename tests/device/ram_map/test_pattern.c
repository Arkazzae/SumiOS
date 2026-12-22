/* The probe's patterns, checker and pass rule, with injected errors. */
#include "pattern.h"
#include "test.h"
#include <string.h>

enum { N = 2048 };
static uint32_t a[N], b[N];

static rm_result_t check(const uint32_t *mem, unsigned kind, uint32_t tag)
{
    rm_result_t r = {0, 0, 0, 0};
    rm_check(mem, 0x3fcf0000, N, kind, tag, &r);
    return r;
}

static void patterns(void)
{
    for (unsigned kind = 0; kind < 4; ++kind) {
        rm_fill(a, 0x3fcf0000, N, kind, 7);
        CHECK(!check(a, kind, 7).errors);
        /* One flipped bit is one error, reported where it is. */
        a[900] ^= 1u << 17;
        rm_result_t r = check(a, kind, 7);
        CHECK(r.errors == 1 && r.first == 0x3fcf0000 + 3600 && (r.want ^ r.got) == 1u << 17);
    }
    CHECK(rm_value(0, 5, 0x40374000) == 0x40374000 && rm_value(1, 5, 0x40374000) == ~0x40374000u);
    CHECK(rm_value(3, 5, 16) == ~rm_value(2, 5, 16));
    /* Another range's pattern copied over this one. */
    rm_fill(a, 0x3fcf0000, N, 2, 1);
    rm_fill(b, 0x3fc88000, N, 2, 2);
    memcpy(a, b, sizeof a);
    CHECK(check(a, 2, 1).errors == N);
    /* A half that aliases the other half: the later fill wins. */
    rm_fill(a, 0x3fcf0000, N, 2, 1);
    memcpy(a, a + N / 2, sizeof a / 2);
    CHECK(check(a, 2, 1).errors == N / 2);
    /* Results add up over two spans. */
    rm_result_t r = check(a, 2, 1);
    rm_check(a, 0x3fcf0000, N, 2, 1, &r);
    CHECK(r.errors == N && r.first == 0x3fcf0000);
}

static void overlap(void)
{
    CHECK(!rm_touches(0x3fca0000, 0x3fcc0000));
    CHECK(!rm_touches(0x40380000, 0x40390000));
    CHECK(rm_touches(0x3fc8fffc, 0x3fc90000));
    CHECK(rm_touches(0x4037fffc, 0x40380000)); /* the low range's other bus */
    CHECK(rm_touches(0x40377ffc, 0x40378000));
    CHECK(!rm_touches(0x3fce9700, 0x3fce9710)); /* the ABI words are left out */
    CHECK(rm_touches(0x3fce96fc, 0x3fce9700));
    CHECK(rm_touches(0x3fceee30, 0x3fceee34));
    CHECK(!rm_touches(0x3fceee34, 0x3fcf0000));
    CHECK(!rm_touches(0x3fcf8000, 0x3fd00000));
}

static void rule(void)
{
    for (unsigned range = 0; range < RM_RANGES; ++range) {
        rm_tally_t good = {0, 0, 0, 0, 0, 0, 1, 1};
        good.control_instr = range == RM_SRAM0 ? 9 : 0;
        good.control_data = range == RM_HIGH ? 9 : 0;
        CHECK(rm_passes(range, &good));
        rm_tally_t t = good;
        t.mem = 1;
        CHECK(!rm_passes(range, &t));
        t = good;
        t.alias = 1;
        CHECK(!rm_passes(range, &t));
        t = good;
        t.stress = 1;
        CHECK(!rm_passes(range, &t));
        t = good;
        t.switched = 1;
        CHECK(!rm_passes(range, &t));
        t = good;
        t.pressure = 0;
        CHECK(!rm_passes(range, &t));
        t = good;
        t.detect = 0;
        CHECK(!rm_passes(range, &t));
        /* A control that damaged nothing, or the wrong range. */
        t = good;
        t.control_instr = !t.control_instr;
        CHECK(!rm_passes(range, &t));
        t = good;
        t.control_data = !t.control_data;
        CHECK(!rm_passes(range, &t));
    }
}

int main(void)
{
    patterns();
    overlap();
    rule();
    TEST_END();
}
