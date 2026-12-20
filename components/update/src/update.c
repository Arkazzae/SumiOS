#include "update/update.h"

#include <string.h>

#include "update/json.h"

/* The update file: this, the format, three bytes of zero and three lengths, little-endian. */
static const char MAGIC[] = "SUMIOSUP";

/* The start of an image of the system: its first byte, and its own description at 0x20 with the
 * version 16 bytes into it. */
enum { IMAGE_MAGIC = 0xe9, APP_AT = 0x20, APP_VERSION = 0x30 };
static const uint8_t APP_MAGIC[4] = {0x32, 0x54, 0xcd, 0xab};

/* The keys of system.json this system reads, in the order of `seen`. Notes and the time it expires
 * may be left out. */
enum { FORMAT, VERSION, BOARD, API_MIN, API_MAX, SIZE, SHA256, URL, NOTES, EXPIRES, FIELDS };
static const char FIELD[FIELDS][8] = {"format", "version", "board", "api_min", "api_max",
                                      "size",   "sha256",  "url",   "notes",   "expires"};
#define REQUIRED ((1u << NOTES) - 1)

typedef struct {
    update_description_t *d;
    uint32_t seen, format;
} reading_t;

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* One to five digits. */
static const char *digits(const char *p)
{
    const char *start = p;
    while (*p >= '0' && *p <= '9' && p - start < 6)
        p++;
    return p > start && p - start <= 5 ? p : NULL;
}

bool update_version(const char *p)
{
    static const char *const stages[] = {"alpha.", "beta.", "rc."};
    for (int i = 0; i < 3; i++)
        if (!(p = digits(p)) || (i < 2 && *p++ != '.'))
            return false;
    if (!*p)
        return true;
    if (*p++ != '-')
        return false;
    for (int i = 0; i < 3; i++) {
        size_t n = strlen(stages[i]);
        if (!strncmp(p, stages[i], n)) {
            p = digits(p + n);
            return p && !*p;
        }
    }
    return false;
}

static bool hex(const char *text, size_t size, uint8_t *out, size_t bytes)
{
    if (size != bytes * 2)
        return false;
    for (size_t i = 0; i < size; i++) {
        char c = text[i];
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0)
            return false;
        out[i / 2] = (uint8_t)(i % 2 ? out[i / 2] << 4 | v : v);
    }
    return true;
}

static bool printable(const char *text, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if ((uint8_t)text[i] < 0x20 || text[i] == 0x7f)
            return false;
    return true;
}

static bool copy(char *to, size_t room, const char *text, size_t size)
{
    if (!size || size >= room || !printable(text, size))
        return false;
    memcpy(to, text, size + 1);
    return true;
}

static bool field(reading_t *r, int f, json_kind_t kind, const char *text, size_t size)
{
    update_description_t *d = r->d;
    bool number = kind == JSON_NUMBER, string = kind == JSON_STRING;
    switch (f) {
    case FORMAT:
        /* A format this system does not know says nothing more that it could trust. */
        return number && json_whole(text, 255, &r->format) && r->format == UPDATE_FORMAT;
    case VERSION:
        return string && update_version(text) && copy(d->version, sizeof d->version, text, size);
    case BOARD:
        return string && copy(d->board, sizeof d->board, text, size);
    case API_MIN:
        return number && json_whole(text, 65535, &d->api_min);
    case API_MAX:
        return number && json_whole(text, 65535, &d->api_max);
    case SIZE:
        return number && json_whole(text, UINT32_MAX, &d->size);
    case SHA256:
        return string && hex(text, size, d->sha256, sizeof d->sha256);
    case EXPIRES:
        return number && json_whole(text, UINT32_MAX, &d->expires);
    case URL:
        return string && size > 8 && !strncmp(text, "https://", 8) && !memchr(text, ' ', size) &&
               copy(d->url, sizeof d->url, text, size);
    default:
        return kind == JSON_ARRAY;
    }
}

static bool event(void *context, const json_t *j, json_kind_t kind, const char *text, size_t size)
{
    reading_t *r = context;
    if (kind == JSON_CLOSE)
        return true;
    if (j->depth == 0)
        return kind == JSON_OBJECT;
    int f = 0;
    while (f < FIELDS && strcmp(json_key(j), FIELD[f]))
        f++;
    if (j->depth == 1) {
        if (f == FIELDS)
            return true;
        if (r->seen >> f & 1)
            return false;
        r->seen |= 1u << f;
        return field(r, f, kind, text, size);
    }
    if (strcmp(j->key[1], FIELD[NOTES]))
        return true; /* Inside a key this system does not read. */
    update_description_t *d = r->d;
    return kind == JSON_STRING && d->notes < UPDATE_NOTES &&
           copy(d->note[d->notes++], sizeof d->note[0], text, size);
}

