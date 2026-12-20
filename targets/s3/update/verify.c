/* Authenticate an existing SumiOS card update without writing any flash.
 * No signing, network time or private keys on this path. */
#include "verify.h"
#include "p256.h"
#include <string.h>

static bool verify(void *context, int key, const uint8_t digest[32], const uint8_t signature[64])
{
    (void)context;
    return s3_signed(key, digest, signature);
}

static void start(void *context)
{
    s3_sha256_begin(context);
}

static void add(void *context, const void *data, size_t n)
{
    s3_sha256_add(context, data, n);
}

static void finish(void *context, uint8_t digest[32])
{
    s3_sha256_end(context, digest);
}

void s3_update_begin(s3_update_t *s)
{
    s->closed = false;
    s->io = (update_io_t){.context = &s->hash, .slot = S3_RELEASE_SLOT, .verify = verify,
                           .hash_start = start, .hash_add = add, .hash_end = finish};
    s->io.keys = s3_key_mask();
    update_file_start(&s->file, &s->io, S3_RELEASE_BOARD, false);
}

update_error_t s3_update_feed(s3_update_t *s, const void *bytes, size_t count)
{
    update_file_t *f = &s->file;
    if (s->closed)
        return UPDATE_STOPPED;
    if (f->error || !count)
        return f->error;
    const uint8_t *p = bytes;
    if (f->stage != UPDATE_FILE_IMAGE) {
        size_t used = update_file_feed(f, p, count);
        if (f->stage != UPDATE_FILE_IMAGE)
            return f->error;
        s3_sha256_begin(&s->hash);
        p += used;
        count -= used;
    }
    uint32_t at = f->w.at;
    if (count > f->d.size - at)
        return f->error = UPDATE_DAMAGED;
    if (at < UPDATE_HEAD) {
        size_t n = count < UPDATE_HEAD - at ? count : UPDATE_HEAD - at;
        memcpy(f->w.head + at, p, n);
        if (at + n == UPDATE_HEAD && !update_image_header(f->w.head, &f->d))
            return f->error = UPDATE_DAMAGED;
    }
    s3_sha256_add(&s->hash, p, count);
    f->w.at += (uint32_t)count;
    return UPDATE_OK;
}

update_error_t s3_update_end(s3_update_t *s)
{
    if (s->closed)
        return UPDATE_STOPPED;
    s->closed = true;
    const update_file_t *f = &s->file;
    if (f->error)
        return f->error;
    if (f->stage != UPDATE_FILE_IMAGE || f->w.at != f->d.size)
        return UPDATE_CUT;
    uint8_t digest[32];
    s3_sha256_end(&s->hash, digest);
    return memcmp(digest, f->d.sha256, sizeof digest) ? UPDATE_DAMAGED : UPDATE_OK;
}
