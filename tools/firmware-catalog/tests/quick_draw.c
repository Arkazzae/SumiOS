/* Simulate the LCD and check the bounds of every four-line transfer. */
#include "quick_draw.h"
#include "panel.h"
#include "quick.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint16_t panel[135][240];
static unsigned calls, first;
bool s3_panel_rows(unsigned y, unsigned rows, const uint16_t *pixels)
{
    assert(y == first + calls * 4);
    assert(rows > 0 && rows <= 4 && y + rows <= 135);
    memcpy(panel[y], pixels, rows * sizeof panel[0]);
    ++calls;
    return true;
}
static void ppm(const char *file)
{
    FILE *f = fopen(file, "wb");
    assert(f);
    fprintf(f, "P6\n240 135\n255\n");
    for (int y = 0; y < 135; y++)
        for (int x = 0; x < 240; x++) {
            int p = panel[y][x];
            fputc((p >> 11) * 255 / 31, f);
            fputc((p >> 5 & 63) * 255 / 63, f);
            fputc((p & 31) * 255 / 31, f);
        }
    assert(!fclose(f));
}
int main(void)
{
    uint16_t stripe[QUICK_WORDS + 2] = {0};
    stripe[0] = stripe[QUICK_WORDS + 1] = 0x1234;
    for (int guest = 0; guest <= 1; guest++)
        for (int state = Q_LOGO; state <= Q_ARMED; state++) {
            calls = 0;
            first = state == Q_LOGO ? 104 : 0;
            if (!guest && state == Q_FOURTH) {
                assert(!quick_draw(stripe + 1, state, guest));
                continue;
            }
            assert(quick_draw(stripe + 1, state, guest));
            assert(calls == (135 - first + 3) / 4);
            assert(stripe[0] == 0x1234 && stripe[QUICK_WORDS + 1] == 0x1234);
            if (state >= Q_MAIN && state <= Q_FOURTH) {
                for (int row = 0; row < 3 + guest; row++)
                    assert((panel[42 + row * 26][52] == 65535) == (row + 1 == state));
            }
            if (guest && state == Q_SECOND)
                ppm("private/selector.ppm");
            if (guest && state == Q_ARMED)
                ppm("private/handoff.ppm");
            if (!guest && state == Q_SECOND)
                ppm("private/no-guest.ppm");
        }
    assert(!quick_draw(NULL, Q_MAIN, false) && !quick_draw(stripe, 999, true));
    puts("All LCD frames and stripe bounds OK");
}
