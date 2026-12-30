/* Names and results in the owner's language. The operations themselves know none. */
#pragma once
#include "state.h"

static const uint16_t op_names[OPS + 1] = {
    [FROM_BASE64] = TEXT_FROM_BASE64,
    [TO_BASE64] = TEXT_TO_BASE64,
    [FROM_BASE32] = TEXT_FROM_BASE32,
    [TO_BASE32] = TEXT_TO_BASE32,
    [FROM_HEX] = TEXT_FROM_HEX,
    [TO_HEX] = TEXT_TO_HEX,
    [FROM_URL] = TEXT_FROM_URL,
    [TO_URL] = TEXT_TO_URL,
    [FROM_HTML] = TEXT_FROM_HTML,
    [TO_HTML] = TEXT_TO_HTML,
    [FROM_BINARY] = TEXT_FROM_BINARY,
    [TO_BINARY] = TEXT_TO_BINARY,
    [FROM_MORSE] = TEXT_FROM_MORSE,
    [TO_MORSE] = TEXT_TO_MORSE,
    [FROM_ESCAPES] = TEXT_FROM_ESCAPES,
    [GUNZIP] = TEXT_GUNZIP,
    [HMAC_SHA256] = TEXT_HMAC,
    [CAESAR] = TEXT_CAESAR,
    [XOR] = TEXT_XOR,
    [FROM_VIGENERE] = TEXT_FROM_VIGENERE,
    [TO_VIGENERE] = TEXT_TO_VIGENERE,
    [ATBASH] = TEXT_ATBASH,
    [JSON] = TEXT_JSON,
    [JSON_SMALL] = TEXT_JSON_SMALL,
    [JWT] = TEXT_JWT,
    [REVERSE] = TEXT_REVERSE,
    [UPPER] = TEXT_UPPER,
    [LOWER] = TEXT_LOWER,
    [SORT] = TEXT_SORT,
    [UNIQUE] = TEXT_UNIQUE,
    [COUNT] = TEXT_COUNT_ALL,
    [LINKS] = TEXT_LINKS,
    [DATE] = TEXT_DATE,
    [SECONDS] = TEXT_SECONDS,
    [BASES] = TEXT_BASES,
    [SUM] = TEXT_SUM,
    [SUBNET] = TEXT_SUBNET,
    [CHMOD] = TEXT_CHMOD,
    [LUHN] = TEXT_LUHN,
    [HEAD_OF_FILE] = TEXT_HEAD,
};
static const uint16_t kind_names[KINDS] = {TEXT_KIND_CODE,   TEXT_KIND_SQUEEZE, TEXT_KIND_HASH,
                                           TEXT_KIND_CIPHER, TEXT_KIND_WORDS,   TEXT_KIND_NUMBERS};

static const char *op_name(int op)
{
    static const char *const hashes[] = {"CRC-32", "MD5", "SHA-1", "SHA-256", "SHA-512"};
    if (op >= CRC32 && op <= SHA512) /* The same in every language. */
        return hashes[op - CRC32];
    return T0(op_names[op]);
}

/* With its shift or key: "Caesar +13". */
static void named(char *t, size_t cap, const step_t *st)
{
    if (st->op == CAESAR)
        text_caesar_by(os_language(), t, cap, st->shift);
    else if (op_info[st->op].parameter == KEY)
        text_with_key(os_language(), t, cap, op_name(st->op), st->key);
    else
        copy_text(t, cap, op_name(st->op));
}

/* Letters as a search sees them: small and without marks, from U+00C0 on. */
static uint32_t plain_letter(uint32_t c)
{
    static const char base[] = "aaaaaaaceeeeiiiidnooooo ouuuuytsaaaaaaaceeeeiiiidnooooo ouuuuyty"
                               "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllll"
                               "lllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    if (c >= 0xc0 && c < 0x180 && base[c - 0xc0] != ' ')
        return (uint8_t)base[c - 0xc0];
    return folded(c);
}

static bool found_in(const char *t, const char *term)
{
    const char *end = t + strlen(t), *term_end = term + strlen(term);
    for (;; gfx_utf8(&t, end)) {
        const char *p = t, *q = term;
        bool same = true;
        while (same && q < term_end)
            same = plain_letter(gfx_utf8(&p, end)) == plain_letter(gfx_utf8(&q, term_end));
        if (same)
            return true;
        if (t == end)
            return false;
    }
}

static bool op_found(int op, const char *term)
{
    return !*term || found_in(op_name(op), term) ||
           (op < OPS && (found_in(op_info[op].alias, term) || found_in(op_info[op].word, term)));
}

/* --- The words in a result --- */

