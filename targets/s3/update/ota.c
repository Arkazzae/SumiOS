/* Signed native Cardputer updates. No SDK, dynamic allocation or storage
 * callbacks during the verification pass. The loader uses the same parser. */
#include "ota.h"
#include "p256.h"
#include <string.h>

/* Five numbers give the release order, including alpha < beta < rc < final.
 * Every field is bounded before a delimiter or NUL can be consumed. */
static bool version(const char text[32], unsigned v[5])
{
    unsigned p = 0;
    for (unsigned field = 0; field < 5; ++field) {
        if (field == 3) {
            v[4] = 0;
            v[3] = 3;
            if (p < 32 && !text[p])
                break;
            if (p == 32 || text[p++] != '-')
                return false;
            static const char *const stages[] = {"alpha.", "beta.", "rc."};
            for (unsigned i = 0; i < 3; ++i) {
                unsigned n = strlen(stages[i]);
                if (n < 32 - p && !memcmp(text + p, stages[i], n)) {
                    v[3] = i;
                    p += n;
                    break;
                }
            }
            if (v[3] == 3)
                return false;
            continue;
        }
        unsigned start = p, value = 0;
        while (p < 32 && text[p] >= '0' && text[p] <= '9') {
            if (p - start == 5)
                return false;
            value = value * 10 + (unsigned)(text[p++] - '0');
        }
        if (p == start || p == 32 || (p > start + 1 && text[start] == '0') ||
            (field < 2 && text[p++] != '.'))
            return false;
        v[field] = value;
    }
    for (; p < 32; ++p)
        if (text[p])
            return false;
    return true;
}

bool ota_newer(const char next[32], const char current[32])
{
    unsigned a[5], b[5];
    if (!version(next, a) || !version(current, b))
        return false;
    for (unsigned i = 0; i < 5; ++i)
        if (a[i] != b[i])
            return a[i] > b[i];
    return false;
}

bool ota_authorize(const ota_header_t *h, const ota_running_t *r)
{
    static const char board[16] = "cardputer-adv";
    if (memcmp(h->magic, "SumiOS S3 OTA 01", 16) || memcmp(h->board, board, 16) ||
        h->layout != 1 || h->size <= IMAGE_LIMIT || h->size > OTA_LIMIT || h->size % 16 ||
        h->resident.size < 96 || h->resident.size > IMAGE_LIMIT || h->resident.size % 16 ||
        memcmp(h->reserved, (const uint8_t[16]){0}, 16) ||
        memcmp(h->catalog, r->catalog, 32) || !ota_newer(h->version, r->version))
        return false;
    uint8_t digest[32];
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, h, offsetof(ota_header_t, signature));
    s3_sha256_end(&hash, digest);
    return s3_signed(h->key, digest, h->signature);
}

static bool read_word(const ota_io_t *io, uint32_t at, uint32_t value)
{
    uint32_t word;
    return io->read(at, &word, sizeof word) && word == value;
}

bool ota_mark(const ota_io_t *io, uint32_t at)
{
    uint32_t word = OTA_MARK;
    return read_word(io, at, UINT32_MAX) && io->program(at, &word, sizeof word) &&
           read_word(io, at, word);
}

static bool active(const ota_running_t *r)
{
    return (r->state == OTA_FACTORY && r->slot == OTA_A) ||
           (r->state == OTA_STABLE && (r->slot == OTA_A || r->slot == OTA_B));
}

bool ota_confirm(const ota_io_t *io, ota_running_t *r)
{
    if (active(r))
        return true;
    if (r->state != OTA_TRIAL || (r->slot != OTA_A && r->slot != OTA_B))
        return false;
    ota_header_t h;
    uint32_t at = ota_meta(r->slot);
    if (!io->read(at, &h, sizeof h) || memcmp(&h.resident, &r->resident, sizeof r->resident) ||
        memcmp(h.version, r->version, 32) || memcmp(h.catalog, r->catalog, 32) ||
        !read_word(io, at + OTA_TRIED, OTA_MARK) || !ota_mark(io, at + OTA_ACCEPTED))
        return false;
    r->state = OTA_STABLE;
    return true;
}

/* The firmware and the loader both need to agree on the active slot.
 * Do not cancel a staged trial by starting another install before reset. */
