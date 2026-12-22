/* RAM range probe, RAM only. See README.md.
 *
 * Sets the instruction cache to 16 KB and the data cache to 32 KB, holds
 * patterns in the four ranges while both caches work on flash that is mapped
 * read-only, and then makes the caches larger to show that the check sees
 * the damage. Nothing is written to flash, no eFuse or permission register
 * is touched by this code and nothing is locked: a reset puts the chip back
 * as it was. */
#include <stddef.h>
#include <stdint.h>
#include "clock.h"
#include "pattern.h"
#include "usb.h"

#define REG(a) (*(volatile uint32_t *)(a))

/* ROM entry points, from esp32s3.rom.ld of ESP-IDF v5.5. */
#define ROM(type, at) ((type)(at))
#define rom_flash_attach ROM(void (*)(uint32_t, int), 0x40000aec)
#define rom_icache_off ROM(uint32_t (*)(void), 0x4000186c)
#define rom_dcache_off ROM(uint32_t (*)(void), 0x40001884)
#define rom_dcache_on ROM(void (*)(uint32_t), 0x40001890)
#define rom_owner_init ROM(void (*)(void), 0x40001974)
#define rom_mmu_init ROM(void (*)(void), 0x40001998)
#define rom_config_icache ROM(void (*)(uint32_t, uint8_t, uint8_t), 0x40001a1c)
#define rom_config_dcache ROM(void (*)(uint32_t, uint8_t, uint8_t), 0x40001a28)
#define rom_invalidate_i ROM(void (*)(void), 0x400016d4)
#define rom_invalidate_d ROM(void (*)(void), 0x400016e0)
#define rom_preload_start ROM(uint32_t (*)(uint32_t, uint32_t, uint32_t), 0x4000174c)
#define rom_preload_done ROM(uint32_t (*)(void), 0x40001758)
#define rom_preload_end ROM(void (*)(uint32_t), 0x40001764)

/* The installed system's slot, mapped COPIES times from MMU entry FIRST. The
 * instruction cache looks lines up by virtual address, so every copy of a
 * function is another line to it. */
enum { SLOT = 0x20000, PAGES = 40, COPIES = 11, FIRST = 64, PAGE = 65536 };
enum { FUNCS = 256, SAMPLES = 256, DSPAN = 512 * 1024, PRELOAD = 16 * 1024 };
#define DVIEW(copy) (0x3c000000u + (FIRST + (copy) * PAGES) * (uint32_t)PAGE)
#define IVIEW(copy) (0x42000000u + (FIRST + (copy) * PAGES) * (uint32_t)PAGE)

extern char bss_start[], stack_guard[], stack_top[];

static const uint32_t tags[RM_RANGES] = {0x13579bdf, 0x2468ace0, 0x0fedcba9, 0x89abcdef};
static const char *const names[RM_RANGES] = {"sram0", "low", "rom-stack", "high"};
typedef struct {
    uint32_t range, start, end;
} span_t;
#define SPAN(range, start, end) {range, start, end},
static const span_t spans[] = {RM_SPANS(SPAN)};
enum { SPANS = sizeof spans / sizeof *spans };

static uint32_t funcs[FUNCS], nfuncs;
static uint32_t cold[SAMPLES], warm[SAMPLES], at[SAMPLES];
static volatile uint32_t sink;

/* --- Output ----------------------------------------------------------- */

static char text[384];
static unsigned used, lines;

static void add(const char *s)
{
    while (*s && used < sizeof text - 2)
        text[used++] = *s++;
}

static void hex(uint32_t v, int digits)
{
    char out[9];
    for (int i = 0; i < digits; ++i)
        out[i] = "0123456789abcdef"[(v >> (4 * (digits - 1 - i))) & 15];
    out[digits] = 0;
    add(out);
}

static void begin(const char *tag)
{
    used = 0;
    add("#");
    hex(lines++, 2);
    add(" ");
    add(tag);
}

