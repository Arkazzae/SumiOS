/* FAT short names in the release build's OEM code page (437).
 * Long names are UTF-16LE on disk and UTF-8 in the public API. */
#include "names.h"
#include "fat.h"
#include "utf8.h"
#include <string.h>

static const uint16_t oem[128] = {
    0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7,
    0x00ea, 0x00eb, 0x00e8, 0x00ef, 0x00ee, 0x00ec, 0x00c4, 0x00c5,
    0x00c9, 0x00e6, 0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9,
    0x00ff, 0x00d6, 0x00dc, 0x00a2, 0x00a3, 0x00a5, 0x20a7, 0x0192,
    0x00e1, 0x00ed, 0x00f3, 0x00fa, 0x00f1, 0x00d1, 0x00aa, 0x00ba,
    0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
    0x2555, 0x2563, 0x2551, 0x2557, 0x255d, 0x255c, 0x255b, 0x2510,
    0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f,
    0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b,
    0x256a, 0x2518, 0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580,
    0x03b1, 0x00df, 0x0393, 0x03c0, 0x03a3, 0x03c3, 0x00b5, 0x03c4,
    0x03a6, 0x0398, 0x03a9, 0x03b4, 0x221e, 0x03c6, 0x03b5, 0x2229,
    0x2261, 0x00b1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00f7, 0x2248,
    0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2, 0x25a0, 0x00a0,
};

static bool valid(uint32_t c)
{
    return c >= 32 && c != 127 && c != 0xffff &&
           (c > 127 || !strchr("\"*/:<>?\\|", (int)c));
}

static bool append(char *dst, size_t *at, size_t cap, uint32_t c)
{
    if (!valid(c))
        return false;
    unsigned n = c < 128 ? 1 : c < 2048 ? 2 : c < 65536 ? 3 : 4;
    if (*at + n >= cap)
        return false;
    for (unsigned i = n - 1; i; --i) {
        dst[*at + i] = 128 | (c & 63);
        c >>= 6;
    }
    dst[*at] = c | (n == 1 ? 0 : n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0);
    *at += n;
    dst[*at] = 0;
    return true;
}

uint8_t fat_checksum(const uint8_t alias[11])
{
    uint8_t sum = 0;
    for (unsigned i = 0; i < 11; ++i)
        sum = (sum >> 1 | sum << 7) + alias[i];
    return sum;
}

static const uint8_t places[FAT_PART] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};

void fat_name_store(uint8_t entry[32], const fat_name_t *name, unsigned ordinal)
{
    memset(entry, 0, 32);
    entry[0] = ordinal | (ordinal == name->parts ? 0x40 : 0);
    entry[11] = 15;
    entry[13] = name->sum;
    for (unsigned i = 0; i < FAT_PART; ++i) {
        uint16_t c = name->text[(ordinal - 1) * FAT_PART + i];
        entry[places[i]] = c;
        entry[places[i] + 1] = c >> 8;
    }
}

/* Preserve simple names without long slots, including the two NT case
 * bits. Mixed case within either component needs a long name. */
bool fat_short(uint8_t entry[32], const char *name)
{
    memset(entry, ' ', 11);
    entry[12] = 0;
    unsigned at = 0, limit = 8, flag = 8, upper = 0;
    while (*name) {
        unsigned char c = *name++;
        if (c == '.' && at && limit == 8) {
            at = 8;
            limit = 11;
            flag = 16;
            continue;
        }
        if (at == limit || c < 33 || c > 126 || strchr("\"*+,./:;<=>?[\\]|", c))
            return false;
        if (c >= 'A' && c <= 'Z')
            upper |= flag;
        if (c >= 'a' && c <= 'z') {
            entry[12] |= flag;
            c -= 'a' - 'A';
        }
        entry[at++] = c;
    }
    return at && !(upper & entry[12]);
}

