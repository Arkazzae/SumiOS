/* Run the very same blocks on an S3 and with the host's LX7 decoder. */
#pragma once
static unsigned block_random(unsigned *seed)
{
    *seed = 1664525u * *seed + 1013904223u;
    return *seed >> 8;
}
static void blocks(gba_t *m, size_t room, unsigned rounds)
{
    memset(m, 0, sizeof *m);
    unsigned seed = 1207;
    for (unsigned i = 0; i < rounds; i++) {
        unsigned small = i & 1, step = small ? 2 : 4;
        const unsigned pc = 0x03000000;
        gba_cpu_t start = {.psr = 31u | (small ? THUMB : 0), .pc = pc};
        for (unsigned k = 0; k < 15; k++)
            start.r[k] = block_random(&seed) ^ (block_random(&seed) << 16);
        start.zero = ZERO;
        for (unsigned k = 0; k < 10; k++) {
            unsigned x = block_random(&seed);
            if (small) {
                unsigned v = x & 0x3fff;
                if (x & 0x8000) {
                    static const uint8_t op[] = {0, 1, 8, 9, 10, 11, 12, 13, 14, 15};
                    v = 0x4000 | (op[(x >> 6) % 10] << 6) | (x & 63);
                }
                wr16(m->iwram + k * 2, v);
            } else {
                static const uint8_t op[] = {0, 1, 2, 3, 4, 12, 13, 14, 15};
                unsigned kind = op[(x >> 9) % 9];
                unsigned v = 0xe0000000 | (kind << 21) | (x & 0x177007);
                if (x & 8)
                    v |= 0x02000000 | (x & 255);
                else
                    v |= (x & 0xf80) | (((x & 0xf80 ? (x >> 5) & 3 : 1) << 5));
                wr32(m->iwram + k * 4, v);
            }
        }
        wr32(m->iwram + 10 * step, small ? 0xe7fe : 0xeafffffe);
        m->cpu = start;
        m->fetch[0] = m->fetch[1] = 1;
        memset(m->wait, 1, sizeof m->wait);
        m->code = m->iwram;
        m->code_size = 32760;
        m->end = m->code + m->code_size;
        m->code_offset = pc - (uint32_t)(uintptr_t)m->code;
        gba_jit_init(m, room);
        CHECK(m->jit);
        const uint8_t *ip = m->code;
        gba_chunk_t run = {ip, 500, 1};
        for (unsigned j = 0; j < 256 && run.ip == ip; ++j)
            run = gba_jit_run(m, ip, 500, 1, small);
        CHECK(run.ip == ip + 10 * step);
        gba_cpu_t native = m->cpu;
        m->cpu = start;
        CHECK(gba_jit_run(m, ip, 500 - run.left, 1, small).ip == ip);
        CHECK(!memcmp(&start, &m->cpu, sizeof start));
        m->iwram[step] ^= 1;
        CHECK(gba_jit_run(m, ip, 500, 1, small).ip == ip);
        m->iwram[step] ^= 1;
        m->jit = NULL;
        m->cycles = 0;
        m->limit = 500 - run.left;
        gba_execute(m);
        CHECK(m->cycles == m->limit && !m->error);
        CHECK(m->cpu.pc == pc + 10 * step);
        CHECK(!memcmp(m->cpu.r, native.r, 15 * sizeof(uint32_t)));
        CHECK(m->cpu.carry == native.carry);
        CHECK(!((m->cpu.neg ^ native.neg) & NEG));
        CHECK(!((m->cpu.over ^ native.over) & NEG));
        CHECK(!!m->cpu.zero == !!native.zero);
    }
}
static void block_memory(gba_t *m, size_t room)
{
    /* The STRH uses the base advanced by the ADD. A failed check for
     * the final LDR has to suppress the earlier store too. */
    static const uint16_t code[] = {0x7808, 0x3102, 0x8048, 0x884a, 0x681c, 0xe7fe};
    memset(m, 0, sizeof *m);
    gba_jit_init(m, room);
    CHECK(m->jit);
    memcpy(m->vram, code, sizeof code);
    const uint8_t *ip = m->vram;
    m->code = ip;
    m->code_offset = 0x08000000 - (uint32_t)(uintptr_t)ip;
    m->code_size = GBA_PAGE;
    m->end = ip + GBA_PAGE;
    m->fetch[0] = 2;
    m->fetch[1] = 5;
    memset(m->wait, 1, sizeof m->wait);
    m->cpu.r[1] = 0x03000000;
    m->iwram[0] = 0x89;
    wr32(m->iwram + 8, 0x12345678);
    for (unsigned j = 0; j < 256; j++) {
        m->cpu.r[3] = j & 1 ? 0x04000000 : 0x03000009;
        CHECK(gba_jit_run(m, ip, 100, 2, true).ip == ip);
        CHECK(m->cpu.r[1] == 0x03000000 && !m->iwram[4]);
    }
    m->cpu.r[3] = 0x03000008;
    m->loop.watch = true;
    CHECK(gba_jit_run(m, ip, 100, 2, true).ip == ip);
    m->loop.watch = false;
    gba_chunk_t run = gba_jit_run(m, ip, 100, 2, true);
    CHECK(run.ip == ip + 10);
    CHECK(run.left == 100 - (2 + 5 + 2 + 5 + 5 + 7) && run.next == 5);
    CHECK(m->cpu.r[1] == 0x03000002 && rd16(m->iwram + 4) == 0x89);
    CHECK(m->cpu.r[2] == 0x89 && m->cpu.r[4] == 0x12345678);
}
