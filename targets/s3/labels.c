/* Host build step. Keep only the Inter 17 glyphs used by launcher labels,
 * including Cyrillic and other UTF-8 labels. The application fonts remain
 * complete for user input. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gfx/assets.h"
#include "gfx/font.h"
#include "text/text.h"

static const gfx_glyph_t *find_glyph(const gfx_font_t *f, uint32_t c)
{
    for (const gfx_range_t *r = f->ranges; r < f->ranges + f->range_count; r++)
        if (c >= r->first && c - r->first < r->count)
            return &f->glyphs[r->glyph + c - r->first];
    return &f->glyphs[f->missing];
}

static uint32_t utf8_next(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p++;
    if (c < 0x80) {
    } else if ((c & 0xe0) == 0xc0 && p[0]) {
        c = (c & 0x1f) << 6 | (p[0] & 0x3f);
        p++;
    } else if ((c & 0xf0) == 0xe0 && p[0] && p[1]) {
        c = (c & 0x0f) << 12 | (p[0] & 0x3f) << 6 | (p[1] & 0x3f);
        p += 2;
    } else if ((c & 0xf8) == 0xf0 && p[0] && p[1] && p[2]) {
        c = (c & 0x07) << 18 | (p[0] & 0x3f) << 12 | (p[1] & 0x3f) << 6 | (p[2] & 0x3f);
        p += 3;
    }
    *s = (const char *)p;
    return c;
}

static bool seen(const uint32_t *chars, unsigned count, uint32_t c)
{
    for (unsigned i = 0; i < count; i++)
        if (chars[i] == c)
            return true;
    return false;
}

static const unsigned char *at(const gfx_font_t *f, const gfx_glyph_t *g)
{
    return f->data + g->bitmap;
}

int main(void)
{
    const gfx_font_t *f = &gfx_font_inter_17_600;
    static const text_t names[] = {TEXT_TIMER, TEXT_STOPWATCH, TEXT_QR_CODES, TEXT_SYSTEM,
                                   TEXT_PAD};
    uint32_t chars[512];
    unsigned used = 0;
    for (unsigned i = 0; i < TEXT_LANGUAGES; ++i)
        for (unsigned j = 0; j < sizeof names / sizeof *names; ++j) {
            const char *name = text_in(text_codes[i], names[j]);
            while (*name) {
                const char *before = name;
                uint32_t c = utf8_next(&name);
                if (name != before && !seen(chars, used, c) &&
                    used < sizeof chars / sizeof *chars)
                    chars[used++] = c;
            }
        }
    /* Sort the used code points without qsort's callback weight. */
    for (unsigned i = 1; i < used; i++) {
        uint32_t c = chars[i];
        unsigned j = i;
        while (j && chars[j - 1] > c) {
            chars[j] = chars[j - 1];
            j--;
        }
        chars[j] = c;
    }
    /* Merge only consecutive code points: labels use few letters, and gap
     * glyphs would cost flash in the rescue font. */
    uint32_t first[64];
    unsigned count[64], ranges = 0;
    for (unsigned i = 0; i < used; i++) {
        if (ranges && chars[i] == first[ranges - 1] + count[ranges - 1]) {
            count[ranges - 1] = chars[i] - first[ranges - 1] + 1;
        } else {
            first[ranges] = chars[i];
            count[ranges] = 1;
            ranges++;
        }
    }
    unsigned char data[65536];
    unsigned data_size = 0, glyph_count = 1;
    const gfx_glyph_t *missing = &f->glyphs[f->missing];
    unsigned missing_size = 4 + ((at(f, missing)[0] + 1) / 2) * at(f, missing)[1];
    memcpy(data, at(f, missing), missing_size);
    data_size = missing_size;
    typedef struct { unsigned bitmap, advance; uint32_t c; } out_glyph_t;
    out_glyph_t glyphs[1 + 256];
    glyphs[0] = (out_glyph_t){0, missing->advance, 0};
    unsigned starts[64];
    for (unsigned r = 0; r < ranges; r++) {
        starts[r] = glyph_count;
        for (unsigned j = 0; j < count[r]; j++) {
            uint32_t c = first[r] + j;
            const gfx_glyph_t *g = find_glyph(f, c);
            const unsigned char *p = at(f, g);
            unsigned n = 4 + ((p[0] + 1) / 2) * p[1];
            if (data_size + n + 4 > sizeof data) {
                fprintf(stderr, "too many launcher glyphs\n");
                return 1;
            }
            memcpy(data + data_size, p, n);
            glyphs[glyph_count++] = (out_glyph_t){data_size, g->advance, c};
            data_size += n;
        }
    }
    memset(data + data_size, 0, 4);
    puts("/* Inter 4.001, SIL OFL 1.1. See LICENSES/Inter-OFL.txt. */");
    puts("#include \"gfx/assets.h\"\n#include \"gfx/font.h\"");
    puts("static const uint8_t data[] = {");
    for (unsigned i = 0; i < data_size + 4; i++) {
        if (i % 16 == 0)
            fputs("    ", stdout);
        printf("%u,", (unsigned)data[i]);
        if (i % 16 == 15 || i + 1 == data_size + 4)
            putchar('\n');
    }
    puts("};");
    puts("static const gfx_glyph_t glyphs[] = {");
    for (unsigned i = 0; i < glyph_count; i++) {
        printf("    {%u, %u, 0}, /* U+%04X */\n", glyphs[i].bitmap, glyphs[i].advance,
               (unsigned)glyphs[i].c);
    }
    puts("};");
    puts("static const gfx_range_t ranges[] = {");
    for (unsigned r = 0; r < ranges; r++)
        printf("    {0x%04x, %u, %u},\n", (unsigned)first[r], count[r], starts[r]);
    puts("};");
    printf("const gfx_font_t gfx_font_inter_17_600 = {data, glyphs, NULL, ranges, %u, 0};\n",
           ranges);
    return ferror(stdout);
}
