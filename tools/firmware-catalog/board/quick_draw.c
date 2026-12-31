/* Four display rows at a time. No dynamic allocation, filesystem or radio.
 * Reuses the system glyphs pre-rendered at build time. */
#include "quick_draw.h"
#include "labels.h"
#include "panel.h"
#include "quick.h"

enum { W = 240, H = 135, INK = 0xffff, DIM = 0x2104, TRACK = 0x4228, TIES = 0x8410 };

static void letters(uint16_t *line, int y, const mask_t *text, int x, int center, bool selected)
{
    static const uint16_t tones[2][4] = {{0x0000, 0x52aa, 0xad55, INK},
                                         {INK, 0xad55, 0x52aa, 0x0000}};
    int row = y - center + text->h / 2;
    if (row < 0 || row >= text->h)
        return;
    unsigned px = (unsigned)row * text->w;
    for (unsigned i = 0; i < text->w; ++i, ++px) {
        unsigned v = glyphs[text->offset + px / 4] >> ((px % 4) * 2) & 3;
        if (v)
            line[x + i] = tones[selected][v];
    }
}
static void edge(uint16_t *line, int y, int count, int selected)
{
    for (int i = 0; i < count; i++) {
        int row = i == count - 1 ? selected : i + (i >= selected);
        for (int x = 0; x < 50; x++) {
            int t = x < 2 ? 0 : x > 39 ? 38 : x - 2;
            int at = 42 + row * 26 * t * t * (114 - 2 * t) / (38 * 38 * 38);
            int k = y - at;
            if (row != selected) {
                if (k >= -1 && k <= 1)
                    line[x] = TRACK;
            } else if (k == 3 || k == -3)
                line[x] = INK;
            else if (k >= -5 && k <= 5 && !(x % 6))
                line[x] = TIES;
        }
    }
}
static void draw_line(uint16_t *line, int y, int state, bool guest)
{
    for (int x = 0; x < W; x++)
        line[x] = 0;
    if (state == Q_LOGO) {
        letters(line, y, &mask_hint, (W - mask_hint.w) / 2, 115, false);
        return;
    }
    if (state == Q_ARMED) {
        letters(line, y, &mask_title, (W - mask_title.w) / 2, 54, false);
        letters(line, y, &mask_cancel, (W - mask_cancel.w) / 2, 87, false);
        return;
    }
    if (y < 28) {
        letters(line, y, &mask_heading, 12, 15, false);
        return;
    }
    int count = guest ? 4 : 3;
    edge(line, y, count, state - 1);
    if (y < 29)
        return;
    int row = (y - 29) / 26;
    if (row >= count)
        return;
    bool on = row == state - 1;
    int offset = y - 42 - 26 * row;
    if (!on && (offset < -12 || offset >= 12))
        return;
    int corner = offset < 0 ? -1 - offset : offset;
    static const uint8_t pad[13] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 3, 5};
    int left = (on ? 44 : 48) + pad[corner + (int)!on];
    int right = (on ? 236 : 232) - pad[corner + (int)!on];
    for (int x = left; x < right; x++)
        line[x] = on ? INK : DIM;
    const mask_t *label = row == 0           ? &mask_home
                          : row == count - 1 ? &mask_settings
                          : row == count - 2 ? &mask_files
                                             : &mask_guest;
    letters(line, y, label, 57, 42 + row * 26, on);
}

bool quick_draw(uint16_t *stripe, int state, bool guest)
{
    if (!stripe || state < Q_LOGO || state > Q_ARMED || (!guest && state == Q_FOURTH))
        return false;
    for (int y = state == Q_LOGO ? 104 : 0; y < H; y += QUICK_LINES) {
        unsigned n = y + QUICK_LINES > H ? H - y : QUICK_LINES;
        for (unsigned j = 0; j < n; j++)
            draw_line(stripe + j * W, y + j, state, guest);
        if (!s3_panel_rows(y, n, stripe))
            return false;
    }
    return true;
}
