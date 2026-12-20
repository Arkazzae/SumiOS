#include "scan.h"
#include "system/catalog.h"
#include <stddef.h>
#include <string.h>

enum {
    CHUNK = 4096,
    CRC_FROM = offsetof(os_package_t, crc) + sizeof(uint32_t),
};
_Static_assert((S3_END - S3_APPS) % OS_APP_PAGE == 0 && (S3_END - S3_APPS) / OS_APP_PAGE < 100,
               "Expected a whole number of pages and a two-digit count");

/* Same aligned ROM read as the second stage, with its 8 MiB geometry. */
extern int rom_read(uint32_t offset, uint32_t *buffer, int32_t bytes);

static unsigned package(uint32_t at, void *scratch, void (*send)(const char *), char *id, bool *complete)
{
    if (rom_read(at, scratch, CHUNK)) {
        *complete = false;
        return 0;
    }
    const os_package_t *p = scratch;
    if (catalog_check(p, S3_END - at, CHUNK))
        return 0;

    /* Save everything needed before reading the next chunk over the header. */
    const uint32_t size = p->size, expected = p->crc, pages = catalog_pages(p);
    memcpy(id, p->id, sizeof p->id);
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
        if (rom_read(at + done, scratch, (bytes + 3) & ~3u)) {
            *complete = false;
            return 0;
        }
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

bool s3_scan(void *scratch, void (*send)(const char *), s3_entry_t *targets, size_t total)
{
    bool complete = true;
    unsigned count = 0;
    for (size_t i = 0; i < total; ++i)
        targets[i].offset = 0;
    for (uint32_t at = S3_APPS; at < S3_END;) {
        char id[sizeof(((os_package_t *)0)->id)];
        unsigned pages = package(at, scratch, send, id, &complete);
        if (pages)
            for (size_t i = 0; i < total; ++i)
                if (!strncmp(targets[i].id, id, sizeof id))
                    targets[i].offset = targets[i].offset ? UINT32_MAX : at;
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
    for (size_t i = 0; i < total; ++i)
        if (targets[i].offset == UINT32_MAX) {
            targets[i].offset = 0;
            complete = false;
        }
    return complete;
}
