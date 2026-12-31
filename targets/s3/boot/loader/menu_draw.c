/* Four display rows at a time, independent of the primary's drawing buffers. */
#include "menu.h"
#include "../../panel.h"
#include <string.h>

enum { W = 240, H = 135, LINES = 4, INK = 0xffff, DIM = 0x2104, TRACK = 0x4228, TIES = 0x8410 };
enum { TITLE, HOME, OTHER, FILES, SETTINGS, HINT, WAIT, CANCEL, LABELS };

typedef struct {
    uint16_t at;
    int8_t x, y;
    uint8_t w, h, step;
} glyph_t;
typedef struct {
    char language[3];
    uint16_t at[LABELS];
} page_t;
#include "letters.h"

static void letters(uint16_t *line, int y, const page_t *page, unsigned label, int x, int center, bool on)
{
    static const uint16_t tones[2][4] = {{0, 0x52aa, 0xad55, INK}, {INK, 0xad55, 0x52aa, 0}};
    const uint8_t *p = labels + page->at[label];
    if (x < 0)
        x = (W - *p) / 2;
    for (++p; *p; ++p) {
        const glyph_t *g = &glyphs[*p - 1];
        int row = y - center - 5 - g->y;
        if (row >= 0 && row < g->h) {
            unsigned k = row * g->w;
            for (int i = 0; i < g->w; ++i, ++k) {
                unsigned v = bits[g->at + k / 4] >> ((k % 4) * 2) & 3;
                int at = x + g->x + i;
                if (v && (unsigned)at < W)
                    line[at] = tones[on][v];
            }
        }
        x += g->step;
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

static void draw_line(uint16_t *line, int y, const page_t *page, int state, bool guest)
{
    memset(line, 0, W * sizeof *line);
    if (state == MENU_HINT) {
        letters(line, y, page, HINT, -1, 115, false);
        return;
    }
    if (state == MENU_WAIT) {
        letters(line, y, page, WAIT, -1, 54, false);
        letters(line, y, page, CANCEL, -1, 87, false);
        return;
    }
    if (y < 29) {
        letters(line, y, page, TITLE, 12, 15, false);
        return;
    }
    int count = guest ? 4 : 3;
    edge(line, y, count, state - MENU_HOME);
    int row = (y - 29) / 26;
    if (row >= count)
        return;
    bool on = row == state - MENU_HOME;
    int offset = y - 42 - 26 * row;
    if (!on && (offset < -12 || offset >= 12))
        return;
    int corner = offset < 0 ? -1 - offset : offset;
    static const uint8_t pad[13] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 3, 5};
    int left = (on ? 44 : 48) + pad[corner + (int)!on];
    int right = (on ? 236 : 232) - pad[corner + (int)!on];
    for (int x = left; x < right; x++)
        line[x] = on ? INK : DIM;
    unsigned label = !row ? HOME : row == count - 1 ? SETTINGS : row == count - 2 ? FILES : OTHER;
    letters(line, y, page, label, 57, 42 + row * 26, on);
}

bool loader_draw(const loader_menu_t *menu, unsigned state)
{
    const page_t *page = pages;
    for (unsigned i = 0; i < sizeof pages / sizeof *pages; ++i) {
        if (!memcmp(pages[i].language, "en", 3))
            page = pages + i;
        if (!memcmp(pages[i].language, menu->language, 3)) {
            page = pages + i;
            break;
        }
    }
    uint16_t stripe[W * LINES];
    for (int y = state == MENU_HINT ? 104 : 0; y < H; y += LINES) {
        unsigned n = y + LINES > H ? H - y : LINES;
        for (unsigned j = 0; j < n; ++j)
            draw_line(stripe + j * W, y + j, page, state, menu->guest);
        if (!s3_panel_rows(y, n, stripe))
            return false;
    }
    return true;
}