static const struct {
    const char *word;
    uint16_t text;
} fact_words[] = {
    {"characters", TEXT_FACT_CHARACTERS},
    {"words", TEXT_FACT_WORDS},
    {"lines", TEXT_FACT_LINES},
    {"bytes", TEXT_FACT_BYTES},
    {"entropy", TEXT_FACT_ENTROPY},
    {"count", TEXT_FACT_COUNT},
    {"sum", TEXT_FACT_SUM},
    {"mean", TEXT_FACT_MEAN},
    {"min", TEXT_FACT_MIN},
    {"max", TEXT_FACT_MAX},
    {"network", TEXT_FACT_NETWORK},
    {"broadcast", TEXT_FACT_BROADCAST},
    {"first", TEXT_FACT_FIRST},
    {"last", TEXT_FACT_LAST},
    {"mask", TEXT_FACT_MASK},
    {"hosts", TEXT_FACT_HOSTS},
    {"dec", TEXT_FACT_DEC},
    {"hex", TEXT_FACT_HEX},
    {"oct", TEXT_FACT_OCT},
    {"bin", TEXT_FACT_BIN},
};

static bool has_facts(int op)
{
    return op == COUNT || op == SUM || op == SUBNET || op == BASES || op == LUHN;
}

/* Only for the screen: copies and files keep the words of the operation. Returns the length of what
 * is in `out`, or 0 when the data is to be shown as it is. */
static size_t facts(int op, const uint8_t *in, size_t n, char *out, size_t cap)
{
    if (!has_facts(op) || !n || n >= cap)
        return 0;
    if (op == LUHN) {
        if (n == 5 && !memcmp(in, "valid", 5))
            copy_text(out, cap, T(LUHN_VALID));
        else
            text_luhn_invalid(os_language(), out, cap, in[n - 1] - '0');
        return strlen(out);
    }
    size_t used = 0;
    const char *p = (const char *)in, *end = p + n;
    while (p < end) {
        const char *stop = memchr(p, '\n', (size_t)(end - p));
        stop = stop ? stop : end;
        const char *gap = memchr(p, ' ', (size_t)(stop - p));
        const char *word = NULL;
        for (size_t i = 0; gap && i < sizeof fact_words / sizeof *fact_words; i++)
            if (strlen(fact_words[i].word) == (size_t)(gap - p) &&
                !memcmp(fact_words[i].word, p, (size_t)(gap - p)))
                word = T0(fact_words[i].text);
        if (!word)
            return 0;
        int k = snprintf(out + used, cap - used, "%s%s%.*s", used ? "\n" : "", word,
                         (int)(stop - gap), gap);
        if (k < 0 || used + (size_t)k >= cap)
            return 0;
        used += (size_t)k;
        p = stop + 1;
    }
    return used;
}

/* "116 B", "3,8 MB". */
static void amount(char *t, size_t cap, uint32_t n)
{
    static const uint16_t units[] = {TEXT_KB, TEXT_MB, TEXT_GB};
    if (n < 1000) {
        snprintf(t, cap, "%u %s", (unsigned)n, T(B));
        return;
    }
    int unit = 0;
    uint32_t tenths = (uint32_t)(((uint64_t)n * 10 + 512) / 1024);
    while (tenths >= 10000 && unit < 2) {
        tenths = (tenths + 512) / 1024;
        unit++;
    }
    if (tenths < 100)
        snprintf(t, cap, "%u%s%u %s", (unsigned)tenths / 10, T(DECIMAL), (unsigned)tenths % 10,
                 T0(units[unit]));
    else
        snprintf(t, cap, "%u %s", (unsigned)(tenths + 5) / 10, T0(units[unit]));
}

/* One line of any data for a preview. Bytes that are no text are shown in hex. */
static void glance(char *t, size_t cap, const uint8_t *p, size_t n)
{
    size_t k = 0, i = 0;
    if (!op_text(p, n)) {
        for (; i < n && i < 12 && k + 4 < cap; i++)
            k += (size_t)snprintf(t + k, cap - k, "%02x ", p[i]);
        t[k] = 0;
        return;
    }
    for (; i < n && k + 4 < cap; i++)
        if (p[i] > ' ')
            t[k++] = (char)p[i];
        else if (k && t[k - 1] != ' ')
            t[k++] = ' ';
    if (i < n && (p[i] & 0xc0) == 0x80) { /* Cut inside a character. */
        while (k && (t[k - 1] & 0xc0) == 0x80)
            k--;
        if (k)
            k--;
    }
    t[k] = 0;
}

/* The same for the result of `op`, with its words in the owner's language. */
static void preview_of(char *t, size_t cap, int op, const uint8_t *p, size_t n)
{
    char words[320];
    size_t k = facts(op, p, n, words, sizeof words);
    if (k)
        glance(t, cap, (const uint8_t *)words, k);
    else
        glance(t, cap, p, n);
}
