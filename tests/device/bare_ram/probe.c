#define REG(a) (*(volatile unsigned *)(a))
#ifdef S3_COLD_BOOT
#include "boot/uart.h"
#include "boot/loader/trial.h"
#define send emit
#else
#include "usb.h"
#define send usb_send
#endif
#define CLOCK REG(0x600c0060)

enum { WORDS = 384, REPS = 16, RUNS = 11 };
static _Alignas(16) unsigned src[WORDS], dst[WORDS + 8];
static unsigned results[RUNS][3];
extern void gfx_fill16(void *, unsigned, unsigned);
extern void copy_s3(unsigned *, const unsigned *);

static __attribute__((noinline, noclone)) void copy_c(unsigned *restrict out,
                                                       const unsigned *restrict in)
{
    for (unsigned i = 0; i < WORDS; i += 4) {
        out[i] = in[i];
        out[i+1] = in[i+1];
        out[i+2] = in[i+2];
        out[i+3] = in[i+3];
    }
}

static inline unsigned cycles(void)
{
    unsigned v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

static unsigned batch(unsigned test, unsigned seed)
{
    unsigned *out = dst + 4;
    for (unsigned i = 0; i < WORDS; ++i)
        src[i] = seed + i * 0x1234567u;
    for (unsigned i = 0; i < WORDS + 8; ++i)
        dst[i] = 0xfeedface;
    unsigned start = cycles();
    for (unsigned i = 0; i < REPS; ++i) {
        if (test == 0)
            gfx_fill16(out, WORDS * 2, 0x3456);
        else if (test == 1)
            copy_c(out, src);
        else
            copy_s3(out, src);
        __asm__ volatile ("" ::: "memory");
    }
    unsigned elapsed = cycles() - start;
    for (unsigned i = 0; i < WORDS + 8; ++i) {
        unsigned expected = 0xfeedface;
        if (i >= 4 && i < WORDS + 4)
            expected = test ? seed + (i - 4) * 0x1234567u : 0x34563456;
        if (dst[i] != expected)
            return 0;
    }
    return elapsed;
}

void measure_buffers(void)
{
#ifdef S3_COLD_BOOT
    s3_confirm_boot();
#else
    if (CLOCK & 0xfff) {
        send("!clock\n");
        return;
    }
#endif
    send("@ready\n");
    for (int i = -1; i < RUNS; ++i) {
        for (int j = 0; j < 3; ++j) {
            unsigned k = i & 1 ? 2-j : j;
            unsigned n = batch(k, i + 127);
            if (!n) {
                send("!data\n");
                return;
            }
            if (i >= 0)
                results[i][k] = n;
        }
    }
    for (int i = 0; i < RUNS; ++i) {
        char row[29];
        row[0] = '#';
        for (int j = 0; j < 3; ++j) {
            for (int b = 0; b < 8; ++b)
                row[1+j*9+b] = "0123456789abcdef"[(results[i][j] >> (28-b*4)) & 15];
            row[9+j*9] = j == 2 ? '\n' : ' ';
        }
        row[28] = 0;
        send(row);
    }
    send("@done\n");
}