update_error_t update_header(const uint8_t head[UPDATE_HEADER], uint32_t *text, uint32_t *signature,
                             uint32_t *image)
{
    static const uint8_t zero[3];
    if (memcmp(head, MAGIC, 8) || head[8] != UPDATE_FORMAT || memcmp(head + 9, zero, 3))
        return UPDATE_UNKNOWN_FORMAT;
    *text = le32(head + 12);
    *signature = le32(head + 16);
    *image = le32(head + 20);
    return UPDATE_OK;
}

update_error_t update_trust(const update_io_t *io, const char *board, const void *text, size_t size,
                            const uint8_t *signature, size_t signature_size,
                            update_description_t *out)
{
    if (!io->keys)
        return UPDATE_NO_KEYS;
    if (signature_size != UPDATE_SIGNATURE || signature[0] != UPDATE_FORMAT)
        return UPDATE_UNKNOWN_FORMAT;
    int key = signature[1];
    if (key >= UPDATE_KEYS || !(io->keys >> key & 1))
        return UPDATE_UNKNOWN_KEY;
    if (size > UPDATE_TEXT_MAX)
        return UPDATE_BAD_DESCRIPTION;
    uint8_t digest[32];
    io->hash_start(io->context);
    io->hash_add(io->context, text, size);
    io->hash_end(io->context, digest);
    if (!io->verify(io->context, key, digest, signature + 2))
        return UPDATE_BAD_SIGNATURE;

    *out = (update_description_t){0};
    reading_t r = {out, 0, 0};
    json_t j;
    json_start(&j, event, &r);
    bool read = json_feed(&j, text, size) && json_end(&j);
    if (r.format && r.format != UPDATE_FORMAT)
        return UPDATE_UNKNOWN_FORMAT;
    if (!read || (r.seen & REQUIRED) != REQUIRED || out->api_min > out->api_max ||
        out->size < UPDATE_HEAD)
        return UPDATE_BAD_DESCRIPTION;
    if (strcmp(out->board, board))
        return UPDATE_WRONG_BOARD;
    if (out->size > io->slot)
        return UPDATE_TOO_LARGE;
    return UPDATE_OK;
}

update_offer_t update_offer(const update_description_t *d, int order, bool card, bool test,
                            const char *failed)
{
    bool tried = !strcmp(d->version, failed);
    if (order <= 0 || (!card && strchr(d->version, '-') && !test))
        return UPDATE_NONE;
    return tried ? UPDATE_FAILED : UPDATE_NEWER;
}

update_error_t update_fresh(const update_description_t *d, uint32_t built, uint32_t now)
{
    if (d->expires < built || (now && d->expires < now))
        return UPDATE_EXPIRED;
    return now ? UPDATE_OK : UPDATE_NO_TIME;
}

uint32_t update_now(int64_t clock, int64_t synced, uint32_t built)
{
    if (synced <= 0 || clock < synced || clock < (int64_t)built)
        return 0;
    return clock > UINT32_MAX ? UINT32_MAX : (uint32_t)clock;
}

void update_write_start(update_writer_t *w, const update_io_t *io, const update_description_t *d)
{
    *w = (update_writer_t){.io = io, .d = d};
}

/* The image starts like one of this system, and holds the version it is described as. */
bool update_image_header(const uint8_t head[UPDATE_HEAD], const update_description_t *description)
{
    char version[UPDATE_VERSION_MAX + 2] = {0};
    memcpy(version, head + APP_VERSION, UPDATE_HEAD - APP_VERSION);
    return head[0] == IMAGE_MAGIC && !memcmp(head + APP_AT, APP_MAGIC, sizeof APP_MAGIC) &&
           !strcmp(version, description->version);
}

