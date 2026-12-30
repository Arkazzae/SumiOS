#include "ops.h"
#include "parts.h"

#include <math.h>
#include <string.h>

const op_info_t op_info[OPS] = {
    [FROM_BASE64] = {"from-base64", "base64 b64 decode dekoduj z iz", "64", CODE, NO_PARAMETER, false},
    [TO_BASE64] = {"to-base64", "base64 b64 encode koduj do v", "64", CODE, NO_PARAMETER, true},
    [FROM_BASE32] = {"from-base32", "base32 b32 decode dekoduj z iz", "32", CODE, NO_PARAMETER, false},
    [TO_BASE32] = {"to-base32", "base32 b32 encode koduj do v", "32", CODE, NO_PARAMETER, true},
    [FROM_HEX] = {"from-hex", "hex hexadecimal decode szesnastkowy z iz", "0x", CODE, NO_PARAMETER, false},
    [TO_HEX] = {"to-hex", "hex hexadecimal encode szesnastkowy do v", "0x", CODE, NO_PARAMETER, true},
    [FROM_URL] = {"from-url", "url percent uri decode adres procent z iz", "%", CODE, NO_PARAMETER, false},
    [TO_URL] = {"to-url", "url percent uri encode adres procent do v", "%", CODE, NO_PARAMETER, true},
    [FROM_HTML] = {"from-html", "html entities xml decode encje z iz", "&;", CODE, NO_PARAMETER, false},
    [TO_HTML] = {"to-html", "html entities xml encode encje do v", "&;", CODE, NO_PARAMETER, true},
    [FROM_BINARY] = {"from-binary", "binary bits decode bin dwojkowy binarny z iz", "01", CODE, NO_PARAMETER, false},
    [TO_BINARY] = {"to-binary", "binary bits encode bin dwojkowy binarny do v", "01", CODE, NO_PARAMETER, true},
    [FROM_MORSE] = {"from-morse", "morse decode mors z iz morze", ".-", CODE, NO_PARAMETER, false},
    [TO_MORSE] = {"to-morse", "morse encode mors do v morze", ".-", CODE, NO_PARAMETER, true},
    [FROM_ESCAPES] = {"from-escapes", "unicode escapes backslash unescape ukosnik", "\\n", CODE, NO_PARAMETER, false},
    [GUNZIP] = {"gunzip", "gzip gz zlib unzip inflate decompress rozpakuj raspakovat", "gz", SQUEEZE, NO_PARAMETER, false},
    [CRC32] = {"crc32", "crc-32 checksum suma", "C", HASH, NO_PARAMETER, false},
    [MD5] = {"md5", "hash checksum skrot suma hesh", "5", HASH, NO_PARAMETER, false},
    [SHA1] = {"sha1", "sha-1 hash checksum skrot suma hesh", "1", HASH, NO_PARAMETER, false},
    [SHA256] = {"sha256", "sha-256 sha2 hash checksum skrot suma hesh", "2", HASH, NO_PARAMETER, false},
    [SHA512] = {"sha512", "sha-512 sha2 hash checksum skrot suma hesh", "#", HASH, NO_PARAMETER, false},
    [HMAC_SHA256] = {"hmac-sha256", "hmac sha-256 mac key signature klucz podpis klyuch", "H", HASH, KEY, false},
    [CAESAR] = {"caesar", "cezar rot13 rot shift przesun tsezar", "+n", CIPHER, SHIFT, false},
    [XOR] = {"xor", "key klucz klyuch", "^", CIPHER, KEY, false},
    [FROM_VIGENERE] = {"from-vigenere", "vigenere decrypt key klucz odszyfruj klyuch", "V", CIPHER, KEY, false},
    [TO_VIGENERE] = {"to-vigenere", "vigenere encrypt key klucz zaszyfruj klyuch", "V", CIPHER, KEY, true},
    [ATBASH] = {"atbash", "atbasz mirror lustro", "za", CIPHER, NO_PARAMETER, false},
    [JSON] = {"json", "pretty format beautify uloz", "{}", WORDS, NO_PARAMETER, false},
    [JSON_SMALL] = {"json-small", "minify compact scisnij", "{}", WORDS, NO_PARAMETER, true},
    [JWT] = {"jwt", "token bearer json web", "T", WORDS, NO_PARAMETER, false},
    [REVERSE] = {"reverse", "backwards odwroc wspak", "ba", WORDS, NO_PARAMETER, false},
    [UPPER] = {"upper", "uppercase capitals wielkie duze litery zaglavnye", "A", WORDS, NO_PARAMETER, false},
    [LOWER] = {"lower", "lowercase male litery strochnye", "a", WORDS, NO_PARAMETER, false},
    [SORT] = {"sort", "lines order sortuj linie", "az", WORDS, NO_PARAMETER, false},
    [UNIQUE] = {"unique", "uniq lines duplicates powtorki linie", "1x", WORDS, NO_PARAMETER, false},
    [COUNT] = {"count", "statistics words characters entropy policz slowa znaki entropia", "n", WORDS, NO_PARAMETER, false},
    [LINKS] = {"links", "extract url mail ip addresses adresy wyciagnij", "@", WORDS, NO_PARAMETER, false},
    [DATE] = {"date", "from unix time timestamp epoch data czas z sekund", "1s", NUMBERS, NO_PARAMETER, false},
    [SECONDS] = {"seconds", "to unix time timestamp epoch data czas na sekundy", "1s", NUMBERS, NO_PARAMETER, true},
    [BASES] = {"bases", "number dec hex oct bin convert systemy liczba", "2n", NUMBERS, NO_PARAMETER, false},
    [SUM] = {"sum", "add mean average min max suma srednia", "+", NUMBERS, NO_PARAMETER, false},
    [SUBNET] = {"subnet", "ip network mask cidr podsiec siec maska", "ip", NUMBERS, NO_PARAMETER, false},
    [CHMOD] = {"chmod", "permissions rights unix prawa uprawnienia", "rw", NUMBERS, NO_PARAMETER, false},
    [LUHN] = {"luhn", "card check digit karta cyfra kontrolna", "ok", NUMBERS, NO_PARAMETER, false},
};

/* --- Characters --- */

typedef struct {
    uint8_t *p;
    size_t n, cap;
} sink_t;

/* Goes on counting when the room is over, so that a mistake later in the data is still found. */
static void put(sink_t *o, int c)
{
    if (o->n < o->cap)
        o->p[o->n] = (uint8_t)c;
    o->n++;
}

static void put_text(sink_t *o, const char *t)
{
    while (*t)
        put(o, *t++);
}

static void put_number(sink_t *o, uint64_t v, unsigned base, int width)
{
    char t[64];
    int n = 0;
    do {
        t[n++] = "0123456789abcdef"[v % base];
        v /= base;
    } while (v || n < width);
    while (n)
        put(o, t[--n]);
}

static void put_utf8(sink_t *o, uint32_t c)
{
    if (c < 0x80) {
        put(o, (int)c);
        return;
    }
    if (c < 0x800) {
        put(o, (int)(0xc0 | c >> 6));
    } else {
        if (c < 0x10000) {
            put(o, (int)(0xe0 | c >> 12));
        } else {
            put(o, (int)(0xf0 | c >> 18));
            put(o, (int)(0x80 | (c >> 12 & 63)));
        }
        put(o, (int)(0x80 | (c >> 6 & 63)));
    }
    put(o, (int)(0x80 | (c & 63)));
}

/* The bytes of the character at `p`, or 0 when they are not UTF-8. */
static size_t utf8(const uint8_t *p, size_t n, uint32_t *c)
{
    uint32_t v = p[0];
    if (v < 0x80) {
        *c = v;
        return 1;
    }
    size_t size = v >= 0xf0 ? 4 : v >= 0xe0 ? 3 : 2;
    if (v < 0xc2 || v > 0xf4 || size > n)
        return 0;
    v &= 0x7fu >> size;
    for (size_t i = 1; i < size; i++) {
        if ((p[i] & 0xc0) != 0x80)
            return 0;
        v = v << 6 | (p[i] & 63);
    }
    if ((size == 3 && v < 0x800) || (size == 4 && v < 0x10000) || v > 0x10ffff || (v >> 11) == 0x1b)
        return 0;
    *c = v;
    return size;
}

bool op_text(const uint8_t *in, size_t n)
{
    for (size_t i = 0; i < n;) {
        uint32_t c;
        size_t size = utf8(in + i, n - i, &c);
        if (!size || (c < 32 && c != '\n' && c != '\t' && c != '\r') || (c >= 0x7f && c < 0xa0))
            return false;
        i += size;
    }
    return n > 0;
}

static bool space(int c)
{
    return c == ' ' || c == '\n' || c == '\t' || c == '\r';
}

static bool digit(int c)
{
    return c >= '0' && c <= '9';
}

