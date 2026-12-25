/* Host build step. Keep only the Inter 17 glyphs used by launcher labels.
 * The application fonts remain complete for user input. */
#include <stdio.h>
#include "gfx/assets.h"
#include "gfx/font.h"
#include "gfx/text.h"
#include "text/text.h"

static unsigned size; /* Of the bitmaps so far. */

static const gfx_glyph_t *find(const gfx_font_t *f, unsigned c)
{
    for (const gfx_range_t *r = f->ranges; r < f->ranges + f->range_count; ++r)
        if (c >= r->first && c - r->first < r->count)
            return &f->glyphs[r->glyph + c - r->first];
    return NULL;
}

static unsigned bitmap(const gfx_font_t *f, unsigned offset)
{
    const uint8_t *p = f->data + offset;
    unsigned n = 4 + (p[0] + 1) / 2 * p[1], at = size;
    for (unsigned j = 0; j < n; ++j)
        printf("%u,", (unsigned)p[j]);
    putchar('\n');
    size += n;
    return at;
}

int main(void)
{
    const gfx_font_t *f = &gfx_font_inter_17_600;
    static const text_t names[] = {TEXT_TIMER, TEXT_STOPWATCH, TEXT_QR_CODES, TEXT_SYSTEM,
                                   TEXT_PAD};
    static bool labels[0x10000];
    static struct { unsigned c, offset, mark; const gfx_glyph_t *from; } kept[256];
    unsigned count = 0;
    labels[' '] = true;
    for (unsigned i = 0; i < TEXT_LANGUAGES; ++i)
        for (unsigned j = 0; j < sizeof names / sizeof *names; ++j) {
            const char *name = text_in(text_codes[i], names[j]);
            while (*name) {
                uint32_t c = gfx_utf8(&name, name + 4);
                if (c >= 0xfffd || !find(f, c)) {
                    fprintf(stderr, "Unsupported launcher label in %s\n", text_codes[i]);
                    return 1;
                }
                labels[c] = true;
            }
        }
    puts("/* Inter 4.001, SIL OFL 1.1. See LICENSES/Inter-OFL.txt. */");
    puts("#include \"gfx/assets.h\"\n#include \"gfx/font.h\"");
    puts("static const uint8_t data[] = {");
    for (unsigned c = 0; c < 0x10000; ++c) {
        if (!labels[c])
            continue;
        if (count == sizeof kept / sizeof *kept) {
            fprintf(stderr, "Too many characters in the launcher labels\n");
            return 1;
        }
        const gfx_glyph_t *g = find(f, c);
        kept[count].c = c;
        kept[count].from = g;
        kept[count].offset = bitmap(f, g->bitmap);
        kept[count++].mark = g->mark ? bitmap(f, f->marks[g->mark - 1]) : 0;
    }
    puts("0,0,0,0};\nstatic const uint16_t marks[] = {");
    unsigned marks = 0;
    for (unsigned i = 0; i < count; ++i)
        if (kept[i].from->mark)
            printf("%u,", kept[i].mark);
    puts("0};\nstatic const gfx_glyph_t glyphs[] = {");
    for (unsigned i = 0; i < count; ++i)
        printf("{%u,%u,%u},\n", kept[i].offset, (unsigned)kept[i].from->advance,
               kept[i].from->mark ? ++marks : 0);
    puts("};\nstatic const gfx_range_t ranges[] = {");
    unsigned ranges = 0;
    for (unsigned i = 0, first = 0; i < count; ++i)
        if (i + 1 == count || kept[i + 1].c != kept[i].c + 1) {
            printf("{%u,%u,%u},\n", kept[first].c, i + 1 - first, first);
            first = i + 1;
            ++ranges;
        }
    printf("};\nconst gfx_font_t gfx_font_inter_17_600 = {data, glyphs, marks, ranges, %u, 0};\n", ranges);
    return ferror(stdout);
}
