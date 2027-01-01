/* The assembly of apps/browser/scan.c beside its twins in C, on the emulated core of the S3. The
 * emulator counts instructions, so the numbers say less than a device would about waiting for
 * memory and for the result of a multiplication. */
#include "scan.h"
#include <stdarg.h>
#include <string.h>

int simcall(int number, int a, int b, int c);

static void say(const char *f, ...)
{
    char out[256];
    int n = 0;
    va_list v;
    va_start(v, f);
    for (; *f && n < 200; f++) {
        if (*f != '%') {
            out[n++] = *f;
            continue;
        }
        if (*++f == 's')
            for (const char *s = va_arg(v, const char *); *s && n < 200;)
                out[n++] = *s++;
        else {
            unsigned x = va_arg(v, unsigned);
            char d[10];
            int k = 0;
            do
                d[k++] = (char)('0' + x % 10);
            while (x /= 10);
            while (k)
                out[n++] = d[--k];
        }
    }
    va_end(v);
    simcall(4, 1, (int)out, n);
}

void faulted(unsigned cause, unsigned pc, unsigned at)
{
    say("fault %u at %u for %u\n", cause, pc, at);
    simcall(1, 99, 0, 0);
    for (;;) {
    }
}

static unsigned seed = 1;
static unsigned chance(unsigned n)
{
    seed = seed * 1664525 + 1013904223;
    return (seed >> 8) % n;
}

static unsigned now(void)
{
    unsigned v;
    __asm__ volatile("rsr.ccount %0" : "=a"(v));
    return v;
}

/* ccount goes at 40 MHz of the emulated time, in which an instruction takes 32 ns. */
#define COUNT(name, bytes, call)                                                                   \
    do {                                                                                           \
        unsigned from = now();                                                                     \
        for (int i = 0; i < 64; i++)                                                               \
            call;                                                                                  \
        unsigned per = (now() - from) * 25 / 32 / 64;                                              \
        say("  " name ": %u instructions for %u bytes, %u.%u%u a byte\n", per, (unsigned)(bytes),  \
            per / (bytes), per * 10 / (bytes) % 10, per * 100 / (bytes) % 10);                     \
    } while (0)

static char text[4096 + 32] __attribute__((aligned(16))), one[8192], two[8192];

static int scans(void)
{
    for (int round = 0; round < 60000; round++) {
        unsigned at = chance(40), n = chance(100);
        for (unsigned i = 0; i < 160; i++)
            text[i] = (char)('a' + chance(round & 1 ? 60 : 4));
        const char *p = text + at, *end = p + n;
        if (scan_byte(p, end, 'b') != scan_byte_plain(p, end, 'b'))
            return 1;
    }
    return scan_byte(text + 9, text + 3, text[9]) != scan_byte_plain(text + 9, text + 3, text[9]);
}

static int codes(void)
{
    static const char often[] = "%%%+ aZ09gGfF\xc4\x85&=*-._~";
    for (int round = 0; round < 60000; round++) {
        unsigned at = chance(8), n = chance(70), room = chance(round & 1 ? 240 : 60);
        for (unsigned i = 0; i < 80; i++)
            text[i] = (char)(round & 2 ? chance(256) : (unsigned char)often[chance(sizeof often)]);
        memset(one, 7, 256);
        memset(two, 7, 256);
        bool back = round & 4;
        char *a = (back ? url_decode : url_encode)(one, one + room, text + at, text + at + n);
        char *b =
            (back ? url_decode_plain : url_encode_plain)(two, two + room, text + at, text + at + n);
        if ((a ? a - one : -1) != (b ? b - two : -1) || memcmp(one, two, 256) ||
            (a && a > one + room))
            return 1;
    }
    return 0;
}

int main(void)
{
    int bad = scans();
    say("scan_byte %s\n", bad ? "DIFFERS" : "agrees");
    int worse = codes();
    say("url_encode and url_decode %s\n", worse ? "DIFFER" : "agree");

    memset(text, 'x', sizeof text);
    COUNT("scan_byte, a piece of 2 KB without one", 2048, scan_byte(text, text + 2048, '<'));
    COUNT("in C", 2048, scan_byte_plain(text, text + 2048, '<'));
    text[3] = ';';
    COUNT("scan_byte, the 4th byte", 4, scan_byte(text, text + 2048, ';'));
    COUNT("in C", 4, scan_byte_plain(text, text + 2048, ';'));
    text[35] = ':';
    COUNT("scan_byte, the 36th byte", 36, scan_byte(text, text + 2048, ':'));
    COUNT("in C", 36, scan_byte_plain(text, text + 2048, ':'));
    /* A comment in Polish: a letter in ten needs six bytes, a word ends every six. */
    for (int i = 0; i < 1000; i++)
        text[i] = (char)(i % 20 == 7 ? 0xc4 : i % 20 == 8 ? 0x85 : i % 6 ? 'a' + i % 26 : ' ');
    COUNT("url_encode, 1000 bytes of text", 1000,
          url_encode(one, one + sizeof one, text, text + 1000));
    COUNT("in C", 1000, url_encode_plain(one, one + sizeof one, text, text + 1000));
    unsigned n = (unsigned)(url_encode(one, one + sizeof one, text, text + 1000) - one);
    COUNT("url_decode of that", n, url_decode(two, two + sizeof two, one, one + n));
    COUNT("in C", n, url_decode_plain(two, two + sizeof two, one, one + n));
    bool same =
        url_decode(two, two + sizeof two, one, one + n) == two + 1000 && !memcmp(two, text, 1000);
    say("there and back %s\n", same ? "agrees" : "DIFFERS");
    return bad || worse || !same;
}