static bool letter(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int hex_value(int c)
{
    return digit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* The two hex digits at `at`, or -1. */
static int hex_pair(const uint8_t *in, size_t n, size_t at)
{
    if (n < 2 || at > n - 2 || hex_value(in[at]) < 0 || hex_value(in[at + 1]) < 0)
        return -1;
    return hex_value(in[at]) << 4 | hex_value(in[at + 1]);
}

static bool refuse(int *bad, size_t at)
{
    *bad = (int)at;
    return false;
}

/* --- Codes --- */

/* The value of a digit of Base64, also of the alphabet for addresses, or -1. */
static int value64(int c)
{
    return c >= 'A' && c <= 'Z'   ? c - 'A'
           : c >= 'a' && c <= 'z' ? c - 'a' + 26
           : digit(c)             ? c - '0' + 52
           : c == '+' || c == '-' ? 62
           : c == '/' || c == '_' ? 63
                                  : -1;
}

static int value32(int c)
{
    return letter(c) ? (c | 32) - 'a' : c >= '2' && c <= '7' ? c - '2' + 26 : -1;
}

/* Base64 for 6 bits a digit, Base32 for 5. */
static bool from_base(const uint8_t *in, size_t n, sink_t *o, int width, int *bad)
{
    unsigned hold = 0;
    int bits = 0, digits = 0, group = width == 6 ? 4 : 8, padding = 0;
    size_t last = 0;
    for (size_t i = 0; i < n; i++) {
        if (space(in[i]))
            continue;
        if (in[i] == '=') {
            if (!(digits % group) || ++padding > group - digits % group)
                return refuse(bad, i);
            continue;
        }
        int v = width == 6 ? value64(in[i]) : value32(in[i]);
        if (v < 0 || padding)
            return refuse(bad, i);
        hold = (hold << width | (unsigned)v) & 0xfff;
        bits += width;
        digits++;
        last = i;
        if (bits >= 8) {
            bits -= 8;
            put(o, hold >> bits & 255);
        }
    }
    /* What is left has to be zeros, and less than a digit. */
    if (!digits || bits >= width || (hold & ((1u << bits) - 1)))
        return refuse(bad, last);
    return true;
}

static void to_base(const uint8_t *in, size_t n, sink_t *o, int width)
{
    const char *digits = width == 6 ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
                                    : "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    unsigned hold = 0;
    int bits = 0, made = 0;
    for (size_t i = 0; i < n; i++) {
        hold = (hold << 8 | in[i]) & 0xffff;
        for (bits += 8; bits >= width; made++) {
            bits -= width;
            put(o, digits[hold >> bits & ((1u << width) - 1)]);
        }
    }
    if (bits)
        put(o, digits[hold << (width - bits) & ((1u << width) - 1)]), made++;
    while (made++ % (width == 6 ? 4 : 8))
        put(o, '=');
}

static bool separator(int c)
{
    return space(c) || c == ':' || c == ',';
}

static bool from_hex(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    for (size_t i = 0; i < n;) {
        if (separator(in[i])) {
            i++;
            continue;
        }
        if (n - i > 1 && (in[i] == '0' || in[i] == '\\') && (in[i + 1] | 32) == 'x')
            i += 2;
        int v = hex_pair(in, n, i);
        if (v < 0) /* The character that is no digit, or a digit that is alone. */
            return refuse(bad, i >= n ? n - 1 : i + (hex_value(in[i]) >= 0 && i + 1 < n && !separator(in[i + 1])));
        put(o, v);
        i += 2;
    }
    return o->n || refuse(bad, 0);
}

static bool from_binary(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    int v = 1; /* A one in front of the digits. */
    size_t group = 0;
    for (size_t i = 0; i < n; i++) {
        if (separator(in[i])) {
            if (v != 1)
                return refuse(bad, group);
            continue;
        }
        if (in[i] != '0' && in[i] != '1')
            return refuse(bad, i);
        if (v == 1)
            group = i;
        v = v << 1 | (in[i] - '0');
        if (v > 255) {
            put(o, v & 255);
            v = 1;
        }
    }
    return (v == 1 && o->n) || refuse(bad, group);
}

static bool from_url(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    for (size_t i = 0; i < n; i++) {
        if (in[i] != '%') {
            put(o, in[i] == '+' ? ' ' : in[i]);
            continue;
        }
        int v = hex_pair(in, n, i + 1);
        if (v < 0)
            return refuse(bad, i);
        put(o, v);
        i += 2;
    }
    return true;
}

static void put_percent(sink_t *o, int c)
{
    static const char digits[] = "0123456789ABCDEF";
    if (letter(c) || digit(c) || c == '-' || c == '_' || c == '.' || c == '~') {
        put(o, c);
        return;
    }
    put(o, '%');
    put(o, digits[c >> 4]);
    put(o, digits[c & 15]);
}

/* The character that the name or number after a `&` stands for, or 0. `size` includes the `;`. */
static uint32_t entity(const uint8_t *in, size_t n, size_t *size)
{
    static const struct {
        char name[6];
        uint8_t c;
    } names[] = {{"lt;", '<'}, {"gt;", '>'}, {"amp;", '&'}, {"quot;", '"'}, {"apos;", '\''}, {"nbsp;", 0xa0}};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        size_t length = strlen(names[i].name);
        if (length <= n && !memcmp(in, names[i].name, length)) {
            *size = length;
            return names[i].c;
        }
    }
    if (n < 3 || in[0] != '#')
        return 0;
    uint32_t c = 0, base = (in[1] | 32) == 'x' ? 16 : 10;
    size_t first = base == 16 ? 2 : 1, i = first;
    for (; i < n && in[i] != ';'; i++) {
        int v = hex_value(in[i]);
        if (v < 0 || v >= (int)base || c > 0x10ffff)
            return 0;
        c = c * base + (uint32_t)v;
    }
    *size = i + 1;
    return i == first || i == n || c > 0x10ffff || c >> 11 == 0x1b ? 0 : c;
}

static void from_html(const uint8_t *in, size_t n, sink_t *o)
{
    for (size_t i = 0; i < n; i++) {
        size_t size = 0;
        uint32_t c = in[i] == '&' ? entity(in + i + 1, n - i - 1, &size) : 0;
        if (c)
            put_utf8(o, c), i += size;
        else
            put(o, in[i]);
    }
}

static void to_html(const uint8_t *in, size_t n, sink_t *o)
{
    for (size_t i = 0; i < n; i++) {
        switch (in[i]) {
        case '&': put_text(o, "&amp;"); break;
        case '<': put_text(o, "&lt;"); break;
        case '>': put_text(o, "&gt;"); break;
        case '"': put_text(o, "&quot;"); break;
        case '\'': put_text(o, "&#39;"); break;
        default: put(o, in[i]);
        }
    }
}

/* Letters, digits and signs in Morse: a one, then a bit for each sign, 1 for a dash. */
static const char morse_signs[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,?/-=@:'()\"+";
static const uint16_t morse_polish[][2] = {
    {0x104, 0x105}, {0x106, 0x107}, {0x118, 0x119}, {0x141, 0x142}, {0x143, 0x144},
    {0xd3, 0xf3},   {0x15a, 0x15b}, {0x179, 0x17a}, {0x17b, 0x17c},
};
static const uint8_t morse_codes[] = {
    0x05, 0x18, 0x1a, 0x0c, 0x02, 0x12, 0x0e, 0x10, 0x04, 0x17, 0x0d, 0x14, 0x07, 0x06, 0x0f,
    0x16, 0x1d, 0x0a, 0x08, 0x03, 0x09, 0x11, 0x0b, 0x19, 0x1b, 0x1c, 0x3f, 0x2f, 0x27, 0x23,
    0x21, 0x20, 0x30, 0x38, 0x3c, 0x3e, 0x55, 0x73, 0x4c, 0x32, 0x61, 0x31, 0x5a, 0x78, 0x5e,
    0x36, 0x6d, 0x52, 0x2a, 0x15, 0x34, 0x24, 0x29, 0x3b, 0x1e, 0x88, 0x72, 0x39,
};
enum { MORSE_PLAIN = sizeof morse_signs - 1, MORSE_ALL = sizeof morse_codes };

static int morse_find(uint32_t c)
{
    if (c < 0x80) {
        const char *at = c ? strchr(morse_signs, letter((int)c) ? (int)c & ~32 : (int)c) : NULL;
        return at ? (int)(at - morse_signs) : -1;
    }
    for (int i = MORSE_PLAIN; i < MORSE_ALL; i++)
        if (c == morse_polish[i - MORSE_PLAIN][0] || c == morse_polish[i - MORSE_PLAIN][1])
            return i;
    return -1;
}

static bool to_morse(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    bool gap = false;
    for (size_t i = 0; i < n;) {
        uint32_t c;
        if (space(in[i])) {
            gap = true;
            i++;
            continue;
        }
        size_t size = utf8(in + i, n - i, &c);
        int found = size ? morse_find(c) : -1;
        if (found < 0)
            return refuse(bad, i);
        if (o->n)
            put_text(o, gap ? " / " : " ");
        gap = false;
        int bit = 128;
        while (!(morse_codes[found] & bit))
            bit >>= 1;
        while (bit >>= 1)
            put(o, morse_codes[found] & bit ? '-' : '.');
        i += size;
    }
    return o->n || refuse(bad, 0);
}

static bool from_morse(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    bool gap = false;
    for (size_t i = 0; i < n;) {
        if (space(in[i]) || in[i] == '/') {
            gap |= in[i] == '/' || in[i] == '\n';
            i++;
            continue;
        }
        size_t first = i;
        unsigned code = 1;
        for (; i < n && (in[i] == '.' || in[i] == '-'); i++)
            code = code < 256 ? code << 1 | (in[i] == '-') : code;
        if (i < n && !space(in[i]) && in[i] != '/')
            return refuse(bad, i);
        const uint8_t *at = code < 256 ? memchr(morse_codes, (int)code, MORSE_ALL) : NULL;
        if (!at)
            return refuse(bad, first);
        if (gap && o->n)
            put(o, ' ');
        gap = false;
        int found = (int)(at - morse_codes);
        put_utf8(o, found < MORSE_PLAIN ? (uint32_t)morse_signs[found] : morse_polish[found - MORSE_PLAIN][0]);
    }
    return o->n || refuse(bad, 0);
}

/* The four digits of a \uXXXX whose backslash is at `at`, or -1. */
static int32_t unit(const uint8_t *in, size_t n, size_t at)
{
    if (n < 6 || at > n - 6 || in[at] != '\\' || in[at + 1] != 'u')
        return -1;
    int high = hex_pair(in, n, at + 2), low = hex_pair(in, n, at + 4);
    return high < 0 || low < 0 ? -1 : high << 8 | low;
}

/* \xXX is a byte, as in C, so that a text in UTF-8 comes back too. */
static bool from_escapes(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    static const char names[] = "ntr\"\\/", values[] = "\n\t\r\"\\/";
    for (size_t i = 0; i < n;) {
        if (in[i] != '\\') {
            put(o, in[i++]);
            continue;
        }
        int c = i + 1 < n ? in[i + 1] : 0;
        const char *at = c ? strchr(names, c) : NULL;
        if (at) {
            put(o, values[at - names]);
            i += 2;
        } else if (c == 'x') {
            int v = hex_pair(in, n, i + 2);
            if (v < 0)
                return refuse(bad, i);
            put(o, v);
            i += 4;
        } else {
            int32_t v = unit(in, n, i), low = -1;
            if (v >= 0xd800 && v < 0xdc00)
                low = unit(in, n, i + 6);
            if (v < 0 || (v >> 11 == 0x1b && (low < 0xdc00 || low > 0xdfff)))
                return refuse(bad, i);
            put_utf8(o, low < 0 ? (uint32_t)v : 0x10000 + ((uint32_t)(v & 1023) << 10 | (uint32_t)(low & 1023)));
            i += low < 0 ? 6 : 12;
        }
    }
    return true;
}

/* --- Ciphers --- */

static int turn_letter(int c, int by)
{
    int first = c >= 'a' ? 'a' : 'A';
    return letter(c) ? first + (c - first + by) % 26 : c;
}

static bool vigenere(const char *key, bool back, const uint8_t *in, size_t n, sink_t *o)
{
    uint8_t by[KEY_MAX];
    size_t length = 0, at = 0;
    for (; *key; key++)
        if (letter(*key) && length < KEY_MAX)
            by[length++] = (uint8_t)((*key | 32) - 'a');
    if (!length)
        return false;
    for (size_t i = 0; i < n; i++) {
        int shift = by[at];
        put(o, turn_letter(in[i], back ? 26 - shift : shift));
        if (letter(in[i]))
            at = (at + 1) % length;
    }
    return true;
}

/* --- JSON --- */

/* Bytes, or the bytes behind a part of a JWT: so its two parts need no room of their own. */
typedef struct {
    const uint8_t *p;
    size_t n;
    bool coded;
} view_t;

static int look(const view_t *v, size_t i)
{
    if (i >= v->n)
        return -1;
    if (!v->coded)
        return v->p[i];
    const uint8_t *p = v->p + i / 3 * 4 + i % 3;
    unsigned two = (unsigned)value64(p[0]) << 6 | (unsigned)value64(p[1]);
    return (int)(two >> (4 - i % 3 * 2) & 255);
}

/* These three take what starts at `*i` and leave `*i` behind it, or at the byte that is wrong. */
static bool json_string(const view_t *v, size_t *i, sink_t *o)
{
    put(o, look(v, (*i)++));
    for (;;) {
        int c = look(v, *i);
        if (c < 32)
            return false;
        if (c < 0x80) {
            put(o, c);
            ++*i;
            if (c == '"')
                return true;
            if (c != '\\')
                continue;
            c = look(v, *i);
            if (c <= 0 || !strchr("\"\\/bfnrtu", c))
                return false;
            put(o, c);
            ++*i;
            for (int k = c == 'u' ? 4 : 0; k; k--, ++*i) {
                c = look(v, *i);
                if (hex_value(c) < 0)
                    return false;
                put(o, c);
            }
            continue;
        }
        uint8_t t[4];
        size_t have = 0;
        uint32_t whole;
        for (; have < 4 && (c = look(v, *i + have)) >= 0; have++)
            t[have] = (uint8_t)c;
        size_t size = utf8(t, have, &whole);
        if (!size)
            return false;
        for (size_t k = 0; k < size; k++)
            put(o, t[k]);
        *i += size;
    }
}

static bool json_digits(const view_t *v, size_t *i, sink_t *o)
{
    if (!digit(look(v, *i)))
        return false;
    while (digit(look(v, *i)))
        put(o, look(v, (*i)++));
    return true;
}

static bool json_plain(const view_t *v, size_t *i, sink_t *o)
{
    static const char *const names[] = {"true", "false", "null"};
    int c = look(v, *i);
    for (int k = 0; k < 3; k++) {
        if (c != names[k][0])
            continue;
        for (const char *t = names[k]; *t; t++, ++*i) {
            if (look(v, *i) != *t)
                return false;
            put(o, *t);
        }
        return true;
    }
    if (c == '-')
        put(o, c), ++*i;
    if (look(v, *i) == '0')
        put(o, '0'), ++*i;
    else if (!json_digits(v, i, o))
        return false;
    if (look(v, *i) == '.') {
        put(o, '.'), ++*i;
        if (!json_digits(v, i, o))
            return false;
    }
    if ((look(v, *i) | 32) == 'e') {
        put(o, look(v, (*i)++));
        if (look(v, *i) == '+' || look(v, *i) == '-')
            put(o, look(v, (*i)++));
        return json_digits(v, i, o);
    }
    return true;
}

static void json_line(sink_t *o, bool wide, int deep)
{
    if (!wide)
        return;
    put(o, '\n');
    for (int i = 0; i < 2 * deep; i++)
        put(o, ' ');
}

/* RFC 8259. `bad` is a place in the view, or -1 when it ended too early. */
static bool json(const view_t *v, sink_t *o, bool wide, int *bad)
{
    enum { VALUE, FIRST_VALUE, NAME, FIRST_NAME, COLON, NEXT } want = VALUE;
    uint32_t objects = 0; /* A bit for each open bracket, 1 for a curly one. */
    int deep = 0;
    size_t i = 0;
    for (;;) {
        while (space(look(v, i)))
            i++;
        int c = look(v, i);
        bool object = deep && objects >> (deep - 1) & 1;
        if (c < 0) {
            *bad = -1;
            return want == NEXT && !deep;
        }
        if (want == COLON) {
            if (c != ':')
                return refuse(bad, i);
            put_text(o, wide ? ": " : ":");
            want = VALUE;
            i++;
            continue;
        }
        if (want == NEXT && deep && c == ',') {
            put(o, c);
            json_line(o, wide, deep);
            want = object ? NAME : VALUE;
            i++;
            continue;
        }
        if (want == NEXT || ((want == FIRST_VALUE || want == FIRST_NAME) && c == (object ? '}' : ']'))) {
            if (!deep || c != (object ? '}' : ']'))
                return refuse(bad, i);
            deep--;
            if (want == NEXT)
                json_line(o, wide, deep);
            put(o, c);
            want = NEXT;
            i++;
            continue;
        }
        if (want == FIRST_VALUE || want == FIRST_NAME)
            json_line(o, wide, deep);
        if (want == NAME || want == FIRST_NAME) {
            if (c != '"')
                return refuse(bad, i);
            if (!json_string(v, &i, o)) {
                *bad = i < v->n ? (int)i : -1;
                return false;
            }
            want = COLON;
            continue;
        }
        want = NEXT;
        if (c == '{' || c == '[') {
            if (deep == 32)
                return refuse(bad, i);
            objects = (objects & ~(1u << deep)) | (uint32_t)(c == '{') << deep;
            deep++;
            put(o, c);
            want = c == '{' ? FIRST_NAME : FIRST_VALUE;
            i++;
        } else if (!(c == '"' ? json_string(v, &i, o) : json_plain(v, &i, o))) {
            *bad = i < v->n ? (int)i : -1;
            return false;
        }
    }
}

static bool jwt(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    size_t part[4] = {0}, first = 0;
    int parts = 1;
    while (n && space(in[n - 1]))
        n--;
    while (first < n && space(in[first]))
        first++;
    part[0] = first;
    for (size_t i = first; i < n; i++) {
        if (in[i] == '.') {
            if (parts == 3)
                return refuse(bad, i);
            part[parts++] = i + 1;
        } else if (value64(in[i]) < 0 || in[i] == '+' || in[i] == '/') {
            return refuse(bad, i);
        }
    }
    if (parts < 3)
        return false;
    part[3] = n + 1;
    for (int k = 0; k < 3; k++) {
        sink_t none = {0};
        size_t length = part[k + 1] - 1 - part[k];
        if ((length || k < 2) && !from_base(in + part[k], length, &none, 6, bad)) {
            *bad += (int)part[k];
            return false;
        }
        if (k == 2)
            break;
        view_t view = {in + part[k], none.n, true};
        size_t i = 0;
        put_text(o, k ? ",\"payload\":" : "{\"header\":");
        while (space(look(&view, i)))
            i++;
        bool object = look(&view, i) == '{';
        if (!object)
            *bad = i < none.n ? (int)i : -1;
        if (!object || !json(&view, o, false, bad)) {
            if (*bad >= 0) /* From the byte to the character that has its first bits. */
                *bad = (int)part[k] + *bad / 3 * 4 + *bad % 3;
            return false;
        }
    }
    put(o, '}');
    return true;
}

/* --- Words and lines --- */

static void reverse(const uint8_t *in, size_t n, sink_t *o)
{
    while (n) {
        uint32_t c;
        size_t size = 1;
        for (size_t k = 2; k <= 4 && k <= n; k++)
            if (utf8(in + n - k, k, &c) == k)
                size = k;
        n -= size;
        for (size_t k = 0; k < size; k++)
            put(o, in[n + k]);
    }
}

/* Letters where the large and the small one are neighbours, and which one is at even places. */
static int pairs(uint32_t c)
{
    if ((c >= 0x100 && c <= 0x137 && (c | 1) != 0x131) || (c >= 0x14a && c <= 0x177) ||
        (c >= 0x460 && c <= 0x481) || (c >= 0x48a && c <= 0x4bf) || (c >= 0x4d0 && c <= 0x52f))
        return 0;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e) || (c >= 0x4c1 && c <= 0x4ce))
        return 1;
    return -1;
}

