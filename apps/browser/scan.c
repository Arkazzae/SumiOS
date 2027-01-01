#include "scan.h"

/* What a byte becomes, 0 when it needs an escape. */
#define SAME(c) [c] = c
__attribute__((used)) static const char url_map[256] = {
    [' '] = '+', SAME('*'), SAME('-'), SAME('.'), SAME('_'), SAME('0'), SAME('1'), SAME('2'),
    SAME('3'),   SAME('4'), SAME('5'), SAME('6'), SAME('7'), SAME('8'), SAME('9'), SAME('A'),
    SAME('B'),   SAME('C'), SAME('D'), SAME('E'), SAME('F'), SAME('G'), SAME('H'), SAME('I'),
    SAME('J'),   SAME('K'), SAME('L'), SAME('M'), SAME('N'), SAME('O'), SAME('P'), SAME('Q'),
    SAME('R'),   SAME('S'), SAME('T'), SAME('U'), SAME('V'), SAME('W'), SAME('X'), SAME('Y'),
    SAME('Z'),   SAME('a'), SAME('b'), SAME('c'), SAME('d'), SAME('e'), SAME('f'), SAME('g'),
    SAME('h'),   SAME('i'), SAME('j'), SAME('k'), SAME('l'), SAME('m'), SAME('n'), SAME('o'),
    SAME('p'),   SAME('q'), SAME('r'), SAME('s'), SAME('t'), SAME('u'), SAME('v'), SAME('w'),
    SAME('x'),   SAME('y'), SAME('z')};
__attribute__((used)) static const char url_digits[] = "0123456789ABCDEF";

const char *scan_byte_plain(const char *p, const char *end, char c)
{
    for (; p < end; p++)
        if (*p == c)
            return p;
    return end;
}

char *url_encode_plain(char *out, const char *limit, const char *p, const char *end)
{
    for (; p < end; p++) {
        unsigned char c = (unsigned char)*p;
        if (limit - out < 3)
            return NULL;
        if (url_map[c])
            *out++ = url_map[c];
        else {
            *out++ = '%';
            *out++ = url_digits[c >> 4];
            *out++ = url_digits[c & 15];
        }
    }
    return out;
}

/* The value of a hexadecimal digit, or something above 15. */
static unsigned digit(char c)
{
    unsigned d = (unsigned char)c - '0', letter = ((unsigned char)c | 32u) - 'a';
    return d < 10 ? d : letter < 6 ? letter + 10 : 16;
}

char *url_decode_plain(char *out, const char *limit, const char *p, const char *end)
{
    while (p < end && out < limit) {
        char c = *p++;
        if (c == '+')
            c = ' ';
        else if (c == '%' && end - p >= 2 && digit(p[0]) < 16 && digit(p[1]) < 16) {
            c = (char)(digit(p[0]) << 4 | digit(p[1]));
            p += 2;
        }
        *out++ = c;
    }
    return out;
}

#ifdef __XTENSA__
/* A comparison leaves 0 or -1 in each byte. Its products with these weights add up to a mask with a
 * bit for each byte, first those of the lower half and then those of the upper one. */
#define NONE    0, 0, 0, 0, 0, 0, 0, 0
#define WEIGHTS -1, -2, -4, -8, -16, -32, -64, -128
__attribute__((used, aligned(16))) static const signed char scan_weights[] = {WEIGHTS, NONE, NONE,
                                                                              WEIGHTS};
