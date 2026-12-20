/* Write a new volume with the firmware's own allocator, commit and mount.
 * The only I/O is a stream of selected records in and a verified volume out. */
#include "store.h"
#include "tests/nor.h"
#include <stdio.h>
#include <string.h>

static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];
static uint8_t input[S3_VOLUME + 1];

static bool name_ok(const char *s)
{
    size_t n = strnlen(s, 16);
    if (!n || n == 16)
        return false;
    while (++n < 16)
        if (s[n])
            return false;
    return true;
}

/* Each record has two NUL-padded names, a little-endian length and the value. */
static bool records(size_t end, bool verify)
{
    uint8_t check[1024];
    if (end <= 4 || end > S3_VOLUME || memcmp(input, "S3K1", 4))
        return false;
    for (size_t at = 4; at < end;) {
        if (end - at < 34)
            return false;
        const char *id = (const char *)&input[at], *name = id + 16;
        unsigned n = input[at + 32] | input[at + 33] << 8;
        at += 34;
        if (!name_ok(id) || !name_ok(name) || !n || n > sizeof check || n > end - at)
            return false;
        bool qr = !strcmp(id, "qr");
        unsigned key = qr ? s3_qr_key(name) : S3_KEYS;
        if (qr && key == S3_KEYS)
            return false;
        size_t size = qr ? s3_load(key, check, sizeof check)
                         : s3_app_load(id, name, check, sizeof check);
        if (verify) {
            if (size != n || memcmp(check, input + at, n))
                return false;
        } else if (size || !(qr ? s3_save(key, input + at, n)
                               : s3_app_save(id, name, input + at, n))) {
            return false;
        }
        at += n;
    }
    return true;
}

int main(void)
{
    const uint16_t one = 1;
    size_t n = fread(input, 1, sizeof input, stdin);
    memset(disk, 0xff, sizeof disk);
    if (*(const uint8_t *)&one != 1 || ferror(stdin) || !feof(stdin) ||
        !s3_store_mount(scratch, sizeof scratch) || !records(n, false) ||
        !s3_store_flush() || !s3_store_mount(scratch, sizeof scratch) ||
        !records(n, true) || nor.invalid)
        return 1;
    return fwrite(disk, 1, sizeof disk, stdout) == sizeof disk && !fflush(stdout) ? 0 : 1;
}