/* Latin letters of Europe and Cyrillic. The others stay as they are. */
static uint32_t change_case(uint32_t c, bool upper)
{
    static const struct {
        uint16_t first, last, by; /* Of the small ones, and how far the large ones are before them. */
    } ranges[] = {{'a', 'z', 32}, {0xe0, 0xfe, 32}, {0x430, 0x44f, 32}, {0x450, 0x45f, 80}, {0x4cf, 0x4cf, 15}};
    int odd = pairs(c);
    if (odd >= 0)
        return upper ? c - ((c ^ (uint32_t)odd) & 1) : c + (~(c ^ (uint32_t)odd) & 1);
    if (c == 0xd7 || c == 0xf7)
        return c;
    if (c == (upper ? 0xffu : 0x178u))
        return upper ? 0x178 : 0xff;
    for (size_t i = 0; i < sizeof ranges / sizeof *ranges; i++) {
        uint32_t small = upper ? c : c + ranges[i].by;
        if (small >= ranges[i].first && small <= ranges[i].last)
            return upper ? c - ranges[i].by : small;
    }
    return c;
}

static void both_cases(const uint8_t *in, size_t n, sink_t *o, bool upper)
{
    for (size_t i = 0; i < n;) {
        uint32_t c;
        size_t size = utf8(in + i, n - i, &c);
        if (!size)
            put(o, in[i++]);
        else
            put_utf8(o, change_case(c, upper)), i += size;
    }
}

