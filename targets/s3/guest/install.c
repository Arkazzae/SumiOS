#include "install.h"
#include <string.h>

static bool blank(const ota_io_t *io, uint32_t sector)
{
    uint32_t back[GUEST_FLASH_PAGE / 4];
    for (uint32_t at = sector; at < sector + GUEST_SECTOR; at += sizeof back) {
        if (!io->read(at, back, sizeof back))
            return false;
        for (unsigned i = 0; i < sizeof back / 4; ++i)
            if (back[i] != UINT32_MAX)
                return false;
    }
    return true;
}

static bool erase(const ota_io_t *io, uint32_t sector)
{
    return blank(io, sector) || (io->erase(sector) && blank(io, sector));
}

static bool program(const ota_io_t *io, uint32_t at, const void *data, uint32_t n)
{
    /* From RAM: a constant lies in the flash that this writes. */
    uint32_t part[GUEST_FLASH_PAGE / 4];
    memcpy(part, data, n);
    return io->program(at, part, n) && io->read(at, part, n) && !memcmp(part, data, n);
}

/* --- The partition table --- */

static bool sum_of(const ota_io_t *io, uint32_t at, uint32_t *sum)
{
    uint32_t part[GUEST_FLASH_PAGE / 4];
    *sum = 0;
    for (uint32_t done = 0; done < GUEST_TABLE_BYTES; done += sizeof part) {
        if (!io->read(at + done, part, sizeof part))
            return false;
        *sum = guest_crc(*sum, part, sizeof part);
    }
    return true;
}

/* The record's sector may still hold the table from before a guest. */
static bool saved(const ota_io_t *io, uint32_t *sum)
{
    uint32_t noted;
    return sum_of(io, GUEST_SAVED, sum) && io->read(GUEST_SAVED_SUM, &noted, sizeof noted) && noted == *sum;
}

static bool copy(const ota_io_t *io, uint32_t from, uint32_t to)
{
    uint32_t part[GUEST_FLASH_PAGE / 4];
    for (uint32_t done = 0; done < GUEST_TABLE_BYTES; done += sizeof part)
        if (!io->read(from + done, part, sizeof part) || !program(io, to + done, part, sizeof part))
            return false;
    return true;
}

/* Puts the saved table back. Nothing of SumiOS reads it, but the tools do. */
static bool restore(const ota_io_t *io)
{
    uint32_t want, now;
    if (!saved(io, &want))
        return true; /* There is none. */
    if (!sum_of(io, GUEST_TABLE, &now))
        return false;
    return now == want || (erase(io, GUEST_TABLE) && copy(io, GUEST_SAVED, GUEST_TABLE));
}

/* --- The state --- */

guest_state_t guest_look(const ota_io_t *io, guest_record_t *r)
{
    uint32_t ended, table;
    if (!io->read(GUEST_RECORD, r, sizeof *r) || !io->read(GUEST_ENDED, &ended, sizeof ended))
        return GUEST_UNKNOWN;
    if (!guest_record_sound(r))
        return GUEST_NONE;
    if (ended != UINT32_MAX)
        return GUEST_GOING;
    if (!sum_of(io, GUEST_TABLE, &table))
        return GUEST_UNKNOWN;
    return table == r->table ? GUEST_HERE : GUEST_NONE;
}

/* The end of a removal. Each step may be done twice. */
static bool leave(const ota_io_t *io, const guest_record_t *r)
{
    /* A page of the library is free without its first word (catalog.h). What
     * is behind it is erased before it is used. */
    static const uint32_t nothing;
    for (unsigned i = 0; i < guest_pages(r); ++i)
        if (!program(io, GUEST_LIBRARY + i * GUEST_PAGE, &nothing, sizeof nothing))
            return false;
    return restore(io) && erase(io, GUEST_RECORD);
}

bool guest_remove(const ota_io_t *io)
{
    guest_record_t r;
    static const uint32_t ended;
    switch (guest_look(io, &r)) {
    case GUEST_UNKNOWN:
        return false;
    case GUEST_NONE:
        return guest_tidy(io);
    case GUEST_HERE:
        if (!program(io, GUEST_ENDED, &ended, sizeof ended))
            return false;
        break;
    case GUEST_GOING:
        break;
    }
    return leave(io, &r);
}

bool guest_tidy(const ota_io_t *io)
{
    guest_record_t r;
    uint32_t sum;
    switch (guest_look(io, &r)) {
    case GUEST_UNKNOWN:
        return false;
    case GUEST_HERE:
        return true;
    case GUEST_GOING:
        return leave(io, &r);
    case GUEST_NONE:
        break;
    }
    /* A whole record without its table: SumiOS was installed over it, with
     * a library that is not this guest's to clear. */
    if (guest_record_sound(&r))
        return erase(io, GUEST_RECORD);
    return !saved(io, &sum) || (restore(io) && erase(io, GUEST_RECORD));
}

/* --- Writing --- */

bool guest_install_begin(guest_install_t *in, const guest_file_t *file, const ota_io_t *io, const char *name)
{
    *in = (guest_install_t){.file = file, .io = io, .closed = true};
    s3_sha256_begin(&in->hash);
    size_t length = strlen(name);
    if (length >= sizeof in->name) {
        length = sizeof in->name - 1;
        while (length && ((unsigned char)name[length] & 0xc0) == 0x80)
            --length; /* Not inside a letter of UTF-8. */
    }
    memcpy(in->name, name, length);
    guest_record_t r;
    uint32_t sum;
    if (file->error || guest_end(file) > GUEST_END || guest_look(io, &r) != GUEST_NONE || !guest_tidy(io) ||
        !erase(io, GUEST_RECORD) ||
        /* The table that comes back first, then the end of system B. */
        !copy(io, GUEST_TABLE, GUEST_SAVED) || !sum_of(io, GUEST_SAVED, &sum) ||
        !program(io, GUEST_SAVED_SUM, &sum, sizeof sum) || !erase(io, OTA_META_B))
        return false;
    in->closed = false;
    return true;
}

