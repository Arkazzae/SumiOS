#define _POSIX_C_SOURCE 200809L

#include "common/picture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "common/png.h"

/* A channel of `bits` to 8 bits, rounded. */
static uint8_t widen(unsigned v, unsigned bits)
{
    unsigned top = (1u << bits) - 1;
    return (uint8_t)((v * 510 + top) / (2 * top));
}

static bool same_file(const char *path, const uint8_t *data, size_t size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    uint8_t *old = malloc(size + 1);
    size_t n = old ? fread(old, 1, size + 1, f) : 0;
    bool same = n == size && !memcmp(old, data, size);
    free(old);
    fclose(f);
    return same;
}

static bool write_new(const char *path, const uint8_t *data, size_t size)
{
    char name[512];
    int n = snprintf(name, sizeof name, "build/pictures/%s", path);
    if (n < 0 || (size_t)n >= sizeof name)
        return false;
    for (char *p = name + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(name, 0777);
            *p = '/';
        }
    }
    FILE *f = fopen(name, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, size, f) == size;
    return !fclose(f) && ok;
}

bool picture_same(const char *path, const uint16_t *pixels, int w, int h)
{
    size_t count = (size_t)w * (size_t)h, size;
    uint8_t *rgb = malloc(count * 3);
    if (!rgb)
        return false;
    for (size_t i = 0; i < count; i++) {
        rgb[i * 3] = widen(pixels[i] >> 11, 5);
        rgb[i * 3 + 1] = widen(pixels[i] >> 5 & 63, 6);
        rgb[i * 3 + 2] = widen(pixels[i] & 31, 5);
    }
    uint8_t *png = png_encode(rgb, w, h, &size);
    free(rgb);
    bool same = png && same_file(path, png, size);
    if (png && !same) {
        bool saved = write_new(path, png, size);
        printf("%s: %s build/pictures/%s\n", path,
               saved ? "differs, see" : "differs, and cannot write", path);
    }
    free(png);
    return same;
}