/* Lines end with \n or \r\n, which the last one may leave out. A line is the place where it starts. */
typedef struct {
    const uint8_t *in;
    size_t n;
} lines_t;

/* The byte at `i`, or -1 at the end of the line. */
static int line_byte(const lines_t *l, size_t i)
{
    if (i >= l->n || l->in[i] == '\n' || (l->in[i] == '\r' && i + 1 < l->n && l->in[i + 1] == '\n'))
        return -1;
    return l->in[i];
}

/* The next line, or 0 after the last one. */
static size_t line_next(const lines_t *l, size_t at)
{
    const uint8_t *end = memchr(l->in + at, '\n', l->n - at);
    size_t next = end ? (size_t)(end - l->in) + 1 : l->n;
    return next < l->n ? next : 0;
}

static int line_compare(const lines_t *l, size_t a, size_t b)
{
    for (;; a++, b++) {
        int x = line_byte(l, a), y = line_byte(l, b);
        if (x != y)
            return x - y;
        if (x < 0)
            return 0;
    }
}

static void line_put(const lines_t *l, size_t at, sink_t *o)
{
    while (line_byte(l, at) >= 0)
        put(o, l->in[at++]);
    put(o, '\n');
}

/* Before in the order of SORT, which leaves equal lines as they were. */
static bool line_before(const lines_t *l, size_t a, size_t b)
{
    int order = line_compare(l, a, b);
    return order < 0 || (!order && a < b);
}

/* Makes a heap again whose place `i` is wrong. The last line in the order is at the top. */
static void sift(const lines_t *l, uint16_t *heap, size_t count, size_t i)
{
    uint16_t moved = heap[i];
    for (size_t child; (child = 2 * i + 1) < count; i = child) {
        if (child + 1 < count && line_before(l, heap[child], heap[child + 1]))
            child++;
        if (!line_before(l, moved, heap[child]))
            break;
        heap[i] = heap[child];
    }
    heap[i] = moved;
}

/* There is no room for a list of all lines, so each round finds the next 512 of the order. */
static void sort(const uint8_t *in, size_t n, sink_t *o)
{
    enum { ROUND = 512 };
    uint16_t heap[ROUND];
    lines_t l = {in, n};
    size_t done = 0, last = 0, count;
    do {
        count = 0;
        size_t at = 0;
        do {
            if (done && !line_before(&l, last, at))
                continue;
            if (count < ROUND) {
                heap[count++] = (uint16_t)at;
                if (count == ROUND)
                    for (size_t i = ROUND / 2; i--;)
                        sift(&l, heap, count, i);
            } else if (line_before(&l, at, heap[0])) {
                heap[0] = (uint16_t)at;
                sift(&l, heap, count, 0);
            }
        } while ((at = line_next(&l, at)));
        if (count < ROUND)
            for (size_t i = count / 2; i--;)
                sift(&l, heap, count, i);
        for (size_t left = count; left > 1;) {
            uint16_t top = heap[0];
            heap[0] = heap[--left];
            heap[left] = top;
            sift(&l, heap, left, 0);
        }
        for (size_t i = 0; i < count; i++)
            line_put(&l, heap[i], o);
        done += count;
        last = count ? heap[count - 1] : last;
    } while (count == ROUND);
    if (in[n - 1] != '\n')
        o->n--;
}

static uint32_t line_hash(const lines_t *l, size_t at)
{
    uint32_t h = 2166136261u;
    for (int c; (c = line_byte(l, at)) >= 0; at++)
        h = (h ^ (unsigned)c) * 16777619u;
    h = (h ^ h >> 15) * 0x85ebca6bu; /* Short lines alone leave the high bits alike. */
    return h ^ h >> 13;
}

/* Keeps the first of equal lines. There is no room for a table of all of them. So a round puts lines in
 * a table until it is full, and marks in `old` the ones up to the end that are in it already. The next
 * round goes on from the first line that found no place, and needs only the marks of those before. */
static void unique(const uint8_t *in, size_t n, sink_t *o)
{
    enum { PLACES = 256, MOST = PLACES * 3 / 4, NONE = 0xffff };
    uint16_t place[PLACES];
    uint8_t old[DATA_MAX / 8] = {0};
    lines_t l = {in, n};
    size_t from = 0, first = 0, at, line;
    bool more;
    do {
        size_t used = 0;
        more = false;
        memset(place, 0xff, sizeof place);
        at = from;
        line = first;
        do {
            if (old[line / 8] >> line % 8 & 1)
                continue;
            size_t k = line_hash(&l, at) % PLACES;
            while (place[k] != NONE && line_compare(&l, place[k], at))
                k = (k + 1) % PLACES;
            if (place[k] != NONE) {
                old[line / 8] |= (uint8_t)(1 << line % 8);
            } else if (used < MOST) {
                place[k] = (uint16_t)at;
                used++;
            } else if (!more) {
                more = true;
                from = at;
                first = line;
            }
        } while (line++, (at = line_next(&l, at)));
    } while (more);
    line = 0;
    do {
        if (!(old[line / 8] >> line % 8 & 1))
            line_put(&l, at, o);
        line++;
    } while ((at = line_next(&l, at)));
    if (in[n - 1] != '\n')
        o->n--;
}

static void put_named(sink_t *o, const char *name, uint64_t v)
{
    put_text(o, name);
    put_number(o, v, 10, 1);
}