__asm__("    .text\n"
        "    .align 4\n"
        "    .literal_position\n"
        "    .global scan_byte\n"
        "    .type scan_byte, @function\n"
        "scan_byte:\n"
        "    entry a1, 48\n"
        "    bgeu a2, a3, .Lscan_none\n"
        "    s8i a4, a1, 0\n"
        "    movi a5, scan_weights\n"
        "    ee.vldbc.8 q3, a1\n"
        "    ee.vld.128.ip q6, a5, 16\n"
        "    ee.vld.128.ip q7, a5, 0\n"
        "    extui a7, a2, 0, 4\n"
        "    movi a8, 0\n"
        "    sub a2, a2, a7\n"
        /* Matches before p in its block are shifted out. */
        "    ee.vld.128.ip q0, a2, 16\n"
        "    ssl a7\n"
        "    ee.vcmp.eq.s8 q1, q0, q3\n"
        "    movi a7, -1\n"
        "    sll a7, a7\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q6\n"
        "    ee.srs.accx a9, a8, 0\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q7\n"
        "    ee.srs.accx a10, a8, 0\n"
        "    slli a10, a10, 8\n"
        "    or a9, a9, a10\n"
        "    and a9, a9, a7\n"
        "    bnez a9, .Lscan_here\n"
        "    bgeu a2, a3, .Lscan_none\n"
        "    sub a6, a3, a2\n"
        "    addi a6, a6, 15\n"
        "    srli a6, a6, 4\n"
        "    loop a6, .Lscan_none\n"
        "    ee.vld.128.ip q0, a2, 16\n"
        "    ee.zero.accx\n"
        "    ee.vcmp.eq.s8 q1, q0, q3\n"
        "    ee.vmulas.s8.accx q1, q1\n" /* how many of the 16 */
        "    ee.srs.accx a9, a8, 0\n"
        "    bnez a9, .Lscan_block\n"
        ".Lscan_none:\n"
        "    mov a2, a3\n"
        "    j .Lscan_end\n"
        ".Lscan_block:\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q6\n"
        "    ee.srs.accx a9, a8, 0\n"
        "    ee.zero.accx\n"
        "    ee.vmulas.s8.accx q1, q7\n"
        "    ee.srs.accx a10, a8, 0\n"
        "    slli a10, a10, 8\n"
        "    or a9, a9, a10\n"
        ".Lscan_here:\n"
        "    neg a10, a9\n"
        "    and a9, a9, a10\n"
        "    nsau a9, a9\n"
        "    movi a10, 15\n" /* 31 - 16: a2 is behind the block */
        "    sub a9, a10, a9\n"
        "    add a2, a2, a9\n"
        "    minu a2, a2, a3\n"
        ".Lscan_end:\n"
        "    retw\n"
        "    .size scan_byte, .-scan_byte\n"

        /* a2 out, a3 the last place where three bytes fit, a4 from, a6 and a7 the tables. */
        "    .align 4\n"
        "    .literal_position\n"
        "    .global url_encode\n"
        "    .type url_encode, @function\n"
        "url_encode:\n"
        "    entry a1, 32\n"
        "    bgeu a4, a5, .Lencode_end\n"
        "    sub a8, a5, a4\n"
        "    movi a6, url_map\n"
        "    movi a7, url_digits\n"
        "    addi a3, a3, -3\n"
        "    loop a8, .Lencode_end\n"
        "    l8ui a9, a4, 0\n"
        "    addi a4, a4, 1\n"
        "    add a10, a6, a9\n"
        "    l8ui a10, a10, 0\n"
        "    bltu a3, a2, .Lencode_full\n"
        "    beqz a10, .Lencode_escape\n"
        "    s8i a10, a2, 0\n"
        ".Lencode_next:\n"
        "    addi a2, a2, 1\n"
        ".Lencode_end:\n"
        "    retw\n"
        ".Lencode_escape:\n"
        "    extui a10, a9, 4, 4\n"
        "    extui a9, a9, 0, 4\n"
        "    add a10, a10, a7\n"
        "    add a9, a9, a7\n"
        "    l8ui a10, a10, 0\n"
        "    l8ui a9, a9, 0\n"
        "    movi a11, 37\n" /* % */
        "    s8i a11, a2, 0\n"
        "    s8i a10, a2, 1\n"
        "    s8i a9, a2, 2\n"
        "    addi a2, a2, 2\n"
        "    j .Lencode_next\n"
        ".Lencode_full:\n"
        "    movi a2, 0\n"
        "    retw\n"
        "    .size url_encode, .-url_encode\n"

        /* a2 out, a3 limit, a4 from, a5 end, a6 the last place with two bytes behind it. */
        "    .align 4\n"
        "    .global url_decode\n"
        "    .type url_decode, @function\n"
        "url_decode:\n"
        "    entry a1, 32\n"
        "    movi a7, 43\n"  /* + */
        "    movi a12, 37\n" /* % */
        "    movi a13, 10\n"
        "    movi a14, 32\n"
        "    addi a6, a5, -2\n"
        "    j .Ldecode_test\n"
        ".Ldecode_plus:\n"
        "    mov a8, a14\n"
        ".Ldecode_store:\n"
        "    s8i a8, a2, 0\n"
        "    addi a2, a2, 1\n"
        ".Ldecode_test:\n"
        "    bgeu a4, a5, .Ldecode_end\n"
        "    bgeu a2, a3, .Ldecode_end\n"
        "    l8ui a8, a4, 0\n"
        "    addi a4, a4, 1\n"
        "    beq a8, a7, .Ldecode_plus\n"
        "    bne a8, a12, .Ldecode_store\n"
        "    bltu a6, a4, .Ldecode_store\n"
        "    l8ui a9, a4, 0\n"
        "    l8ui a10, a4, 1\n"
        "    addi a11, a9, -48\n"
        "    bltu a11, a13, 1f\n"
        "    or a11, a9, a14\n"
        "    addi a11, a11, -97\n"
        "    bgeui a11, 6, .Ldecode_store\n"
        "    addi a11, a11, 10\n"
        "1:  addi a9, a10, -48\n"
        "    bltu a9, a13, 2f\n"
        "    or a9, a10, a14\n"
        "    addi a9, a9, -97\n"
        "    bgeui a9, 6, .Ldecode_store\n"
        "    addi a9, a9, 10\n"
        "2:  slli a8, a11, 4\n"
        "    or a8, a8, a9\n"
        "    addi a4, a4, 2\n"
        "    j .Ldecode_store\n"
        ".Ldecode_end:\n"
        "    retw\n"
        "    .size url_decode, .-url_decode\n");
#else
const char *scan_byte(const char *p, const char *end, char c)
{
    return scan_byte_plain(p, end, c);
}

char *url_encode(char *out, const char *limit, const char *p, const char *end)
{
    return url_encode_plain(out, limit, p, end);
}

char *url_decode(char *out, const char *limit, const char *p, const char *end)
{
    return url_decode_plain(out, limit, p, end);
}
#endif
