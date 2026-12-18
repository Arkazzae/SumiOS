/* Before cross compilation, pass both real input files through the same
 * selection and unpacking code that runs in the emulator. */
#include "image.h"
#include "pins.h"
#include <stdio.h>

static FILE *source;
static uint32_t base;
static uint32_t data[IMAGE_LIMIT / 4], code[SEGMENT_LIMIT / 4];

static int read_file(uint32_t address, uint32_t *buffer, int32_t bytes)
{
    if (address < base || address - base >= IMAGE_LIMIT)
        return 1;
    return fseek(source, address - base, SEEK_SET) || fread(buffer, bytes, 1, source) != 1;
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 1;
    for (unsigned i = 1; i <= 2; ++i) {
        source = fopen(argv[i], "rb");
        if (!source)
            return 1;
        base = i == 1 ? PRIMARY : RESCUE;
        uint32_t selected = choose_image(&primary_image, &rescue_image, read_file, data, code);
        fclose(source);
        if (selected != base) {
            fprintf(stderr, "Loader rejected %s\n", argv[i]);
            return 1;
        }
    }
    return 0;
}
