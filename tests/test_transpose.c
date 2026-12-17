#include "../components/gfx/src/transpose.h"
#include "test.h"

static _Alignas(16) uint16_t rows[GFX_W * GFX_ROWS], columns[16 * GFX_ROWS + 8];

int main(void)
{
    for (int i = 0; i < GFX_W * GFX_ROWS; i++)
        rows[i] = (uint16_t)(i * 40503u >> 3);
    for (int x = 0; x + 16 <= GFX_W; x += 8) {
        for (int n = 8; n <= 16; n += 8) {
            columns[n * GFX_ROWS] = 0xbeef;
            gfx_transpose(rows + x, n, columns);
            CHECK_EQ(columns[n * GFX_ROWS], 0xbeef);
            for (int i = 0; i < n; i++)
                for (int y = 0; y < GFX_ROWS; y++)
                    CHECK_EQ(columns[i * GFX_ROWS + y], rows[y * GFX_W + x + i]);
        }
    }
    TEST_END();
}
