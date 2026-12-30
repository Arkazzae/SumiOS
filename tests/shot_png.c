/* RGB565 in native byte order from standard input as a PNG on standard output, for test_shot.py.
 * With a third argument the one write after that many fails, and then the exit code is 3. */
#include <stdio.h>
#include <stdlib.h>

#include "shot/png.h"

static long left = -1;

static bool put(void *context, const void *data, size_t size)
{
    if (size > SHOT_PIECE || !left--)
        return false;
    return fwrite(data, 1, size, context) == size;
}

int main(int argc, char **argv)
{
    static shot_png_t png;
    static uint16_t row[SHOT_WIDTH];
    if (argc < 3)
        return 2;
    int w = atoi(argv[1]), h = atoi(argv[2]);
    if (argc > 3)
        left = atol(argv[3]);
    bool ok = shot_png_begin(&png, w, h, put, stdout);
    if (w < 1 || w > SHOT_WIDTH || h < 1)
        return ok ? 1 : 4;
    if (shot_png_end(&png)) /* Not before the rows are there. */
        return 1;
    for (int y = 0; y < h; y++) {
        if (fread(row, sizeof *row, (size_t)w, stdin) != (size_t)w)
            return 2;
        ok &= shot_png_row(&png, row);
    }
    if (shot_png_row(&png, row))
        return 1;
    ok &= shot_png_end(&png);
    if (shot_png_end(&png))
        return 1;
    return ok ? 0 : 3;
}