/* n bytes for flash at `to`, in the order of their addresses from the start
 * of a sector on. `last` ends the run: a page is written when it is full. */
static bool put(guest_install_t *in, uint32_t to, const uint8_t *p, uint32_t n, bool last)
{
    while (n) {
        uint32_t used = to % GUEST_FLASH_PAGE, take = GUEST_FLASH_PAGE - used;
        if (take > n)
            take = n;
        memcpy(in->page + used, p, take);
        to += take;
        p += take;
        n -= take;
        if (to % GUEST_FLASH_PAGE && (n || !last))
            continue;
        uint32_t page = (to - 1) & ~(uint32_t)(GUEST_FLASH_PAGE - 1), end = to - page;
        memset(in->page + end, 0xff, GUEST_FLASH_PAGE - end);
        if ((page % GUEST_SECTOR == 0 && !erase(in->io, page)) ||
            !program(in->io, page, in->page, GUEST_FLASH_PAGE))
            return false;
    }
    return true;
}

bool guest_install_feed(guest_install_t *in, const void *data, uint32_t n)
{
    const guest_file_t *f = in->file;
    const uint8_t *p = data;
    if (in->closed || n > f->size - in->at)
        return in->closed = true, false;
    while (n) {
        /* What the file has here: the application, a partition or nothing. */
        uint32_t take = n, end = f->app + f->image.size, from = f->app, to = GUEST_AT, *sum = NULL;
        bool in_app = in->at >= f->app && in->at < end, found = in_app;
        for (unsigned i = 0; i < f->parts && !found; ++i) {
            const guest_part_t *q = &f->part[i];
            if (q->held && in->at >= q->at && in->at - q->at < q->held) {
                from = q->at;
                end = q->at + q->held;
                to = q->to;
                sum = &in->sum;
                found = true;
            }
        }
        if (found) {
            if (take > end - in->at)
                take = end - in->at;
            /* The digest that ends the image is not of itself. */
            uint32_t body = end - GUEST_DIGEST;
            if (in_app && in->at < body)
                s3_sha256_add(&in->hash, p, take < body - in->at ? take : body - in->at);
            if (sum && in->at == from)
                *sum = 0;
            if (sum)
                *sum = guest_crc(*sum, p, take);
            if (!put(in, to + (in->at - from), p, take, in->at + take == end))
                return in->closed = true, false;
            if (sum && in->at + take == end) {
                for (unsigned i = 0; i < f->parts; ++i)
                    if (f->part[i].held && f->part[i].at == from && f->part[i].sum != *sum)
                        return in->closed = true, false;
            }
        } else {
            if (in->at < f->app)
                take = take < f->app - in->at ? take : f->app - in->at;
            for (unsigned i = 0; i < f->parts; ++i)
                if (f->part[i].held && f->part[i].at > in->at && take > f->part[i].at - in->at)
                    take = f->part[i].at - in->at;
        }
        in->at += take;
        p += take;
        n -= take;
    }
    return true;
}

/* The sectors of a partition behind what the file has of it. */
static uint32_t behind(const guest_part_t *p)
{
    return p->to + ((p->held + GUEST_SECTOR - 1) & ~(uint32_t)(GUEST_SECTOR - 1));
}

uint32_t guest_install_left(const guest_install_t *in)
{
    uint32_t left = 0;
    for (unsigned i = in->blank; i < in->file->parts; ++i) {
        const guest_part_t *p = &in->file->part[i];
        left += (p->to + p->bytes - behind(p)) / GUEST_SECTOR;
    }
    return left - (in->sector ? (in->sector - behind(&in->file->part[in->blank])) / GUEST_SECTOR : 0);
}

int guest_install_erase(guest_install_t *in)
{
    if (in->closed || in->at != in->file->size)
        return -1;
    while (in->blank < in->file->parts) {
        const guest_part_t *p = &in->file->part[in->blank];
        if (!in->sector)
            in->sector = behind(p);
        if (in->sector < p->to + p->bytes) {
            if (!erase(in->io, in->sector))
                return in->closed = true, -1;
            in->sector += GUEST_SECTOR;
            return 1;
        }
        in->sector = 0;
        ++in->blank;
    }
    return 0;
}

bool guest_install_end(guest_install_t *in)
{
    if (in->closed || in->at != in->file->size || in->blank != in->file->parts)
        return false;
    in->closed = true;
    const guest_file_t *f = in->file;
    uint8_t digest[GUEST_DIGEST];
    s3_sha256_end(&in->hash, digest);
    if (memcmp(digest, f->digest, sizeof digest) || !erase(in->io, GUEST_TABLE))
        return false;
    guest_record_t r = {.at = GUEST_AT, .size = f->image.size, .end = guest_end(f)};
    for (uint32_t at = 0; at < GUEST_TABLE_BYTES; at += GUEST_FLASH_PAGE) {
        guest_table(f, at, in->page);
        r.table = guest_crc(r.table, in->page, GUEST_FLASH_PAGE);
        if (!program(in->io, GUEST_TABLE + at, in->page, GUEST_FLASH_PAGE))
            return false;
    }
    memcpy(r.digest, digest, sizeof digest);
    memcpy(r.name, in->name, sizeof r.name);
    guest_record_seal(&r);
    guest_state_t state = GUEST_NONE;
    guest_record_t back;
    if (program(in->io, GUEST_RECORD, &r, sizeof r))
        state = guest_look(in->io, &back);
    return state == GUEST_HERE;
}
