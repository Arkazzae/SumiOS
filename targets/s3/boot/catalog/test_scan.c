/* Host-only ROM substitute. Read an apps.bin file without modifying it. */
#include "scan.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { FIRST = 0x530000, END = 0x800000 };
static FILE *partition;
static uint32_t fail_at;

int rom_read(uint32_t offset, uint32_t *buffer, int32_t bytes);
int rom_read(uint32_t offset, uint32_t *buffer, int32_t bytes)
{
    if (offset < FIRST || offset >= END || bytes <= 0 || bytes > 4096 ||
        (uint32_t)bytes > END - offset || offset % 4 || bytes % 4 || (uintptr_t)buffer % 4)
        abort();
    if (fail_at >= offset && fail_at - offset < (uint32_t)bytes)
        return 1;
    return fseek(partition, offset - FIRST, SEEK_SET) || fread(buffer, bytes, 1, partition) != 1;
}

static void emit(const char *text)
{
    fputs(text, stdout);
}

int main(int argc, char **argv)
{
    static uint32_t scratch[1024];
    if (argc != 2 && argc != 3)
        return 1;
    partition = fopen(argv[1], "rb");
    if (!partition)
        return 1;
    if (argc == 3)
        fail_at = FIRST + strtoul(argv[2], NULL, 0);
    s3_entry_t apps[] = {{"qr", 1}, {"level", 2}, {"absent", 3}};
    s3_scan(scratch, emit, apps, sizeof apps / sizeof *apps);
    for (unsigned i = 0; i < sizeof apps / sizeof *apps; ++i)
        printf("%s %x\n", apps[i].id, apps[i].offset);
    fclose(partition);
    return ferror(stdout);
}