static bool prepare(ota_stream_t *s)
{
    const ota_running_t *r = s->running;
    const ota_io_t *io = s->io;
    if (!active(r) || !ota_authorize(&s->header, r))
        return false;
    s->slot = r->slot == OTA_A ? OTA_B : OTA_A;
    if (!io)
        return true;
    if (memcmp(&s->header, s->approved, sizeof s->header))
        return false;
    ota_header_t old;
    uint32_t at = ota_meta(s->slot);
    if (!io->read(at, &old, sizeof old))
        return false;
    if (ota_authorize(&old, r)) {
        uint32_t tried, accepted;
        if (!io->read(at + OTA_TRIED, &tried, 4) || !io->read(at + OTA_ACCEPTED, &accepted, 4) ||
            tried == UINT32_MAX || accepted == OTA_MARK)
            return false;
    }
    if (!io->erase(at))
        return false;
    /* Verify every byte of the erased descriptor and both one-way flags. */
    if (!io->read(at, &old, sizeof old))
        return false;
    for (size_t i = 0; i < sizeof old; ++i)
        if (((const uint8_t *)&old)[i] != 255)
            return false;
    return read_word(io, at + OTA_TRIED, UINT32_MAX) &&
           read_word(io, at + OTA_ACCEPTED, UINT32_MAX);
}

void ota_begin(ota_stream_t *s, const ota_running_t *r,
               const ota_io_t *io, const ota_header_t *approved)
{
    *s = (ota_stream_t){.running = r, .io = io, .approved = approved,
                        .closed = !r || (!!io != !!approved)};
    s3_sha256_begin(&s->hash);
    s3_sha256_begin(&s->resident);
}

static bool page(ota_stream_t *s, unsigned offset, unsigned n)
{
    const ota_io_t *io = s->io;
    if (!offset) {
        uint32_t length;
        memcpy(&length, s->page + 40, 4);
        if (s->page[0] != 0xe9 || s->page[1] != 2 || s->page[12] != 9 || s->page[13] ||
            memcmp(s->page + 32, "S3MAP001", 8) || length != s->header.size - IMAGE_LIMIT)
            return false;
    }
    if (io) {
        _Alignas(4) uint8_t check[OTA_PAGE];
        uint32_t at = s->slot + offset;
        if ((!(at % OTA_SECTOR) && !io->erase(at)) ||
            !io->program(at, s->page, n) || !io->read(at, check, n) || memcmp(check, s->page, n))
            return false;
        s3_sha256_add(&s->hash, check, n);
    } else {
        s3_sha256_add(&s->hash, s->page, n);
    }
    if (offset < s->header.resident.size) {
        unsigned left = s->header.resident.size - offset;
        s3_sha256_add(&s->resident, s->page, n < left ? n : left);
    }
    return true;
}

bool ota_feed(ota_stream_t *s, const void *data, size_t n)
{
    if (s->closed)
        return false;
    s->closed = true; /* Every failure, including an extra byte, is terminal. */
    const uint8_t *p = data;
    if (s->count < OTA_PAGE) {
        unsigned take = OTA_PAGE - s->count;
        if (take > n)
            take = n;
        memcpy((uint8_t *)&s->header + s->count, p, take);
        s->count += take;
        n -= take;
        p += take;
        if (s->count == OTA_PAGE && !prepare(s))
            return false;
    }
    while (n) {
        uint32_t offset = s->count - OTA_PAGE;
        if (n > s->header.size - offset)
            return false;
        unsigned used = offset % OTA_PAGE, take = OTA_PAGE - used;
        if (take > n)
            take = n;
        memcpy(s->page + used, p, take);
        if ((used + take == OTA_PAGE || offset + take == s->header.size) &&
            !page(s, offset - used, used + take))
            return false;
        s->count += take;
        p += take;
        n -= take;
    }
    s->closed = false;
    return true;
}

/* Call only after the transport has checked exact EOF and file chain.
 * The signature page publishes the new slot after every payload readback. */
bool ota_finish(ota_stream_t *s)
{
    if (s->closed)
        return false;
    s->closed = true;
    if (!s->slot || s->count != OTA_PAGE + s->header.size)
        return false;
    uint8_t digest[32];
    s3_sha256_end(&s->resident, digest);
    if (memcmp(s->resident.state, s->header.resident.digest, 32))
        return false;
    s3_sha256_end(&s->hash, digest);
    if (memcmp(digest, s->header.digest, 32))
        return false;
    if (!s->io)
        return true;
    ota_header_t check;
    uint32_t at = ota_meta(s->slot);
    return s->io->program(at, &s->header, sizeof s->header) &&
           s->io->read(at, &check, sizeof check) && !memcmp(&s->header, &check, sizeof check);
}