static void word(const char *key, const char *value)
{
    add(" ");
    add(key);
    add("=");
    add(value);
}

static void num(const char *key, uint32_t value)
{
    add(" ");
    add(key);
    add("=");
    hex(value, 8);
}

static void end(void)
{
    text[used++] = '\n';
    text[used] = 0;
    usb_send(text);
}

/* Printed before a step that could hang, so the last line says where. */
static void stage(const char *what)
{
    begin("stage");
    word("at", what);
    end();
}

static void done(void)
{
    used = 0;
    add("@done");
    num("lines", lines);
    end();
}

static void stop(const char *reason)
{
    begin("abort");
    word("reason", reason);
    end();
    done();
    for (;;)
        s3_ram_progress();
}

static uint32_t ccount(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v));
    return v;
}

/* --- Steps 1 and 2 ---------------------------------------------------- */

static void report_chip(void)
{
    uint32_t sys = REG(0x600c0060), cpu = REG(0x600c0010);
    begin("chip");
    num("reset", REG(0x60008038) & 63);
    num("core1", REG(0x600c0000));
    num("sysclk", sys);
    num("cpuper", cpu);
    num("rtcclk", REG(0x60008074));
    num("mhz", s3_clock_mhz(sys, cpu));
    end();
    begin("spi");
    num("ctrl", REG(0x60003008));
    num("clock", REG(0x60003014));
    num("user", REG(0x60003018));
    num("user1", REG(0x6000301c));
    num("user2", REG(0x60003020));
    num("coreclk", REG(0x600030ec));
    end();
    /* As the ROM's download mode left them, before any change. */
    begin("left");
    num("dctrl", REG(0x600c4000));
    num("dctrl1", REG(0x600c4004));
    num("ictrl", REG(0x600c4060));
    num("ictrl1", REG(0x600c4064));
    num("state", REG(0x600c4130));
    num("owner", REG(0x600c4148));
    num("syscache", REG(0x600c0048));
    num("ibus0", REG(0x600c40b4));
    num("ibus1", REG(0x600c40b8));
    num("dbus0", REG(0x600c40bc));
    num("dbus1", REG(0x600c40c0));
    num("wdt", REG(0x60008098));
    num("swd", REG(0x600080b4));
    end();
}

static void check_own(void)
{
    uint32_t sp, vecbase;
    __asm__ volatile ("mov %0, a1; rsr.vecbase %1" : "=a"(sp), "=a"(vecbase));
    /* Code: the whole 64 KB the ROM download can fill. Data, BSS and stack:
     * from the start of the data segment to the top of the stack. */
    int overlap = rm_touches(0x40380000, 0x40390000) ||
                  rm_touches(0x3fca0000, (uint32_t)stack_top) ||
                  rm_touches(vecbase, vecbase + 0x400) || rm_touches(sp - 1024, sp) ||
                  sp < (uint32_t)stack_guard || sp > (uint32_t)stack_top;
    begin("own");
    num("sp", sp);
    num("vecbase", vecbase);
    num("code", (uint32_t)check_own);
    num("bss", (uint32_t)bss_start);
    num("stack", (uint32_t)stack_top);
    num("overlap", overlap);
    end();
    if (overlap)
        stop("overlap");
}

/* A sum of the loaded code and constants, to see that nothing wrote there. */
static uint32_t self_sum(void)
{
    uint32_t sum = 0;
    for (const volatile uint32_t *p = (const volatile uint32_t *)0x40380000;
         p < (const volatile uint32_t *)0x40390000; ++p)
        sum = (sum << 1 | sum >> 31) ^ *p;
    for (const volatile uint32_t *p = (const volatile uint32_t *)0x3fca0000;
         p < (const volatile uint32_t *)bss_start; ++p)
        sum = (sum << 1 | sum >> 31) ^ *p;
    return sum;
}

