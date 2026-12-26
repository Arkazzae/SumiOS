#include "internal.h"

enum { HEADER, VERSION, LUA, GFX, GFF, MAP, SFX, MUSIC, SKIP };

static int hex(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    c |= 32;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool unpack(uint8_t *ram, int section, unsigned row, char *s, unsigned n)
{
    static const unsigned width[] = {0, 0, 0, 128, 256, 256, 168, 11};
    static const unsigned height[] = {0, 0, 0, 128, 2, 32, 64, 64};
    if (n != width[section] || row >= height[section])
        return false;
    for (unsigned i = 0; i < n; i++) {
        if (section == MUSIC && i == 2 && s[i] == ' ')
            continue;
        int digit = hex(s[i]);
        if (digit < 0)
            return false;
        s[i] = (char)digit;
    }
    if (section == MUSIC) {
        for (int i = 0; i < 4; i++)
            ram[0x3100 + 4 * row + i] = (s[3 + i * 2] << 4) | s[4 + i * 2] | ((s[1] >> i & 1) << 7);
    } else if (section == SFX) {
        uint8_t *fx = ram + 0x3200 + 68 * row;
        for (int i = 0; i < 4; i++)
            fx[64 + i] = (s[i * 2] << 4) | s[i * 2 + 1];
        for (int i = 0; i < 32; i++) {
            const char *a = s + 8 + i * 5;
            if (a[0] > 3 || a[3] > 7 || a[4] > 7)
                return false;
            fx[2 * i] = (a[0] << 4) | a[1] | (a[2] << 6);
            fx[2 * i + 1] = ((a[2] >> 2) & 1) | (a[3] << 1) | (a[4] << 4) | ((a[2] & 8) << 4);
        }
    } else if (section == GFX) {
        for (int i = 0; i < 64; i++)
            ram[64 * row + i] = s[i * 2] | (s[i * 2 + 1] << 4);
    } else {
        unsigned base = section == GFF ? 0x3000 : 0x2000;
        for (int i = 0; i < 128; i++)
            ram[base + 128 * row + i] = (s[i * 2] << 4) | s[i * 2 + 1];
    }
    return true;
}

/* Lines already consumed are free space. Compact the Lua section there before
 * the compiler uses the rest of the input buffer for its symbols and code. */
static p8_result_t decode(p8_t *p, size_t size)
{
    char *start = (char *)p->cart, *end = start + size, *at = start;
    if (memchr(start, 0, size))
        return P8_BAD_CART;
    if (size >= 3 && !memcmp(start, "\xef\xbb\xbf", 3))
        at += 3;
    int section = HEADER;
    unsigned row = 0, used = 0;
    while (at < end) {
        char *s = at;
        while (at < end && *at != '\n' && *at != '\r')
            at++;
        unsigned n = (unsigned)(at - s);
        if (at < end && *at == '\r')
            at++;
        if (at < end && *at == '\n')
            at++;
        s[n] = 0;
        if (section == HEADER) {
            if (n < 16 || memcmp(s, "pico-8 cartridge", 16))
                return P8_BAD_CART;
            section = VERSION;
        } else if (section == VERSION) {
            if (n <= 8 || memcmp(s, "version ", 8) || strspn(s + 8, "0123456789") != n - 8)
                return P8_BAD_CART;
            section = SKIP;
        } else if (n >= 5 && s[0] == '_' && s[1] == '_' && s[n - 1] == '_' && s[n - 2] == '_') {
            section = !strcmp(s, "__lua__")     ? LUA
                      : !strcmp(s, "__gfx__")   ? GFX
                      : !strcmp(s, "__map__")   ? MAP
                      : !strcmp(s, "__gff__")   ? GFF
                      : !strcmp(s, "__sfx__")   ? SFX
                      : !strcmp(s, "__music__") ? MUSIC
                                                : SKIP;
            row = 0;
        } else if (section == LUA) {
            if (used + n + 1 > 65536)
                return P8_FULL;
            memmove(start + used, s, n);
            used += n;
            start[used++] = '\n';
        } else if (n && section != SKIP && !unpack(p->ram, section, row++, s, n))
            return P8_BAD_CART;
    }
    start[used] = start[used + 1] = 0;
    return used ? P8_OK : P8_BAD_CART;
}

p8_result_t p8_load(p8_t *p, const void *cart, size_t size, const uint8_t save[P8_SAVE])
{
    memset(p, 0, offsetof(p8_t, cart));
    if (!cart || !size || size > P8_CART_MAX)
        return p->error = P8_BAD_CART;
    if (cart != p->cart)
        memcpy(p->cart, cart, size);
    for (int i = 0; i < 64; i++)
        p->ram[0x3241 + i * 68] = 16;
    if (size >= 8 && !memcmp(p->cart, "\x89PNG\r\n\032\n", 8)) {
        if (!p8_png(p, size))
            return p->error = P8_BAD_CART;
        memset(p->ram + 0x4300, 0, sizeof p->ram - 0x4300);
    } else
        p->error = decode(p, size);
    if (p->error)
        return p->error;
    p8_compile(p);
    if (p->error)
        return p->error;
    /* Reuse the input area for the VM, keeping the compiled code and symbols. */
    memset(p->cart, 0, offsetof(p8_t, code) - offsetof(p8_t, cart));
    for (unsigned i = 1; i + 1 < COUNT(p->cells); i++)
        p->cells[i].next = i + 1;
    p->free_cell = p->next_table = 1;
    p->seed = 1;
    p->fps = 30;
    p->pen = 6;
    p->x1 = p->y1 = P8_SIZE;
    p8_palette(p);
    p->pattern = -1;
    for (int i = 0; i < 4; i++)
        p->voice[i].id = -1;
    if (save) {
        memcpy(p->ram + P8_DATA, save, P8_SAVE);
        p->saved = true;
    }
    return P8_OK;
}