void fat_name_part(fat_name_t *name, const uint8_t entry[32])
{
    unsigned n = entry[0] & ~0x40u;
    if (entry[0] & 0x40) {
        name->parts = name->left = n;
        name->sum = entry[13];
    }
    if (!n || n > FAT_PARTS || name->left != n || entry[13] != name->sum ||
        entry[11] != 15 || entry[12] || fat_le16(entry + 26)) {
        name->parts = name->left = 0;
        return;
    }
    --name->left;
    for (unsigned i = 0; i < FAT_PART; ++i)
        name->text[name->left * FAT_PART + i] = fat_le16(entry + places[i]);
}

bool fat_name_read(const fat_name_t *name, const uint8_t entry[32], char out[OS_NAME_MAX + 1])
{
    if (!name->parts || name->left || fat_checksum(entry) != name->sum)
        return false;
    unsigned end = name->parts * FAT_PART;
    size_t at = 0;
    for (unsigned i = 0; i < end; ++i) {
        uint32_t c = name->text[i];
        if (!c) {
            if (i > 255 || i + FAT_PART <= end)
                return false;
            while (++i < end)
                if (name->text[i] != 0xffff)
                    return false;
            break;
        }
        if (c >= 0xd800 && c <= 0xdfff) {
            if (c > 0xdbff || ++i == end || (name->text[i] & 0xfc00) != 0xdc00)
                return false;
            c = 0x10000 + ((c - 0xd800) << 10) + (name->text[i] & 1023);
        }
        if (!append(out, &at, OS_NAME_MAX + 1, c))
            return false;
    }
    return at && out[at - 1] != '.' && out[at - 1] != ' ';
}

bool fat_alias(const uint8_t entry[32], char out[FAT_ALIAS_BYTES])
{
    size_t at = 0;
    for (unsigned part = 0; part < 2; ++part) {
        unsigned begin = part ? 8 : 0, end = part ? 11 : 8;
        while (end > begin && entry[end - 1] == ' ')
            --end;
        if (!part && !end)
            return false;
        if (part && end > begin)
            out[at++] = '.';
        for (unsigned i = begin; i < end; ++i) {
            unsigned c = entry[i];
            if (!i && c == 5)
                c = 0xe5;
            if (c == '.' || c == ' ')
                return false;
            if ((entry[12] & (8u << part)) && c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            if (!append(out, &at, FAT_ALIAS_BYTES, c < 128 ? c : oem[c - 128]))
                return false;
        }
    }
    return true;
}

/* Case-insensitive ASCII and Latin names, preserving accents. */
static uint32_t lower(uint32_t c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7))
        return c + 32;
    if ((c >= 0x100 && c <= 0x12f) || (c >= 0x132 && c <= 0x137) ||
        (c >= 0x14a && c <= 0x177))
        return c | 1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e))
        return c + (c & 1);
    return c == 0x178 ? 0xff : c;
}

bool fat_same(const char *name, const char *part, size_t length)
{
    size_t left = strlen(name), bad;
    while (length && left) {
        uint32_t a, b;
        size_t m = utf8_next((const uint8_t *)name, left, &a, &bad);
        size_t n = utf8_next((const uint8_t *)part, length, &b, &bad);
        if (!m || !n || lower(a) != lower(b))
            return false;
        name += m;
        part += n;
        length -= n;
        left -= m;
    }
    return !left && !length;
}

bool fat_component(const char *name, size_t length, fat_name_t *encoded)
{
    if (!length || length > OS_NAME_MAX || name[length - 1] == ' ' || name[length - 1] == '.')
        return false;
    unsigned count = 0;
    while (length) {
        size_t bad;
        uint32_t c;
        size_t n = utf8_next((const uint8_t *)name, length, &c, &bad);
        if (!n || !valid(c))
            return false;
        if (encoded) {
            if (c > 0xffff) {
                c -= 0x10000;
                encoded->text[count++] = 0xd800 | (c >> 10);
                c = 0xdc00 | (c & 1023);
            }
            encoded->text[count++] = c;
        }
        name += n;
        length -= n;
    }
    if (encoded) {
        encoded->parts = (count + FAT_PART - 1) / FAT_PART;
        encoded->left = 0;
        if (count % FAT_PART)
            encoded->text[count++] = 0;
        while (count % FAT_PART)
            encoded->text[count++] = 0xffff;
    }
    return true;
}