/* --- Step 3: caches and flash ----------------------------------------- */

static void show_cache(const char *phase)
{
    begin("cache");
    word("phase", phase);
    num("dctrl", REG(0x600c4000));
    num("ictrl", REG(0x600c4060));
    num("dctrl1", REG(0x600c4004));
    num("ictrl1", REG(0x600c4064));
    end();
}

/* Both caches off, then configured. The ROM's instruction cache call
 * invalidates and enables; its data cache call only invalidates. */
static void configure(uint32_t isize, uint32_t dsize)
{
    rom_icache_off();
    rom_dcache_off();
    rom_config_icache(isize, 8, 32);
    rom_config_dcache(dsize, 8, 32);
    rom_dcache_on(0);
    __asm__ volatile ("memw; isync" ::: "memory");
}

static void set_sizes(const char *phase, uint32_t isize, uint32_t dsize)
{
    stage(phase);
    configure(isize, dsize);
    show_cache(phase);
    if ((REG(0x600c4000) & 5) != (dsize == 0x8000 ? 1u : 5u) ||
        (REG(0x600c4060) & 5) != (isize == 0x4000 ? 1u : 5u))
        stop("cache-mode");
}

static void flash_setup(void)
{
    stage("flash-attach");
    rom_flash_attach(0, 0);
    stage("cache-setup");
    rom_icache_off();
    rom_dcache_off();
    rom_owner_init();
    rom_mmu_init();
    volatile uint32_t *mmu = (volatile uint32_t *)0x600c5000;
    for (unsigned c = 0; c < COPIES; ++c)
        for (unsigned i = 0; i < PAGES; ++i)
            mmu[FIRST + c * PAGES + i] = SLOT / PAGE + i;
    REG(0x600c4004) &= ~1u; /* open core 0's data and instruction bus */
    REG(0x600c4064) &= ~1u;
    /* The address windows the access and miss counters watch. */
    REG(0x600c40b4) = 0x42000000;
    REG(0x600c40b8) = 0x43ffffff;
    REG(0x600c40bc) = 0x3c000000;
    REG(0x600c40c0) = 0x3dffffff;
    configure(0x4000, 0x8000);
    show_cache("set");
    if ((REG(0x600c4000) & 5) != 1 || (REG(0x600c4060) & 5) != 1)
        stop("cache-mode");
    stage("flash-read");
    uint32_t magic = REG(DVIEW(0)), again = REG(DVIEW(COPIES - 1));
    begin("flash");
    num("first", magic);
    num("copy", again);
    end();
    if ((magic & 255) != 0xe9 || magic != again)
        stop("no-image");
}

/* --- Steps 4 and 6 ---------------------------------------------------- */

static void fill_range(unsigned range, unsigned kind)
{
    for (unsigned i = 0; i < SPANS; ++i)
        if (spans[i].range == range) {
            rm_fill((volatile uint32_t *)spans[i].start, spans[i].start,
                    (spans[i].end - spans[i].start) / 4, kind, tags[range]);
            s3_ram_progress();
        }
}

static rm_result_t check_range(unsigned range, unsigned kind)
{
    rm_result_t r = {0, 0, 0, 0};
    for (unsigned i = 0; i < SPANS; ++i)
        if (spans[i].range == range) {
            rm_check((const volatile uint32_t *)spans[i].start, spans[i].start,
                     (spans[i].end - spans[i].start) / 4, kind, tags[range], &r);
            s3_ram_progress();
        }
    return r;
}

static void result(const rm_result_t *r)
{
    num("errors", r->errors);
    num("first", r->first);
    num("want", r->want);
    num("got", r->got);
    end();
}

static void memory_test(rm_tally_t *tally)
{
    for (unsigned range = 0; range < RM_RANGES; ++range)
        for (unsigned kind = 0; kind < 3; ++kind) {
            stage("mem");
            fill_range(range, kind);
            rm_result_t r = check_range(range, kind);
            tally[range].mem += r.errors;
            begin("mem");
            word("r", names[range]);
            num("kind", kind);
            result(&r);
        }
}

