/* MD5 from RFC 1321, only for the Subsonic token, which the protocol
 * defines as md5(password + salt). Never use it for anything new. */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t state[4];
    uint64_t bytes;
    uint8_t block[64];
} svc_md5_t;

void svc_md5_begin(svc_md5_t *m);
void svc_md5_add(svc_md5_t *m, const void *data, size_t size);
void svc_md5_end(svc_md5_t *m, uint8_t digest[16]);
