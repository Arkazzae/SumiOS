#include <stddef.h>
#include <stdint.h>

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (size_t i = 0; i < n; ++i)
        if (p[i] != q[i])
            return p[i] - q[i];
    return 0;
}

void *memset(void *dst, int value, size_t n)
{
    unsigned char *p = dst;
    while (n--)
        *p++ = value;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *p = dst;
    const unsigned char *q = src;
#if S3_VENDOR_ON || defined S3_VENDOR_JOIN || defined S3_VENDOR_BLE
    /* The closed library puts the keys of a connection into the MAC's registers
     * with this. Those take whole words only: byte by byte a wrong key arrives,
     * without an error. The ROM's memcpy, which the library is made for, copies
     * whole words when both sides are aligned. The Bluetooth library hands it no
     * register, and gets the same one. */
    typedef uint32_t __attribute__((may_alias)) word_t;
    if (!(((uintptr_t)p | (uintptr_t)q) & 3))
        for (; n >= 4; n -= 4, p += 4, q += 4)
            *(word_t *)(void *)p = *(const word_t *)(const void *)q;
#endif
    while (n--)
        *p++ = *q++;
    return dst;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        ++n;
    return n;
}