/* Written through one bus, read through the other, both ways. */
static void alias_test(rm_tally_t *tally)
{
    rm_result_t r = {0, 0, 0, 0};
    volatile uint32_t *d = (volatile uint32_t *)0x3fc88000, *i = (volatile uint32_t *)RM_LOW_IBUS;
    stage("alias");
    rm_fill(d, 0x3fc88000, 0x2000, 2, 0xa11a5001);
    rm_check(i, 0x3fc88000, 0x2000, 2, 0xa11a5001, &r);
    rm_fill(i, 0x3fc88000, 0x2000, 2, 0xa11a5002);
    rm_check(d, 0x3fc88000, 0x2000, 2, 0xa11a5002, &r);
    tally[RM_LOW].alias = r.errors;
    begin("alias");
    result(&r);
}

/* --- Step 5: cache work ----------------------------------------------- */

static void fill_all(unsigned kind)
{
    for (unsigned range = 0; range < RM_RANGES; ++range)
        fill_range(range, kind);
    __asm__ volatile ("memw" ::: "memory");
}

/* One line per range; returns the errors in `errors`. */
static void check_all(const char *phase, unsigned kind, uint32_t *errors)
{
    for (unsigned range = 0; range < RM_RANGES; ++range) {
        rm_result_t r = check_range(range, kind);
        errors[range] = r.errors;
        begin("stress");
        word("phase", phase);
        word("r", names[range]);
        result(&r);
    }
}

/* Exactly `entry a1, 32; retw.n`, read through the data bus. */
static int empty_function(uint32_t data)
{
    const volatile uint8_t *p = (const volatile uint8_t *)data;
    return p[0] == 0x36 && p[1] == 0x41 && p[2] == 0x00 && p[3] == 0x1d && p[4] == 0xf0;
}

/* Aligned empty functions in the slot, at most one per 32-byte line. */
static void find_functions(void)
{
    stage("scan");
    const volatile uint32_t *p = (const volatile uint32_t *)DVIEW(0);
    uint32_t sets16[2] = {0, 0}, sets32[4] = {0, 0, 0, 0}, last = ~0u;
    for (uint32_t i = 0; i < PAGES * PAGE / 4 - 1 && nfuncs < FUNCS; ++i) {
        if (!(i & 0x3fff))
            s3_ram_progress();
        uint32_t off = 4 * i;
        if (p[i] != 0x1d004136 || off / 32 == last || !empty_function(DVIEW(0) + off))
            continue;
        last = off / 32;
        funcs[nfuncs++] = off;
        sets16[(last >> 5) & 1] |= 1u << (last & 31);
        sets32[(last >> 5) & 3] |= 1u << (last & 31);
    }
    uint32_t n16 = 0, n32 = 0;
    for (unsigned i = 0; i < 2; ++i)
        n16 += __builtin_popcount(sets16[i]);
    for (unsigned i = 0; i < 4; ++i)
        n32 += __builtin_popcount(sets32[i]);
    begin("funcs");
    num("found", nfuncs);
    num("lines", nfuncs * COPIES);
    num("sets16", n16);
    num("sets32", n32);
    /* Enough for twice the lines of a 16 KB cache by calls alone. */
    num("enough", nfuncs * COPIES >= 1024 && n16 == 64);
    end();
}

static __attribute__((noinline)) void call_at(uint32_t address)
{
    ((void (*)(void))address)();
}

/* Read through the data cache and fetch through the instruction cache, then
 * print what the cache counters saw. */