update_error_t update_write(update_writer_t *w, const void *data, size_t size)
{
    const update_io_t *io = w->io;
    const uint8_t *p = data;
    if (size > w->d->size - w->at)
        return UPDATE_DAMAGED;
    while (size) {
        uint32_t at = w->at, room = UPDATE_SECTOR - at % UPDATE_SECTOR;
        uint32_t n = size < room ? (uint32_t)size : room;
        if (at < sizeof w->head) {
            uint32_t k = n < sizeof w->head - at ? n : (uint32_t)sizeof w->head - at;
            memcpy(w->head + at, p, k);
            if (at + k == sizeof w->head && !update_image_header(w->head, w->d))
                return UPDATE_DAMAGED;
        }
        if (at % UPDATE_SECTOR == 0 && !io->erase(io->context, at, UPDATE_SECTOR))
            return UPDATE_FLASH;
        if (!io->write(io->context, at, p, n))
            return UPDATE_FLASH;
        w->at += n;
        p += n;
        size -= n;
    }
    return UPDATE_OK;
}

update_error_t update_check(update_writer_t *w, void *buffer, size_t size,
                            bool (*go_on)(void *context, uint32_t checked), void *context)
{
    const update_io_t *io = w->io;
    uint32_t total = w->d->size;
    uint8_t digest[32];
    if (w->at != total)
        return UPDATE_CUT;
    if (!buffer || !size)
        return UPDATE_FLASH;
    update_error_t e = UPDATE_OK;
    io->hash_start(io->context);
    for (uint32_t at = 0; at < total && !e;) {
        size_t n = total - at < size ? total - at : size;
        if (!go_on(context, at))
            e = UPDATE_STOPPED;
        else if (!io->read(io->context, at, buffer, n))
            e = UPDATE_FLASH;
        else
            io->hash_add(io->context, buffer, n);
        at += (uint32_t)n;
    }
    io->hash_end(io->context, digest);
    if (!e && memcmp(digest, w->d->sha256, sizeof digest))
        e = UPDATE_DAMAGED;
    return e;
}

void update_file_start(update_file_t *f, const update_io_t *io, const char *board, bool install)
{
    *f = (update_file_t){.io = io, .board = board, .install = install};
}

static size_t failed(update_file_t *f, update_error_t e, size_t used)
{
    f->stage = UPDATE_FILE_FAILED;
    f->error = e;
    return used;
}

/* The part being read is whole. */
static update_error_t next(update_file_t *f)
{
    f->got = 0;
    switch (f->stage++) {
    case UPDATE_FILE_HEADER: {
        update_error_t e = update_header(f->header, &f->sizes[0], &f->sizes[1], &f->sizes[2]);
        if (e)
            return e;
        if (f->sizes[1] != UPDATE_SIGNATURE)
            return UPDATE_UNKNOWN_FORMAT;
        return f->sizes[0] > UPDATE_TEXT_MAX ? UPDATE_BAD_DESCRIPTION : UPDATE_OK;
    }
    case UPDATE_FILE_SIGNATURE: {
        update_error_t e = update_trust(f->io, f->board, f->text, f->sizes[0], f->signature,
                                        UPDATE_SIGNATURE, &f->d);
        if (e)
            return e;
        update_write_start(&f->w, f->io, &f->d);
        return f->sizes[2] == f->d.size ? UPDATE_OK : UPDATE_DAMAGED;
    }
    default:
        return UPDATE_OK;
    }
}

size_t update_file_feed(update_file_t *f, const void *data, size_t size)
{
    const uint8_t *p = data;
    size_t used = 0;
    while (f->stage < UPDATE_FILE_IMAGE) {
        uint8_t *to = f->stage == UPDATE_FILE_HEADER ? f->header
                      : f->stage == UPDATE_FILE_TEXT ? (uint8_t *)f->text
                                                     : f->signature;
        uint32_t want = f->stage == UPDATE_FILE_HEADER ? UPDATE_HEADER : f->sizes[f->stage - 1];
        size_t n = want - f->got < size - used ? want - f->got : size - used;
        memcpy(to + f->got, p + used, n);
        f->got += (uint32_t)n;
        used += n;
        if (f->got < want)
            return used;
        update_error_t e = next(f);
        if (e)
            return failed(f, e, used);
    }
    if (f->stage != UPDATE_FILE_IMAGE || !f->install || used == size)
        return used;
    update_error_t e = update_write(&f->w, p + used, size - used);
    return e ? failed(f, e, used) : size;
}

update_error_t update_file_check(update_file_t *f, void *buffer, size_t size,
                                 bool (*go_on)(void *context, uint32_t checked), void *context)
{
    if (f->stage == UPDATE_FILE_FAILED)
        return f->error;
    if (f->stage != UPDATE_FILE_IMAGE)
        return UPDATE_CUT;
    return update_check(&f->w, buffer, size, go_on, context);
}
