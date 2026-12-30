/* Opens pictures for test_pictures_compare.py. Each line on the input names a view:
 *     <memory> <work per step> <width> <height> <left> <top> <x> <y> <w> <h> <file>
 * A width of 0 only opens the file. The answer is one line, "<result> <format> <width> <height>
 * <painted> <steps>", and 240 x 135 pixels in RGB565 unless nothing was drawn. */
#include <stdio.h>
#include <stdlib.h>

#include "pictures/pictures.h"

static size_t read_file(void *user, uint32_t at, void *data, size_t size)
{
    return fseek(user, at, SEEK_SET) ? 0 : fread(data, 1, size, user);
}

int main(void)
{
    static uint16_t pixels[PICTURE_W * PICTURE_H];
    char name[1024];
    long memory, work, v[8];
    while (scanf("%ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %1023[^\n]", &memory, &work, v, v + 1, v + 2,
                 v + 3, v + 4, v + 5, v + 6, v + 7, name) == 11) {
        FILE *f = fopen(name, "rb");
        if (!f)
            return 1;
        fseek(f, 0, SEEK_END);
        picture_source_t source = {read_file, f, (uint32_t)ftell(f)};
        void *block = malloc((size_t)memory); /* Exactly as much, so that the sanitizer sees more. */
        picture_result_t r = picture_open(block, (size_t)memory, &source);
        picture_t *p = block;
        uint32_t w = 0, h = 0;
        int steps = 0;
        if (r == PICTURE_MORE)
            picture_size(p, &w, &h);
        if (r == PICTURE_MORE && v[0]) {
            picture_view(p, &(picture_view_t){(int32_t)v[0], (int32_t)v[1], (int32_t)v[2], (int32_t)v[3],
                                              (int16_t)v[4], (int16_t)v[5], (int16_t)v[6], (int16_t)v[7],
                                              true});
            while ((r = picture_step(p, pixels, (int32_t)work)) == PICTURE_MORE)
                steps++;
        }
        bool painted = v[0] && w && picture_painted(p);
        printf("%d %d %u %u %d %d\n", r, picture_format(p), w, h, painted, steps);
        if (painted)
            fwrite(pixels, 1, sizeof pixels, stdout);
        fflush(stdout);
        free(block);
        fclose(f);
    }
    return 0;
}