static void work(const char *phase, int *pressure, uint32_t dlines)
{
    stage(phase);
    REG(0x600c40c4) = 3;
    const volatile uint32_t *d = (const volatile uint32_t *)DVIEW(0);
    uint32_t sum = 0;
    /* Every line in order, then in a stride of 65 lines. */
    for (uint32_t i = 0; i < DSPAN / 4; i += 8)
        sum += d[i];
    s3_ram_progress();
    for (uint32_t n = 0, i = 0; n < DSPAN / 32; ++n, i = (i + 65 * 8) % (DSPAN / 4))
        sum += d[i];
    s3_ram_progress();
    /* Sixteen lines 16 KB apart share a set in both data cache sizes. */
    for (uint32_t set = 0; set < 16 * 1024 / 4; set += 8)
        for (uint32_t k = 0; k < 16; ++k)
            sum += d[set + k * 16 * 1024 / 4];
    sink = sum;
    s3_ram_progress();

    uint32_t calls = 0, refused = 0;
    for (unsigned pass = 0; pass < 4; ++pass)
        for (unsigned c = 0; c < COPIES; ++c) {
            for (unsigned f = 0; f < nfuncs; ++f) {
                if (!empty_function(DVIEW(c) + funcs[f])) {
                    ++refused;
                    continue;
                }
                call_at(IVIEW(c) + funcs[f]);
                ++calls;
            }
            s3_ram_progress();
        }
    uint32_t imiss = REG(0x600c40c8);

    /* The ROM's manual preload fills lines without running them. */
    uint32_t preloads = 0, completed = 0;
    for (unsigned pass = 0; pass < 2; ++pass)
        for (uint32_t off = 0; off < DSPAN; off += PRELOAD) {
            uint32_t autoload = rom_preload_start(IVIEW(0) + off, PRELOAD, 0);
            ++preloads;
            uint32_t start = ccount();
            while (ccount() - start < 4000000u)
                if (rom_preload_done()) {
                    ++completed;
                    break;
                }
            rom_preload_end(autoload);
            s3_ram_progress();
        }
    __asm__ volatile ("memw; isync" ::: "memory");
    uint32_t dacc = REG(0x600c40d8), dmiss = REG(0x600c40d0);
    begin("work");
    word("phase", phase);
    num("dacc", dacc);
    num("dmiss", dmiss);
    num("iacc", REG(0x600c40cc));
    num("imiss", imiss);
    num("imissp", REG(0x600c40c8));
    num("calls", calls);
    num("refused", refused);
    num("preloads", preloads);
    num("done", completed);
    end();
    *pressure &= dmiss >= 4 * dlines && completed == preloads && !refused;
}

/* --- Step 8: the cost of a miss --------------------------------------- */

static void sort(uint32_t *v, unsigned n)
{
    for (unsigned i = 1; i < n; ++i) {
        uint32_t x = v[i];
        unsigned j = i;
        for (; j && v[j - 1] > x; --j)
            v[j] = v[j - 1];
        v[j] = x;
    }
}

static uint32_t time_load(uint32_t address)
{
    uint32_t a, b, value;
    __asm__ volatile ("memw; rsr.ccount %0; l32i %2, %3, 0; addi %2, %2, 0; rsr.ccount %1"
                      : "=&a"(a), "=&a"(b), "=&a"(value) : "a"(address) : "memory");
    return b - a;
}

static __attribute__((noinline)) uint32_t time_call(uint32_t address)
{
    uint32_t start = ccount();
    ((void (*)(void))address)();
    return ccount() - start;
}

static __attribute__((noinline)) void nothing(void)
{
    __asm__ volatile ("");
}

static void times(const char *what, unsigned n, uint32_t base)
{
    sort(cold, n);
    sort(warm, n);
    begin("time");
    word("what", what);
    num("n", n);
    num("cmin", n ? cold[0] : 0);
    num("cmed", n ? cold[n / 2] : 0);
    num("cmax", n ? cold[n - 1] : 0);
    num("wmin", n ? warm[0] : 0);
    num("wmed", n ? warm[n / 2] : 0);
    num("wmax", n ? warm[n - 1] : 0);
    num("base", base);
    end();
}