static void statistics(const uint8_t *in, size_t n, sink_t *o)
{
    uint16_t times[256] = {0};
    unsigned characters = 0, words = 0, lines = in[n - 1] != '\n';
    bool word = false;
    for (size_t i = 0; i < n; i++) {
        times[in[i]]++;
        lines += in[i] == '\n';
        words += !word && !space(in[i]);
        word = !space(in[i]);
    }
    for (size_t i = 0; i < n; characters++) {
        uint32_t c;
        size_t size = utf8(in + i, n - i, &c);
        i += size ? size : 1;
    }
    float bits = 0;
    for (int i = 0; i < 256; i++)
        if (times[i])
            bits += (float)times[i] * log2f((float)n / (float)times[i]);
    unsigned hundredths = (unsigned)(bits / (float)n * 100 + 0.5f);
    put_named(o, "characters ", characters);
    put_named(o, "\nwords ", words);
    put_named(o, "\nlines ", lines);
    put_named(o, "\nbytes ", n);
    put_named(o, "\nentropy ", hundredths / 100);
    put(o, '.');
    put_number(o, hundredths % 100, 10, 2);
}

/* The length of a character that can be in a name or address, 0 for white space, brackets, quotes and
 * the like, also the ones outside ASCII. */
static size_t wordy(const uint8_t *in, size_t n, size_t at)
{
    uint32_t c;
    if (at >= n)
        return 0;
    size_t size = utf8(in + at, n - at, &c);
    if (size == 1)
        return letter((int)c) || digit((int)c) || (c && strchr("._%+-", (int)c));
    return size && c > 0xa0 && c != 0xab && c != 0xbb && (c < 0x2000 || c >= 0x3040) ? size : 0;
}

static bool starts(const uint8_t *in, size_t n, size_t at, const char *small)
{
    for (; *small; small++, at++)
        if (at >= n || (letter(in[at]) ? in[at] | 32 : in[at]) != *small)
            return false;
    return true;
}

/* Where the web address that starts at `at` ends, or 0. */
static size_t web_end(const uint8_t *in, size_t n, size_t at)
{
    size_t host = at + (starts(in, n, at, "https://") ? 8 : starts(in, n, at, "http://") ? 7 : 0), end;
    bool www = host == at;
    if (www && !starts(in, n, at, "www."))
        return 0;
    if (www)
        host += 4;
    int round = 0;
    for (end = host; end < n;) {
        size_t size = wordy(in, n, end);
        if (!size && !(in[end] && strchr("/:?#[]@!$&()*,;=~|", in[end])))
            break;
        round += in[end] == '(' ? 1 : in[end] == ')' ? -1 : 0;
        end += size ? size : 1;
    }
    /* What closes a sentence is not a part of it. A bracket is when it was opened inside. */
    while (end > host && strchr(".,;:!?)]", in[end - 1]) && !(in[end - 1] == ')' && round >= 0)) {
        round += in[end - 1] == ')';
        end--;
    }
    size_t name = host, dots = 0;
    for (size_t size; name < end && (size = wordy(in, n, name)); name += size)
        dots += in[name] == '.';
    return name == host || in[host] == '.' || (www && !dots) ? 0 : end;
}

/* The same for a mail address whose first part ends at `sign`. */
static size_t mail_end(const uint8_t *in, size_t n, size_t at, size_t sign)
{
    if (at == sign || sign >= n || in[sign] != '@' || in[sign - 1] == '.')
        return 0;
    for (size_t i = at; i < sign; i++)
        if (in[i] >= 0x80)
            return 0;
    size_t end = sign + 1, dot = 0;
    while (end < n && (letter(in[end]) || digit(in[end]) || in[end] == '-' ||
                       (in[end] == '.' && end + 1 < n && in[end - 1] != '@' &&
                        (letter(in[end + 1]) || digit(in[end + 1]))))) {
        if (in[end] == '.')
            dot = end;
        end++;
    }
    while (end > sign + 1 && in[end - 1] == '-')
        end--;
    if (!dot || end < dot + 3 || wordy(in, n, end) > 1)
        return 0;
    for (size_t i = dot + 1; i < end; i++)
        if (!letter(in[i]) && !starts(in, n, dot + 1, "xn--"))
            return 0;
    return end;
}

/* A number up to `most`, without zeros in front. Moves `*at` behind it, or returns -1. */
static int small_number(const uint8_t *in, size_t n, size_t *at, int most)
{
    size_t i = *at;
    int v = 0;
    if (i >= n || !digit(in[i]))
        return -1;
    for (; i < n && digit(in[i]); i++) {
        v = v * 10 + in[i] - '0';
        if (v > most || (in[*at] == '0' && i > *at))
            return -1;
    }
    *at = i;
    return v;
}

/* Four numbers and dots. */
static bool ip(const uint8_t *in, size_t n, size_t *at, uint32_t *address)
{
    uint32_t v = 0;
    for (int k = 0; k < 4; k++) {
        if (k) {
            if (*at >= n || in[*at] != '.')
                return false;
            ++*at;
        }
        int part = small_number(in, n, at, 255);
        if (part < 0)
            return false;
        v = v << 8 | (uint32_t)part;
    }
    *address = v;
    return true;
}

/* A line for each address that is not there yet. */
static void link_put(const uint8_t *link, size_t length, sink_t *o)
{
    size_t have = o->n < o->cap ? o->n : o->cap;
    for (size_t at = 0; at < have;) {
        const uint8_t *end = memchr(o->p + at, '\n', have - at);
        size_t size = end ? (size_t)(end - o->p) - at : have - at;
        if (size == length && !memcmp(o->p + at, link, length))
            return;
        at += size + 1;
    }
    if (o->n)
        put(o, '\n');
    while (length--)
        put(o, *link++);
}

static bool links(const uint8_t *in, size_t n, sink_t *o)
{
    for (size_t at = 0; at < n;) {
        size_t size = wordy(in, n, at), end = at;
        if (!size) {
            at++;
            continue;
        }
        size_t web = web_end(in, n, at);
        if (web) {
            link_put(in + at, web - at, o);
            at = web;
            continue;
        }
        while ((size = wordy(in, n, end)))
            end += size;
        size_t name = at;
        while (name < end && strchr(".%+-", in[name]))
            name++;
        size_t mail = mail_end(in, n, name, end);
        if (mail) {
            link_put(in + name, mail - name, o);
            at = mail;
            continue;
        }
        for (size_t i = at; i < end; i++) {
            size_t stop = i;
            uint32_t address;
            if (!digit(in[i]) || (i > at && (letter(in[i - 1]) || digit(in[i - 1]) || in[i - 1] == '.' ||
                                             in[i - 1] == '_' || in[i - 1] >= 0x80)))
                continue;
            if (ip(in, end, &stop, &address) &&
                (stop == end || in[stop] == '-' || (in[stop] == '.' && (stop + 1 == end || in[stop + 1] == '.'))))
                link_put(in + i, stop - i, o);
        }
        at = end;
    }
    return o->n;
}

/* --- Numbers --- */

/* Cuts white space at both ends. False when nothing is left. */
static bool trim(const uint8_t *in, size_t *at, size_t *n)
{
    while (*n && space(in[*n - 1]))
        --*n;
    while (*at < *n && space(in[*at]))
        ++*at;
    return *at < *n;
}

/* Days since 1970 of a day in the Gregorian calendar and back, for years from 1. */
static int32_t days_of(int year, int month, int day)
{
    int y = year - (month <= 2), m = month + (month > 2 ? -3 : 9);
    return 365 * y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + day - 1 - 719468;
}

static void put_day(sink_t *o, int32_t days)
{
    int32_t z = days + 719468, era = z / 146097, d = z - era * 146097;
    int32_t y = (d - d / 1460 + d / 36524 - d / 146096) / 365, rest = d - (365 * y + y / 4 - y / 100);
    int32_t m = (5 * rest + 2) / 153;
    put_number(o, (uint64_t)(y + era * 400 + (m >= 10)), 10, 4);
    put(o, '-');
    put_number(o, (uint64_t)(m < 10 ? m + 3 : m - 9), 10, 2);
    put(o, '-');
    put_number(o, (uint64_t)(rest - (153 * m + 2) / 5 + 1), 10, 2);
}

static bool date(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    /* 0001-01-01 00:00:00 and 9999-12-31 23:59:59. From 100,000,000,000 on, which would be the
     * year 5138, the number is of milliseconds. */
    const int64_t first = -62135596800, last = 253402300799, large = 100000000000;
    size_t at = 0;
    int64_t v = 0;
    if (!trim(in, &at, &n))
        return refuse(bad, 0);
    size_t start = at;
    bool minus = in[at] == '-';
    at += minus;
    if (at == n)
        return refuse(bad, start);
    for (size_t i = at; i < n; i++) {
        if (!digit(in[i]) || v > last * 100 + 99) /* Milliseconds up to the last day. */
            return refuse(bad, i);
        v = v * 10 + in[i] - '0';
    }
    v = minus ? -v : v;
    if (v >= large || v <= -large)
        v = v / 1000 - (v % 1000 < 0);
    if (v < first || v > last)
        return refuse(bad, start);
    int32_t days = (int32_t)(v / 86400), rest = (int32_t)(v % 86400);
    if (rest < 0)
        rest += 86400, days--;
    put_day(o, days);
    put(o, ' ');
    put_number(o, (uint64_t)(rest / 3600), 10, 2);
    put(o, ':');
    put_number(o, (uint64_t)(rest / 60 % 60), 10, 2);
    put(o, ':');
    put_number(o, (uint64_t)(rest % 60), 10, 2);
    put_text(o, " UTC");
    return true;
}

