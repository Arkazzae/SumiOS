/* Host build step. Keep only the Inter 17 glyphs used by launcher labels.
 * The application fonts remain complete for user input. */
#include <stdio.h>
#include "gfx/assets.h"
#include "gfx/font.h"
#include "text/text.h"

int main(void)
{
    const gfx_font_t *f = &gfx_font_inter_17_600;
    static const text_t names[] = {TEXT_TIMER, TEXT_STOPWATCH, TEXT_QR_CODES, TEXT_SYSTEM,
                                   TEXT_PAD};
    unsigned char labels[128] = {0};
    for (unsigned i = 0; i < TEXT_LANGUAGES; ++i)
        for (unsigned j = 0; j < sizeof names / sizeof *names; ++j) {
            const char *name = text_in(text_codes[i], names[j]);
            while (*name) {
                unsigned c = (unsigned char)*name++;
                if (c < 32 || c > 126) {
                    fprintf(stderr, "Unsupported launcher label in %s\n", text_codes[i]);
                    return 1;
                }
                labels[c] = 1;
            }
        }
    unsigned offset[128] = {0}, size = 0;
    puts("/* Inter 4.001, SIL OFL 1.1. See LICENSES/Inter-OFL.txt. */");
    puts("#include \"gfx/assets.h\"\n#include \"gfx/font.h\"");
    puts("static const uint8_t data[] = {");
    for (unsigned c = 32; c <= 126; ++c) {
        if (!labels[c])
            continue;
        offset[c] = size + 1;
        const gfx_glyph_t *g = &f->glyphs[c - 32];
        const uint8_t *p = f->data + g->bitmap;
        unsigned n = 4 + (p[0] + 1) / 2 * p[1];
        for (unsigned j = 0; j < n; ++j)
            printf("%u,", (unsigned)p[j]);
        putchar('\n');
        size += n;
    }
    puts("0,0,0,0};\nstatic const gfx_glyph_t glyphs[95] = {");
    for (unsigned c = 32; c <= 126; ++c)
        if (offset[c])
            printf("[%u] = {%u,%u,0},\n", c - 32, offset[c] - 1, (unsigned)f->glyphs[c-32].advance);
    puts("};\nconst gfx_font_t gfx_font_inter_17_600 = {data, glyphs, NULL, gfx_latin_ranges, 1, 0};");
    return ferror(stdout);
}