static void timing(void)
{
    stage("timing");
    static uint32_t word_in_ram;
    uint32_t base = time_load((uint32_t)&word_in_ram);
    base = time_load((uint32_t)&word_in_ram);
    rom_invalidate_d();
    for (unsigned i = 0; i < SAMPLES; ++i) {
        uint32_t address = DVIEW(0) + 0x100000 + 64 * i;
        cold[i] = time_load(address);
        warm[i] = time_load(address);
    }
    times("data", SAMPLES, base);

    unsigned n = 0;
    for (unsigned c = 0; c < COPIES; ++c)
        for (unsigned f = 0; f < nfuncs && n < SAMPLES; ++f)
            if (empty_function(DVIEW(c) + funcs[f]))
                at[n++] = IVIEW(c) + funcs[f];
    base = time_call((uint32_t)nothing);
    base = time_call((uint32_t)nothing);
    rom_invalidate_i();
    for (unsigned i = 0; i < n; ++i) {
        cold[i] = time_call(at[i]);
        warm[i] = time_call(at[i]);
    }
    times("instr", n, base);
}

/* --- Steps 5, 7 and 9 ------------------------------------------------- */

void ram_map_main(void);
void ram_map_main(void)
{
    s3_ram_progress();
    usb_send("@ram-map\n");
    report_chip();
    check_own();
    uint32_t sum = self_sum();
    flash_setup();

    static rm_tally_t tally[RM_RANGES];
    uint32_t errors[RM_RANGES];
    int pressure = 1;
    memory_test(tally);
    alias_test(tally);
    find_functions();

#define STRESS(phase) \
    do { \
        check_all(phase, kind, errors); \
        for (unsigned r = 0; r < RM_RANGES; ++r) \
            tally[r].stress += errors[r]; \
    } while (0)

    unsigned kind = 2;
    fill_all(kind);
    STRESS("filled");
    work("work-a", &pressure, 1024);
    STRESS("worked");
    kind = 3;
    fill_all(kind);
    work("work-b", &pressure, 1024);
    STRESS("inverted");
    timing();

    /* The controls. Each fills in the intended sizes, changes a size, works,
     * changes back and checks. First the change alone. */
    kind = 2;
    fill_all(kind);
    set_sizes("switch-up", 0x8000, 0x10000);
    set_sizes("switch-back", 0x4000, 0x8000);
    check_all("switch", kind, errors);
    for (unsigned r = 0; r < RM_RANGES; ++r)
        tally[r].switched = errors[r];

    fill_all(kind);
    set_sizes("data64", 0x4000, 0x10000);
    work("data64", &pressure, 2048);
    set_sizes("data64-back", 0x4000, 0x8000);
    check_all("data64", kind, errors);
    for (unsigned r = 0; r < RM_RANGES; ++r)
        tally[r].control_data = errors[r];
    int detect = errors[RM_HIGH] != 0;

    fill_all(kind);
    set_sizes("instr32", 0x8000, 0x8000);
    work("instr32", &pressure, 1024);
    set_sizes("instr32-back", 0x4000, 0x8000);
    check_all("instr32", kind, errors);
    for (unsigned r = 0; r < RM_RANGES; ++r)
        tally[r].control_instr = errors[r];

    fill_all(kind);
    work("restored", &pressure, 1024);
    STRESS("restored");

    uint32_t after = self_sum();
    begin("self");
    num("before", sum);
    num("after", after);
    end();

    begin("verdict");
    for (unsigned r = 0; r < RM_RANGES; ++r) {
        tally[r].pressure = pressure;
        tally[r].detect = detect;
        word(names[r], sum == after && rm_passes(r, &tally[r]) ? "passed" : "failed");
    }
    end();
    done();
    for (;;)
        s3_ram_progress();
}
