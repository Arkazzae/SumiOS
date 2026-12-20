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

static const uint8_t *map(uint32_t offset, uint32_t size)
{
    static uint8_t payload[MAPPED_LIMIT];
    if (size > sizeof payload || base != PRIMARY || offset != base + IMAGE_LIMIT ||
        fseek(source, IMAGE_LIMIT, SEEK_SET) ||
        fread(payload, size, 1, source) != 1 || fgetc(source) != EOF)
        return NULL;
    return payload;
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
        uint32_t selected = choose_image(&primary_image, &rescue_image, read_file, map, data, code);
        fclose(source);
        if (selected != base) {
            fprintf(stderr, "Loader rejected %s\n", argv[i]);
            return 1;
        }
    }
    return 0;
}
