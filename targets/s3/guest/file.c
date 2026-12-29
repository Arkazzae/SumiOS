#include "file.h"
#include <string.h>

enum { BEGIN, SEGMENT, TAIL, DIGEST, TABLE, BODY }; /* guest_file_t.step */
enum { APP = 0, DATA = 1, OTADATA = 0, NVS = 2, COREDUMP = 3, FAT = 0x81, LITTLEFS = 0x83, SPIFFS = 0x82,
       FACTORY = 0, OTA_0 = 0x10, TEST = 0x20, ENCRYPTED = 1 };

static uint32_t least(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static uint32_t sectors(uint32_t n)
{
    return (n + GUEST_SECTOR - 1) & ~(uint32_t)(GUEST_SECTOR - 1);
}

static bool files(const guest_part_t *p)
{
    return p->subtype >= FAT && p->subtype <= LITTLEFS;
}

void guest_file_begin(guest_file_t *f, uint32_t size)
{
    *f = (guest_file_t){.size = size, .app_end = size, .next = GUEST_HEAD};
    s3_sha256_begin(&f->hash);
}

static bool fail(guest_file_t *f, guest_error_t error)
{
    if (!f->error)
        f->error = error;
    return false;
}

/* --- The image at the file's start, then the one in the table --- */

/* A header of the image is whole. The first image of a file may be a second
 * stage, which lies where no guest may: strict keeps what would be wrong with
 * it until its segments have shown which one it is. */
static bool header(guest_file_t *f)
{
    if (f->step == BEGIN) {
        guest_error_t error = guest_image_head(&f->image, f->head, f->app_end - f->app);
        if (error == GUEST_NOT_FIRMWARE || error == GUEST_OTHER_CHIP)
            return fail(f, error);
        f->strict = error;
        f->step = SEGMENT;
        f->entries = f->image.total;
    } else if (f->step == SEGMENT) {
        uint32_t to = guest_word(f->head), bytes = guest_word(f->head + 4);
        uint32_t left = f->app_end - f->app - f->next;
        if (bytes > left)
            return fail(f, GUEST_DAMAGED);
        f->mapped |= (to >= GUEST_CONSTANTS && to < GUEST_CONSTANTS + 0x2000000) ||
                     (to >= GUEST_TEXT && to < GUEST_TEXT + 0x2000000);
        if (!f->strict)
            f->strict = guest_image_segment(&f->image, f->head);
        f->next += bytes;
        if (!--f->entries) {
            if (!f->app && !f->mapped) {
                if (f->next > GUEST_TABLE || f->size < GUEST_TABLE + GUEST_TABLE_BYTES)
                    return fail(f, GUEST_UNSUPPORTED);
                f->step = TABLE;
                f->next = GUEST_TABLE;
                return true;
            }
            if (!f->strict)
                f->strict = guest_image_end(&f->image);
            if (f->strict)
                return fail(f, f->strict);
            f->step = TAIL;
            f->next = f->image.size - GUEST_DIGEST;
            return true;
        }
    }
    if (f->app_end - f->app - f->next < GUEST_SEGMENT_HEAD)
        return fail(f, GUEST_DAMAGED);
    f->next += GUEST_SEGMENT_HEAD;
    return true;
}

/* Takes bytes of the image at f->app and returns how many. */
static uint32_t walk(guest_file_t *f, const uint8_t *p, uint32_t n)
{
    uint32_t at = f->at - f->app;
    if (f->step == DIGEST) {
        n = least(n, f->next - at);
        memcpy(f->digest + GUEST_DIGEST - (f->next - at), p, n);
        if (at + n == f->next) {
            uint8_t digest[GUEST_DIGEST];
            s3_sha256_end(&f->hash, digest);
            if (memcmp(digest, f->digest, sizeof digest))
                fail(f, GUEST_DAMAGED);
            f->step = BODY;
        }
        return n;
    }
    /* f->next is behind the header that comes next, or behind the checksum. */
    uint32_t size = f->step == BEGIN ? GUEST_HEAD : f->step == SEGMENT ? GUEST_SEGMENT_HEAD : 1;
    uint32_t start = f->next - size;
    if (at < start) { /* Data, or what fills up before the checksum. */
        n = least(n, start - at);
        uint32_t end = f->step == TAIL ? f->image.at : start;
        for (uint32_t i = 0; i < n && at + i < end; ++i)
            f->sum ^= p[i];
    } else {
        n = least(n, f->next - at);
        memcpy(f->head + (at - start), p, n);
    }
    s3_sha256_add(&f->hash, p, n);
    if (at + n < f->next)
        return n;
    if (f->step == TAIL) {
        if (f->head[0] != (f->sum ^ 0xef))
            fail(f, GUEST_DAMAGED);
        f->step = DIGEST;
        f->next += GUEST_DIGEST;
    } else {
        header(f);
    }
    return n;
}

/* --- The partition table --- */

static bool inside(uint32_t at, const guest_part_t *p)
{
    return at >= p->at && at - p->at < p->size;
}

/* The table is read. The application is the one that ESP-IDF starts with an
 * erased otadata, among those that the file has. */
static bool table_end(guest_file_t *f)
{
    if (!f->rank)
        return fail(f, GUEST_UNSUPPORTED);
    guest_part_t app = {.at = f->app, .size = f->app_end - f->app};
    for (unsigned i = 0; i < f->parts; ++i) {
        const guest_part_t *p = &f->part[i];
        if (inside(app.at, p) || inside(p->at, &app))
            return fail(f, GUEST_DAMAGED);
        for (unsigned k = 0; k < i; ++k)
            if (inside(f->part[k].at, p) || inside(p->at, &f->part[k]))
                return fail(f, GUEST_DAMAGED);
    }
    f->app_end = least(f->app_end, f->size);
    f->step = BEGIN;
    f->next = GUEST_HEAD;
    f->sum = 0;
    f->mapped = false;
    s3_sha256_begin(&f->hash);
    return true;
}

static bool table_entry(guest_file_t *f)
{
    const uint8_t *e = f->head;
    if (e[0] == 0xff && e[1] == 0xff)
        return table_end(f);
    if (e[0] == 0xeb && e[1] == 0xeb) {
        uint8_t md5[16];
        svc_md5_end(&f->md5, md5);
        return memcmp(md5, e + 16, sizeof md5) ? fail(f, GUEST_DAMAGED) : table_end(f);
    }
    if (e[0] != 0xaa || e[1] != 0x50)
        return fail(f, f->entries ? GUEST_DAMAGED : GUEST_UNSUPPORTED);
    if (!f->entries++)
        svc_md5_begin(&f->md5);
    svc_md5_add(&f->md5, e, GUEST_ENTRY);
    uint8_t type = e[2], subtype = e[3];
    uint32_t at = guest_word(e + 4), size = guest_word(e + 8), flags = guest_word(e + 28);
    if (at < GUEST_TABLE + GUEST_SECTOR || at % GUEST_SECTOR || !size || size > UINT32_MAX - at)
        return fail(f, GUEST_DAMAGED);
    if (flags & ENCRYPTED)
        return fail(f, GUEST_ENCRYPTED);
    if (type == APP) {
        /* factory, then the lowest ota, then test. */
        unsigned rank = subtype == FACTORY ? 100 : subtype >= OTA_0 && subtype < TEST ? 99u - (subtype - OTA_0) :
                        subtype == TEST ? 1 : 0;
        if (rank > f->rank && at < f->size) {
            f->rank = rank;
            f->app = at;
            f->app_end = at + size;
            memcpy(f->app_name, e + 12, sizeof f->app_name);
        }
        return true;
    }
    if (type != DATA || subtype == OTADATA || subtype == COREDUMP)
        return true;
    if (f->parts == GUEST_PARTS)
        return fail(f, GUEST_UNSUPPORTED);
    guest_part_t *p = &f->part[f->parts++];
    *p = (guest_part_t){.at = at, .size = size, .subtype = subtype, .flags = flags};
    memcpy(p->name, e + 12, sizeof p->name);
    return true;
}

static uint32_t table(guest_file_t *f, const uint8_t *p, uint32_t n)
{
    if (f->at < GUEST_TABLE)
        return least(n, GUEST_TABLE - f->at);
    unsigned have = (f->at - GUEST_TABLE) % GUEST_ENTRY;
    n = least(n, GUEST_ENTRY - have);
    memcpy(f->head + have, p, n);
    if (have + n == GUEST_ENTRY && table_entry(f) && f->step == TABLE &&
        f->at + n == GUEST_TABLE + GUEST_TABLE_BYTES)
        table_end(f);
    return n;
}

/* --- The rest --- */

/* Which bytes of a partition the file has, and whether they say anything. */
static void part(guest_part_t *p, const uint8_t *data, uint32_t n)
{
    p->sum = guest_crc(p->sum, data, n);
    for (uint32_t i = 0; i < n && !p->held; ++i)
        if (data[i] != 0xff)
            p->held = 1;
}

bool guest_file_feed(guest_file_t *f, const void *data, uint32_t n)
{
    const uint8_t *p = data;
    if (!f->error && n > f->size - f->at)
        fail(f, GUEST_DAMAGED);
    while (n && !f->error) {
        uint32_t take = n;
        if (f->step == TABLE) {
            take = table(f, p, n);
        } else if (f->at >= f->app && f->step != BODY) {
            take = walk(f, p, n);
        } else {
            /* Up to where something else begins. */
            guest_part_t *in = NULL;
            if (f->at < f->app)
                take = least(take, f->app - f->at);
            for (unsigned i = 0; i < f->parts; ++i) {
                guest_part_t *q = &f->part[i];
                if (inside(f->at, q)) {
                    in = q;
                    take = least(take, q->size - (f->at - q->at));
                } else if (q->at > f->at) {
                    take = least(take, q->at - f->at);
                }
            }
            if (in)
                part(in, p, take);
        }
        f->at += take;
        p += take;
        n -= take;
    }
    return !f->error;
}

guest_error_t guest_file_end(guest_file_t *f)
{
    if (f->error)
        return f->error;
    if (f->at != f->size || f->step != BODY)
        fail(f, GUEST_DAMAGED);
    for (unsigned i = 0; i < f->parts; ++i) {
        guest_part_t *p = &f->part[i];
        if (p->held)
            p->held = least(p->size, f->size - p->at);
    }
    if (f->error)
        return f->error;
    /* What an application needs that says nothing of it. */
    bool settings = false;
    for (unsigned i = 0; i < f->parts; ++i)
        settings |= f->part[i].subtype == NVS;
    if (!settings && f->parts < GUEST_PARTS)
        f->part[f->parts++] = (guest_part_t){.size = GUEST_SETTINGS, .subtype = NVS, .name = "nvs"};
    if (!f->app)
        f->part[f->parts++] = (guest_part_t){.size = GUEST_FILES_ALONE, .subtype = SPIFFS, .name = "spiffs"};
    return GUEST_OK;
}

/* --- The plan --- */

/* The bytes of a partition that may not shrink, or the least of one that may. */
static uint32_t fixed(const guest_part_t *p)
{
    uint32_t size = p->size > UINT32_MAX - GUEST_SECTOR ? p->size : sectors(p->size);
    if (p->held)
        return size;
    if (p->subtype == NVS)
        return size < GUEST_SETTINGS ? GUEST_SETTINGS : size;
    return files(p) ? least(size, GUEST_FILES) : size;
}

/* a + b, or the most when that is too much for flash anyway. */
static uint32_t sum(uint32_t a, uint32_t b)
{
    return b > UINT32_MAX - a ? UINT32_MAX : a + b;
}

uint32_t guest_least(const guest_file_t *f)
{
    uint32_t end = GUEST_AT + sectors(f->image.size);
    for (unsigned i = 0; i < f->parts; ++i)
        end = sum(end, fixed(&f->part[i]));
    return end;
}

uint32_t guest_most(const guest_file_t *f)
{
    uint32_t end = GUEST_AT + sectors(f->image.size);
    for (unsigned i = 0; i < f->parts; ++i) {
        const guest_part_t *p = &f->part[i];
        end = sum(end, files(p) && !p->held && p->size < GUEST_END ? sectors(p->size) : fixed(p));
    }
    return end;
}

guest_error_t guest_place(guest_file_t *f, uint32_t end)
{
    uint32_t need = guest_least(f);
    if (end > GUEST_END || end % GUEST_SECTOR || need > end)
        return GUEST_TOO_LARGE;
    uint32_t spare = end - need, at = GUEST_AT + sectors(f->image.size);
    unsigned open = 0;
    for (unsigned i = 0; i < f->parts; ++i)
        open += files(&f->part[i]) && !f->part[i].held;
    for (unsigned i = 0; i < f->parts; ++i) {
        guest_part_t *p = &f->part[i];
        p->to = at;
        p->bytes = fixed(p);
        if (files(p) && !p->held) {
            uint32_t more = (p->size < GUEST_END ? sectors(p->size) : GUEST_END) - p->bytes;
            more = least(more, spare / open-- & ~(uint32_t)(GUEST_SECTOR - 1));
            p->bytes += more;
            spare -= more;
        }
        at += p->bytes;
    }
    return GUEST_OK;
}

uint32_t guest_end(const guest_file_t *f)
{
    const guest_part_t *last = f->parts ? &f->part[f->parts - 1] : NULL;
    return last ? last->to + last->bytes : GUEST_AT + sectors(f->image.size);
}

static void put(uint8_t *e, uint8_t type, uint8_t subtype, uint32_t at, uint32_t size, const char name[16],
                uint32_t flags)
{
    uint32_t words[2] = {at, size};
    e[0] = 0xaa;
    e[1] = 0x50;
    e[2] = type;
    e[3] = subtype;
    memcpy(e + 4, words, sizeof words); /* Both sides are little endian. */
    memcpy(e + 12, name, 16);
    memcpy(e + 28, &flags, sizeof flags);
}

void guest_table(const guest_file_t *f, uint32_t at, uint8_t page[GUEST_FLASH_PAGE])
{
    static const char alone[16] = "app0";
    uint8_t rows[(GUEST_PARTS + 2) * GUEST_ENTRY], *e = rows;
    memset(rows, 0xff, sizeof rows);
    put(e, APP, FACTORY, GUEST_AT, sectors(f->image.size), f->app_name[0] ? f->app_name : alone, 0);
    for (unsigned i = 0; i < f->parts; ++i) {
        const guest_part_t *p = &f->part[i];
        put(e += GUEST_ENTRY, DATA, p->subtype, p->to, p->bytes, p->name, p->flags);
    }
    e += GUEST_ENTRY;
    svc_md5_t md5;
    svc_md5_begin(&md5);
    svc_md5_add(&md5, rows, (size_t)(e - rows));
    e[0] = e[1] = 0xeb;
    svc_md5_end(&md5, e + 16);
    memset(page, 0xff, GUEST_FLASH_PAGE);
    if (at < sizeof rows)
        memcpy(page, rows + at, least(sizeof rows - at, GUEST_FLASH_PAGE));
}
