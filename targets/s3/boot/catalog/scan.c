#include "scan.h"
#include "system/catalog.h"
#include <stddef.h>

enum {
    APPS = 0x530000, END = 0x800000, CHUNK = 4096,
    CRC_FROM = offsetof(os_package_t, crc) + sizeof(uint32_t),
};
_Static_assert((END - APPS) % OS_APP_PAGE == 0 && (END - APPS) / OS_APP_PAGE < 100,
               "Expected a whole number of pages and a two-digit count");

/* Same aligned ROM read as the second stage, with its 8 MiB geometry. */
extern int rom_read(uint32_t offset, uint32_t *buffer, int32_t bytes);

static unsigned package(uint32_t at, void *scratch, void (*send)(const char *))
{
    if (rom_read(at, scratch, CHUNK))
        return 0;
    const os_package_t *p = scratch;
    if (catalog_check(p, END - at, CHUNK))
        return 0;

    /* Save everything needed before reading the next chunk over the header. */
    const uint32_t size = p->size, expected = p->crc, pages = catalog_pages(p);
    char line[5 + sizeof p->id + 1 + 8 + 2] = "@app ";
    unsigned n = 5;
    for (unsigned i = 0; p->id[i]; ++i)
        line[n++] = p->id[i];
    line[n++] = ' ';

    uint32_t done = size < CHUNK ? size : CHUNK;
    uint32_t crc = catalog_crc(0, (const uint8_t *)scratch + CRC_FROM, done - CRC_FROM);
    while (done < size) {
        uint32_t bytes = size - done;
        if (bytes > CHUNK)
            bytes = CHUNK;
        /* Read complete words but exclude any padding past the package. */
        if (rom_read(at + done, scratch, (bytes + 3) & ~3u))
            return 0;
        crc = catalog_crc(crc, scratch, bytes);
        done += bytes;
    }
    if (crc != expected)
        return 0;
    for (unsigned i = 0; i < 8; ++i)
        line[n++] = "0123456789abcdef"[(crc >> (28 - i * 4)) & 15];
    line[n++] = '\n';
    line[n] = 0;
    send(line);
    return pages;
}

void s3_scan(void *scratch, void (*send)(const char *))
{
    unsigned count = 0;
    for (uint32_t at = APPS; at < END;) {
        unsigned pages = package(at, scratch, send);
        /* Only a verified package can claim the next page. */
        at += (pages ? pages : 1) * OS_APP_PAGE;
        count += pages != 0;
    }
    char line[] = "@apps 00\n";
    unsigned n = 6;
    if (count >= 10)
        line[n++] = '0' + count / 10;
    line[n++] = '0' + count % 10;
    line[n++] = '\n';
    line[n] = 0;
    send(line);
}
