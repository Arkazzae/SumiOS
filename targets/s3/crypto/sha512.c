/* SHA-384 and SHA-512 padding and buffering. The compression function
 * sits behind s3_sha512_blocks so a hardware engine can take its place. */
#include "sha512.h"
#include <string.h>

void s3_sha512_begin(s3_sha512_t *hash, bool sha384)
{
    static const uint64_t initial[2][8] = {
        {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
         0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179},
        {0xcbbb9d5dc1059ed8, 0x629a292a367cd507, 0x9159015a3070dd17, 0x152fecd8f70e5939,
         0x67332667ffc00b31, 0x8eb44a8768581511, 0xdb0c2e0d64f98fa7, 0x47b5481dbefa4fa4},
    };
    memcpy(hash->state, initial[sha384], sizeof hash->state);
    hash->bytes = 0;
}

void s3_sha512_add(s3_sha512_t *hash, const void *input, size_t size)
{
    const uint8_t *p = input;
    unsigned used = hash->bytes % 128;
    hash->bytes += size;
    if (used && size) {
        unsigned take = 128 - used < size ? 128 - used : (unsigned)size;
        memcpy(hash->block + used, p, take);
        p += take;
        size -= take;
        if (used + take < 128)
            return;
        s3_sha512_blocks(hash->state, hash->block, 1);
    }
    if (size >= 128) {
        s3_sha512_blocks(hash->state, p, size / 128);
        p += size & ~(size_t)127;
        size %= 128;
    }
    if (size)
        memcpy(hash->block, p, size);
}

void s3_sha512_end(s3_sha512_t *hash, uint8_t *digest, size_t size)
{
    uint64_t bits = hash->bytes * 8;
    unsigned at = hash->bytes % 128;
    hash->block[at++] = 0x80;
    if (at > 112) {
        memset(hash->block + at, 0, 128 - at);
        s3_sha512_blocks(hash->state, hash->block, 1);
        at = 0;
    }
    /* The upper 64 bits of the 128-bit length stay zero. */
    memset(hash->block + at, 0, 120 - at);
    for (unsigned i = 0; i < 8; ++i)
        hash->block[127 - i] = (uint8_t)(bits >> (8 * i));
    s3_sha512_blocks(hash->state, hash->block, 1);
    for (size_t i = 0; i < size; ++i)
        digest[i] = (uint8_t)(hash->state[i / 8] >> (56 - 8 * (i % 8)));
}