/* Exactly `width` digits with a value in the range. */
static bool fixed_number(const uint8_t *in, size_t n, size_t *at, int width, int least, int most, int *v,
                         int *bad)
{
    *v = 0;
    for (int k = 0; k < width; k++) {
        size_t i = *at + (size_t)k;
        if (i >= n)
            return false;
        if (!digit(in[i]))
            return refuse(bad, i);
        *v = *v * 10 + in[i] - '0';
    }
    if (*v < least || *v > most)
        return refuse(bad, *at);
    *at += (size_t)width;
    return true;
}

static bool expect(const uint8_t *in, size_t n, size_t *at, int c, int *bad)
{
    if (*at >= n)
        return false;
    if (in[*at] != c)
        return refuse(bad, *at);
    ++*at;
    return true;
}

static bool seconds(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    static const uint8_t days[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int year, month, day, hour = 0, minute = 0, second = 0, east = 0;
    size_t at = 0;
    if (!trim(in, &at, &n))
        return refuse(bad, 0);
    if (!fixed_number(in, n, &at, 4, 1, 9999, &year, bad) || !expect(in, n, &at, '-', bad) ||
        !fixed_number(in, n, &at, 2, 1, 12, &month, bad) || !expect(in, n, &at, '-', bad))
        return false;
    bool leap = year % 4 == 0 && (year % 100 || year % 400 == 0);
    if (!fixed_number(in, n, &at, 2, 1, month == 2 && !leap ? 28 : days[month - 1], &day, bad))
        return false;
    if (at < n) {
        if (in[at] != ' ' && in[at] != 'T' && in[at] != 't')
            return refuse(bad, at);
        at++;
        if (!fixed_number(in, n, &at, 2, 0, 23, &hour, bad) || !expect(in, n, &at, ':', bad) ||
            !fixed_number(in, n, &at, 2, 0, 59, &minute, bad))
            return false;
        if (at < n && in[at] == ':') {
            at++;
            if (!fixed_number(in, n, &at, 2, 0, 59, &second, bad))
                return false;
            if (at + 1 < n && in[at] == '.' && digit(in[at + 1]))
                for (at++; at < n && digit(in[at]); at++)
                    ; /* A part of a second is left out. */
        }
        if (at < n && in[at] == ' ')
            at++;
        if (starts(in, n, at, "utc")) {
            at += 3;
        } else if (at < n && (in[at] | 32) == 'z') {
            at++;
        } else if (at < n && (in[at] == '+' || in[at] == '-')) {
            int sign = in[at++] == '-' ? -1 : 1, h, m = 0;
            if (!fixed_number(in, n, &at, 2, 0, 23, &h, bad))
                return false;
            if (at < n) {
                at += in[at] == ':';
                if (!fixed_number(in, n, &at, 2, 0, 59, &m, bad))
                    return false;
            }
            east = sign * (h * 60 + m);
        }
        if (at < n)
            return refuse(bad, at);
    }
    int64_t v = (int64_t)days_of(year, month, day) * 86400 + hour * 3600 + minute * 60 + second - east * 60;
    if (v < 0)
        put(o, '-');
    put_number(o, (uint64_t)(v < 0 ? -v : v), 10, 1);
    return true;
}

static bool bases(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    static const struct {
        const char *name;
        uint8_t base;
    } rows[] = {{"dec ", 10}, {"\nhex ", 16}, {"\noct ", 8}, {"\nbin ", 2}};
    size_t at = 0;
    if (!trim(in, &at, &n))
        return refuse(bad, 0);
    bool minus = in[at] == '-';
    at += minus;
    unsigned base = 10;
    if (at + 1 < n && in[at] == '0' && letter(in[at + 1])) {
        int c = in[at + 1] | 32;
        base = c == 'x' ? 16 : c == 'o' ? 8 : c == 'b' ? 2 : 0;
        if (!base)
            return refuse(bad, at + 1);
        at += 2;
    }
    if (at == n)
        return refuse(bad, n - 1);
    uint64_t v = 0, most = minus ? (uint64_t)1 << 63 : UINT64_MAX;
    for (; at < n; at++) {
        int d = hex_value(in[at]);
        if (d < 0 || d >= (int)base || v > (most - (unsigned)d) / base)
            return refuse(bad, at);
        v = v * base + (unsigned)d;
    }
    for (int i = 0; i < 4; i++) {
        put_text(o, rows[i].name);
        if (minus && v)
            put(o, '-');
        put_number(o, v, rows[i].base, 1);
    }
    return true;
}

/* A decimal number, exact: groups of 9 digits, the highest first, the last two behind the point. */
enum { GROUPS = 7, WHOLE = 5, GROUP = 1000000000 };
typedef struct {
    bool minus;
    uint32_t v[GROUPS];
} exact_t;

static int exact_compare(const exact_t *a, const exact_t *b)
{
    if (a->minus != b->minus)
        return a->minus ? -1 : 1;
    for (int i = 0; i < GROUPS; i++)
        if (a->v[i] != b->v[i])
            return (a->v[i] < b->v[i]) == a->minus ? 1 : -1;
    return 0;
}

/* Rounds to at most 9 places behind the point, or shows all 18. No zeros at the end. */
static void exact_put(sink_t *o, exact_t x, int places)
{
    if (places <= 9) {
        uint32_t step = 1;
        for (int i = places; i < 9; i++)
            step *= 10;
        uint32_t carry = places == 9 ? x.v[6] >= GROUP / 2 : x.v[5] % step >= step / 2;
        x.v[5] = (x.v[5] / step + carry) * step;
        x.v[6] = 0;
        for (int i = 5; i > 0 && x.v[i] >= GROUP; i--)
            x.v[i] -= GROUP, x.v[i - 1]++;
    }
    int first = 0;
    while (first < WHOLE - 1 && !x.v[first])
        first++;
    bool zero = true;
    for (int i = 0; i < GROUPS; i++)
        zero &= !x.v[i];
    if (x.minus && !zero)
        put(o, '-');
    for (int i = first; i < WHOLE; i++)
        put_number(o, x.v[i], 10, i == first ? 1 : 9);
    uint64_t rest = (uint64_t)x.v[5] * GROUP + x.v[6];
    if (!rest)
        return;
    int width = 18;
    for (; rest % 10 == 0; width--)
        rest /= 10;
    put(o, '.');
    put_number(o, rest, 10, width);
}

/* The digits from `at` to `point` and behind it up to `end`, or false when there are too many. */
static bool exact_read(const uint8_t *in, size_t at, size_t point, size_t end, exact_t *x)
{
    memset(x, 0, sizeof *x);
    while (at < point && in[at] == '0')
        at++;
    if (point - at > 36)
        return false;
    for (; at < point; at++) {
        uint32_t *group = &x->v[WHOLE - 1 - (point - 1 - at) / 9];
        *group = *group * 10 + in[at] - '0';
    }
    int places = 0;
    for (size_t i = point + 1; i < end; i++, places++) {
        if (places < 18)
            x->v[WHOLE + places / 9] = x->v[WHOLE + places / 9] * 10 + in[i] - '0';
        else if (in[i] != '0')
            return false;
    }
    for (; places < 18; places++)
        x->v[WHOLE + places / 9] *= 10;
    return true;
}

typedef struct {
    int64_t total[GROUPS];
    exact_t least, most;
    int count, places;
} tally_t;

static bool tally(tally_t *t, const uint8_t *in, size_t at, size_t point, size_t end, bool minus)
{
    exact_t x;
    if (t->count == 256 || !exact_read(in, at, point, end, &x))
        return false;
    x.minus = minus;
    for (int i = 0; i < GROUPS; i++)
        t->total[i] += minus ? -(int64_t)x.v[i] : (int64_t)x.v[i];
    if (!t->count || exact_compare(&x, &t->least) < 0)
        t->least = x;
    if (!t->count || exact_compare(&x, &t->most) > 0)
        t->most = x;
    if (end > point && (int)(end - point) - 1 > t->places)
        t->places = (int)(end - point) - 1;
    t->count++;
    return true;
}

/* 1,234,567.89 and 1.234,56: groups of three digits, then the other sign once, at `point`. */
static bool thousands(const uint8_t *in, size_t at, size_t point)
{
    size_t digits = 0;
    int mark = 0;
    for (size_t i = at; i < point; i++) {
        if (digit(in[i])) {
            if (++digits > 3)
                return false;
            continue;
        }
        if (in[i] == in[point] || (mark && digits != 3))
            return false;
        mark = in[i];
        digits = 0;
    }
    return mark && digits == 3;
}

/* The same number without its marks, which is at most 36 digits and a fraction. */
static bool tally_marked(tally_t *t, const uint8_t *in, size_t at, size_t point, size_t end, bool minus)
{
    uint8_t plain[64];
    size_t n = 0, whole = 0;
    for (size_t i = at; i < end; i++) {
        if (!digit(in[i]) && i != point)
            continue;
        if (n == sizeof plain)
            return false;
        whole += i < point;
        plain[n++] = in[i];
    }
    return tally(t, plain, 0, whole, n, minus);
}

/* The bytes of a no-break space, U+00A0 or the narrow U+202F, or 0. */
static size_t hard_space(const uint8_t *in, size_t n, size_t at)
{
    if (at < n && n - at >= 2 && in[at] == 0xc2 && in[at + 1] == 0xa0)
        return 2;
    return at < n && n - at >= 3 && in[at] == 0xe2 && in[at + 1] == 0x80 && in[at + 2] == 0xaf ? 3 : 0;
}

static size_t digits_at(const uint8_t *in, size_t n, size_t at)
{
    size_t end = at;
    while (end < n && digit(in[end]))
        end++;
    return end - at;
}

/* What starts at `at` goes on something longer: a word as in A4, or a date, a time or a range. */
static bool attached(const uint8_t *in, size_t at)
{
    uint32_t c;
    if (!at)
        return false;
    if (letter(in[at - 1]) || (at > 1 && in[at - 1] && strchr(":-/.", in[at - 1]) && digit(in[at - 2])))
        return true;
    /* Letters outside ASCII have two bytes here, unlike the euro sign. */
    return at > 1 && utf8(in + at - 2, 2, &c) == 2 && c >= 0xc0 && c != 0xd7 && c != 0xf7;
}

/* Where a number like 1 234,50 ends, whose groups of three digits have spaces between them, or 0. A
 * plain space can also stand between two numbers, so it counts only in an amount: with a decimal sign
 * and exactly two digits at the end. */
static size_t spaced(const uint8_t *in, size_t n, size_t at, size_t *point)
{
    size_t first = digits_at(in, n, at), end = at + first, groups = 0, gap;
    bool hard = hard_space(in, n, end);
    if (first > 3 || attached(in, at))
        return 0;
    while ((gap = hard ? hard_space(in, n, end) : end < n && in[end] == ' ') &&
           digits_at(in, n, end + gap) == 3) {
        end += gap + 3;
        if (++groups > 11 && !hard)
            return 0; /* Longer than any number here. */
    }
    if (!groups)
        return 0;
    *point = end;
    size_t places = end < n && (in[end] == '.' || in[end] == ',') ? digits_at(in, n, end + 1) : 0;
    size_t after = end + 1 + places;
    if (after < n && (in[after] == '.' || in[after] == ',') && digits_at(in, n, after + 1))
        places = 0; /* Commas between numbers, as in 1 234,5,6. */
    if (places != 2) {
        gap = hard_space(in, n, after);
        if (!hard)
            return 0;
        if (gap && digits_at(in, n, after + gap) == 3)
            places = 0; /* 1 234,1 235: the comma is between two numbers with groups. */
    }
    return places ? after : end;
}

/* The numbers in a run of digits, points and commas that starts and ends with a digit. */
static bool tally_run(tally_t *t, const uint8_t *in, size_t at, size_t end, bool minus, int *bad)
{
    size_t commas = 0, dots = 0, last = end;
    for (size_t i = at; i < end; i++) {
        commas += in[i] == ',';
        dots += in[i] == '.';
        last = digit(in[i]) ? last : i;
    }
    if (last < end && thousands(in, at, last))
        return tally_marked(t, in, at, last, end, minus) || refuse(bad, at);
    bool decimal = commas == 1 && !dots; /* 12,50 but not 1,2,3. */
    while (at < end) {
        /* Between two commas a point is one of a number when it is alone, unlike in 192.168.1.1. */
        size_t stop = at, points = 0, point = 0;
        for (; stop < end && (in[stop] != ',' || decimal); stop++)
            if (!digit(in[stop]) && !points++)
                point = stop;
        if (!points)
            point = stop;
        do {
            if (points > 1)
                for (point = at; point < stop && digit(in[point]);)
                    point++;
            size_t number = points > 1 ? point : stop;
            if (!tally(t, in, at, point, number, minus))
                return refuse(bad, at);
            minus = false;
            at = number + 1;
        } while (at < stop);
    }
    return true;
}

static bool sum(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    tally_t t = {0};
    for (size_t at = 0; at < n;) {
        if (!digit(in[at])) {
            at++;
            continue;
        }
        size_t end = at, point = 0, amount = spaced(in, n, at, &point);
        while (end < n && (digit(in[end]) || ((in[end] == '.' || in[end] == ',') && end + 1 < n &&
                                              digit(in[end + 1]))))
            end++;
        /* A minus counts when nothing that belongs to a word or number is before it. */
        bool minus = at && in[at - 1] == '-' &&
                     (at == 1 || (at > 2 && hard_space(in, at - 1, at - 3)) ||
                      (at > 3 && hard_space(in, at - 1, at - 4)) ||
                      !(letter(in[at - 2]) || digit(in[at - 2]) || in[at - 2] >= 0x80 ||
                        strchr(".,-_)", in[at - 2])));
        if (amount) {
            if (!tally_marked(&t, in, at, point, amount, minus))
                return refuse(bad, at);
            at = amount;
            continue;
        }
        if (!tally_run(&t, in, at, end, minus, bad))
            return false;
        at = end;
    }
    if (!t.count)
        return false;
    /* The groups have added up on their own. Makes each less than GROUP, all with the sign of the
     * highest one. */
    exact_t all = {0}, mean = {0};
    for (int k = GROUPS - 1; k > 0; k--) {
        int64_t carry = t.total[k] / GROUP - (t.total[k] % GROUP < 0);
        t.total[k] -= carry * GROUP;
        t.total[k - 1] += carry;
    }
    all.minus = t.total[0] < 0;
    for (int k = GROUPS - 1, borrow = 0; all.minus && k >= 0; k--) {
        t.total[k] = -t.total[k] - borrow;
        borrow = k && t.total[k] < 0;
        t.total[k] += (int64_t)borrow * GROUP;
    }
    uint64_t rest = 0;
    for (int i = 0; i < GROUPS; i++) {
        all.v[i] = (uint32_t)t.total[i];
        rest = rest * GROUP + all.v[i];
        mean.v[i] = (uint32_t)(rest / (unsigned)t.count);
        rest %= (unsigned)t.count;
    }
    mean.minus = all.minus;
    put_named(o, "count ", (uint64_t)t.count);
    put_text(o, "\nsum ");
    exact_put(o, all, 18);
    put_text(o, "\nmean ");
    exact_put(o, mean, t.places < 6 ? 6 : t.places < 9 ? t.places : 9);
    put_text(o, "\nmin ");
    exact_put(o, t.least, 18);
    put_text(o, "\nmax ");
    exact_put(o, t.most, 18);
    return true;
}

static void put_ip(sink_t *o, const char *name, uint32_t v)
{
    put_text(o, name);
    for (int i = 24; i >= 0; i -= 8) {
        put_number(o, v >> i & 255, 10, 1);
        if (i)
            put(o, '.');
    }
}

static bool subnet(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    size_t at = 0;
    uint32_t address;
    if (!trim(in, &at, &n))
        return refuse(bad, 0);
    if (!ip(in, n, &at, &address)) {
        *bad = at < n ? (int)at : -1;
        return false;
    }
    if (!expect(in, n, &at, '/', bad))
        return false;
    int bits = small_number(in, n, &at, 32);
    if (bits < 0 || at < n) {
        *bad = at < n ? (int)at : -1;
        return false;
    }
    uint32_t mask = bits ? ~0u << (32 - bits) : 0, network = address & mask, last = network | ~mask;
    bool ends = bits < 31; /* The first and the last address are not for hosts, but see RFC 3021. */
    put_ip(o, "network ", network);
    if (ends)
        put_ip(o, "\nbroadcast ", last);
    else
        put_text(o, "\nbroadcast -");
    put_ip(o, "\nfirst ", network + ends);
    put_ip(o, "\nlast ", last - ends);
    put_ip(o, "\nmask ", mask);
    put_named(o, "\nhosts ", (uint64_t)(last - network) + 1 - (ends ? 2 : 0));
    return true;
}

static bool chmod(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    static const char letters[] = "rwxrwxrwx", special[] = "sst";
    size_t at = 0;
    unsigned mode = 0;
    if (!trim(in, &at, &n))
        return refuse(bad, 0);
    if (digit(in[at])) {
        size_t first = at;
        for (; at < n; at++) {
            if (in[at] < '0' || in[at] > '7' || at - first == 4)
                return refuse(bad, at);
            mode = mode << 3 | (unsigned)(in[at] - '0');
        }
        if (at - first < 3)
            return false;
        for (int i = 0; i < 9; i++) {
            bool on = mode >> (8 - i) & 1, extra = i % 3 == 2 && mode >> (11 - i / 3) & 1;
            int c = extra ? special[i / 3] : letters[i];
            put(o, on ? c : extra ? c - 32 : '-');
        }
        return true;
    }
    if (n - at == 10) {
        if (!in[at] || !strchr("-dlcbps", in[at]))
            return refuse(bad, at);
        at++;
    }
    for (int i = 0; i < 9; i++, at++) {
        if (at >= n)
            return false;
        int c = in[at];
        bool extra = i % 3 == 2 && (c | 32) == special[i / 3];
        if (c != '-' && c != letters[i] && !extra)
            return refuse(bad, at);
        mode |= (unsigned)(extra ? c >= 'a' : c != '-') << (8 - i);
        mode |= (unsigned)extra << (11 - i / 3);
    }
    if (at < n)
        return refuse(bad, at);
    put_number(o, mode, 8, 3);
    return true;
}

static bool luhn(const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    int digits = 0, total = 0, last = 0;
    for (size_t i = 0; i < n; i++) {
        if (space(in[i]) || in[i] == '-')
            continue;
        if (!digit(in[i]) || ++digits > 32)
            return refuse(bad, i);
        last = in[i] - '0';
    }
    if (digits < 2)
        return false;
    for (size_t i = n, k = 0; i--;) { /* From the check digit back, every second one counts twice. */
        if (!digit(in[i]))
            continue;
        int v = (in[i] - '0') << (k++ & 1);
        total += v > 9 ? v - 9 : v;
    }
    if (total % 10)
        put_named(o, "invalid, last digit should be ", (uint64_t)(last + 10 - total % 10) % 10);
    else
        put_text(o, "valid");
    return true;
}

/* --- One step --- */

static bool apply(const step_t *step, const uint8_t *in, size_t n, sink_t *o, int *bad)
{
    size_t key = strnlen(step->key, KEY_MAX);
    switch (step->op) {
    case FROM_BASE64: return from_base(in, n, o, 6, bad);
    case TO_BASE64: to_base(in, n, o, 6); return true;
    case FROM_BASE32: return from_base(in, n, o, 5, bad);
    case TO_BASE32: to_base(in, n, o, 5); return true;
    case FROM_HEX: return from_hex(in, n, o, bad);
    case TO_HEX:
        for (size_t i = 0; i < n; i++)
            put_number(o, in[i], 16, 2);
        return true;
    case FROM_URL: return from_url(in, n, o, bad);
    case TO_URL:
        for (size_t i = 0; i < n; i++)
            put_percent(o, in[i]);
        return true;
    case FROM_HTML: from_html(in, n, o); return true;
    case TO_HTML: to_html(in, n, o); return true;
    case FROM_BINARY: return from_binary(in, n, o, bad);
    case TO_BINARY:
        for (size_t i = 0; i < n; i++) {
            if (i)
                put(o, ' ');
            put_number(o, in[i], 2, 8);
        }
        return true;
    case FROM_MORSE: return from_morse(in, n, o, bad);
    case TO_MORSE: return to_morse(in, n, o, bad);
    case FROM_ESCAPES: return from_escapes(in, n, o, bad);
    case CAESAR:
        for (size_t i = 0; i < n; i++)
            put(o, turn_letter(in[i], (step->shift % 26 + 26) % 26));
        return true;
    case XOR:
        for (size_t i = 0; key && i < n; i++)
            put(o, in[i] ^ (uint8_t)step->key[i % key]);
        return key;
    case FROM_VIGENERE:
    case TO_VIGENERE: return vigenere(step->key, step->op == FROM_VIGENERE, in, n, o);
    case ATBASH:
        for (size_t i = 0; i < n; i++)
            put(o, letter(in[i]) ? (in[i] >= 'a' ? 'a' + 'z' : 'A' + 'Z') - in[i] : in[i]);
        return true;
    case JSON:
    case JSON_SMALL: {
        view_t view = {in, n, false};
        return json(&view, o, step->op == JSON, bad);
    }
    case JWT: return jwt(in, n, o, bad);
    case REVERSE: reverse(in, n, o); return true;
    case UPPER:
    case LOWER: both_cases(in, n, o, step->op == UPPER); return true;
    case COUNT: statistics(in, n, o); return true;
    case LINKS: return links(in, n, o);
    case DATE: return date(in, n, o, bad);
    case SECONDS: return seconds(in, n, o, bad);
    case BASES: return bases(in, n, o, bad);
    case SUM: return sum(in, n, o, bad);
    case SUBNET: return subnet(in, n, o, bad);
    case CHMOD: return chmod(in, n, o, bad);
    case LUHN: return luhn(in, n, o, bad);
    default: return false;
    }
}

static bool hash(const step_t *step, const uint8_t *in, size_t n, sink_t *o)
{
    char hex[129];
    if (step->op == HMAC_SHA256) {
        size_t key = strnlen(step->key, KEY_MAX);
        if (!key)
            return false;
        op_hmac((const uint8_t *)step->key, key, in, n, hex);
    } else {
        sum_t s;
        sum_start(&s, step->op);
        sum_add(&s, in, n);
        sum_end(&s, hex);
    }
    put_text(o, hex);
    return true;
}

int op_run(const step_t *step, const uint8_t *in, size_t n, uint8_t *out, size_t cap, int *bad)
{
    sink_t o = {out, 0, cap};
    bool fine = true;
    *bad = -1;
    if (step->op >= OPS)
        return OP_REFUSED;
    if (op_info[step->op].kind == HASH)
        fine = hash(step, in, n, &o);
    else if (!n)
        return OP_REFUSED;
    else if (step->op == GUNZIP)
        return op_gunzip(in, n, out, cap, bad);
    else if (step->op == SORT)
        sort(in, n, &o);
    else if (step->op == UNIQUE)
        unique(in, n, &o);
    else
        fine = apply(step, in, n, &o, bad);
    return !fine ? OP_REFUSED : o.n > cap ? OP_TOO_LONG : (int)o.n;
}

/* --- Recipes --- */

static bool key_fits(const step_t *s)
{
    size_t n = strnlen(s->key, KEY_MAX + 1);
    return n && n <= KEY_MAX && op_text((const uint8_t *)s->key, n);
}

static bool step_write(const step_t *s, sink_t *o)
{
    if (s->op >= OPS)
        return false;
    const op_info_t *info = &op_info[s->op];
    if (s->off)
        put(o, '-');
    put_text(o, info->word);
    if (info->parameter == SHIFT) {
        put_named(o, "=", (uint64_t)s->shift);
        return s->shift >= 1 && s->shift <= 25;
    }
    if (info->parameter == KEY) {
        if (!key_fits(s))
            return false;
        put(o, '=');
        for (const char *k = s->key; *k; k++)
            put_percent(o, (uint8_t)*k);
    }
    return true;
}

size_t recipe_write(const step_t *steps, int count, char *out, size_t cap)
{
    sink_t o = {(uint8_t *)out, 0, cap};
    bool fine = true;
    for (int i = 0; i < count && fine; i++) {
        if (i)
            put(&o, ' ');
        fine = step_write(&steps[i], &o);
    }
    if (!fine || o.n >= cap)
        o.n = 0;
    if (cap)
        out[o.n] = '\0';
    return o.n;
}

/* One step from `at` to `end`, without spaces. */
static bool step_read(const uint8_t *in, size_t at, size_t end, step_t *s)
{
    memset(s, 0, sizeof *s);
    s->off = in[at] == '-';
    at += s->off;
    const uint8_t *sign = memchr(in + at, '=', end - at);
    size_t length = sign ? (size_t)(sign - in) - at : end - at;
    int op = 0;
    while (op < OPS && (strlen(op_info[op].word) != length || memcmp(op_info[op].word, in + at, length)))
        op++;
    if (op == OPS || !sign != (op_info[op].parameter == NO_PARAMETER))
        return false;
    s->op = (uint8_t)op;
    at += length + 1;
    if (op_info[op].parameter == SHIFT) {
        int v = small_number(in, end, &at, 25);
        s->shift = (int8_t)v;
        return v > 0 && at == end;
    }
    if (op_info[op].parameter == KEY) {
        sink_t key = {(uint8_t *)s->key, 0, KEY_MAX};
        int bad;
        return from_url(in + at, end - at, &key, &bad) && key.n <= KEY_MAX && strlen(s->key) == key.n &&
               key_fits(s);
    }
    return true;
}

int recipe_read(const char *line, size_t n, step_t *out)
{
    const uint8_t *in = (const uint8_t *)line;
    int count = 0;
    for (size_t at = 0; at < n;) {
        size_t end = at;
        if (space(in[at])) {
            at++;
            continue;
        }
        while (end < n && !space(in[end]))
            end++;
        if (count == STEPS_MAX || !step_read(in, at, end, &out[count]))
            return -1;
        count++;
        at = end;
    }
    return count;
}
