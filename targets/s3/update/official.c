/* The signed list of official packages: the grammar, the signature and
 * the two copies in flash. Release builds share the update keys. Dev
 * lists have a dedicated key. Nothing here allocates. */
#include "official.h"
#include "p256.h"
#ifdef S3_STORE_DEV
#include "dev_apps_key.h"
#endif
#include "../boot/loader/sha256.h"
#include <string.h>

/* ---- The grammar ---------------------------------------------------------- */

enum { TAG, SEQUENCE, KIND, ID, VERSION, SIZE, SHA, NUMBER_DIGITS = 10 };
static const char HEADER[] = "sumios-apps 1 ";

static bool fail(official_parse_t *p)
{
    p->failed = true;
    return false;
}

void official_begin(official_parse_t *p, void (*entry)(void *, const official_entry_t *),
                    void *context)
{
    memset(p, 0, sizeof *p);
    p->entry = entry;
    p->context = context;
}

static bool lower(char c)
{
    return c >= 'a' && c <= 'z';
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool allowed(unsigned field, char c)
{
    switch (field) {
    case KIND:
        return lower(c);
    case ID:
        return lower(c) || digit(c) || c == '-';
    case VERSION:
        return lower(c) || digit(c) || (c >= 'A' && c <= 'Z') || c == '.' || c == '-';
    case SHA:
        return digit(c) || (c >= 'a' && c <= 'f');
    default:
        return false;
    }
}

static unsigned longest(unsigned field)
{
    return field == KIND ? 6 : field == SHA ? 64 : field == ID ? OFFICIAL_ID - 1
                                                             : OFFICIAL_VERSION - 1;
}

/* A decimal number from 1 to 2^32 - 1 without a leading zero. */
static bool number(official_parse_t *p, char c)
{
    if (!digit(c) || (!p->length && c == '0') || p->length == NUMBER_DIGITS)
        return fail(p);
    p->number = p->number * 10 + (uint64_t)(c - '0');
    p->length++;
    return p->number <= UINT32_MAX || fail(p);
}

static bool key_add(official_parse_t *p, char c)
{
    if (p->key_n >= sizeof p->key)
        return fail(p);
    p->key[p->key_n++] = c;
    return true;
}

/* The end of the field before a space. */
static bool close_field(official_parse_t *p)
{
    official_entry_t *e = &p->e;
    if (!p->length)
        return fail(p);
    switch (p->field) {
    case KIND:
        if (p->length == 3 && !memcmp(p->key, "app", 3))
            e->kind = OFFICIAL_APP;
        else if (p->length == 6 && !memcmp(p->key, "portal", 6))
            e->kind = OFFICIAL_PORTAL;
        else
            return fail(p);
        break;
    case ID:
        e->id[p->length] = 0;
        break;
    case VERSION: {
        e->version[p->length] = 0;
        /* Entries rise strictly by kind, id and version, byte by byte.
         * A space sorts below every byte of a field. */
        unsigned n = p->key_n < p->previous_n ? p->key_n : p->previous_n;
        int order = memcmp(p->key, p->previous, n);
        if (p->previous_n && (order < 0 || (!order && p->key_n <= p->previous_n)))
            return fail(p);
        memcpy(p->previous, p->key, p->key_n);
        p->previous_n = p->key_n;
        break;
    }
    case SIZE:
        e->size = (uint32_t)p->number;
        break;
    default:
        return fail(p);
    }
    if (p->field != VERSION && p->field != SIZE && !key_add(p, ' '))
        return false;
    p->field++;
    p->length = 0;
    p->number = 0;
    return true;
}

static uint8_t hex(char c)
{
    return (uint8_t)(digit(c) ? c - '0' : c - 'a' + 10);
}

static bool byte(official_parse_t *p, char c)
{
    if (++p->at > OFFICIAL_MAX)
        return fail(p);
    switch (p->field) {
    case TAG:
        if (c != HEADER[p->length])
            return fail(p);
        if (++p->length == sizeof HEADER - 1) {
            p->field = SEQUENCE;
            p->length = 0;
        }
        return true;
    case SEQUENCE:
        if (c != '\n')
            return number(p, c);
        if (!p->length)
            return fail(p);
        p->sequence = (uint32_t)p->number;
        break;
    case SIZE:
        return c == ' ' ? close_field(p) : number(p, c);
    case SHA:
        if (c == '\n' && p->length == 64) {
            if (p->entry)
                p->entry(p->context, &p->e);
            break;
        }
        if (!allowed(SHA, c) || p->length == 64)
            return fail(p);
        p->e.sha256[p->length / 2] = (uint8_t)(p->e.sha256[p->length / 2] << 4 | hex(c));
        p->length++;
        return true;
    default:
        if (c == ' ')
            return close_field(p);
        if (!allowed(p->field, c) || p->length == longest(p->field))
            return fail(p);
        if (p->field == ID)
            p->e.id[p->length] = c;
        else if (p->field == VERSION)
            p->e.version[p->length] = c;
        p->length++;
        return key_add(p, c);
    }
    /* A line ended. The next one is an entry. */
    p->field = KIND;
    p->length = 0;
    p->number = 0;
    p->key_n = 0;
    memset(&p->e, 0, sizeof p->e);
    return true;
}

bool official_feed(official_parse_t *p, const void *bytes, size_t n)
{
    const char *c = bytes;
    for (size_t i = 0; i < n && !p->failed; ++i)
        byte(p, c[i]);
    return !p->failed;
}

bool official_end(official_parse_t *p)
{
    return !p->failed && p->field == KIND && !p->length;
}

/* ---- The signature -------------------------------------------------------- */

static bool signed_by_key(const uint8_t digest[32], const uint8_t *signature)
{
#ifdef S3_STORE_DEV
    /* Dev signatures authorize app lists only. The OTA verifier never uses this key. */
    return signature[0] == 1 && signature[1] == 0 &&
           s3_verify_p256(DEV_KEYS[0], digest, signature + 2);
#else
    return signature[0] == 1 && s3_signed(signature[1], digest, signature + 2);
#endif
}

/* ---- The copies in flash -------------------------------------------------- */

enum { PAGE = 256, SECTOR = 4096, COMMITTED = 0x31505041 /* APP1 */, FORMAT = 1 };
static const char MAGIC[] = "SUMIAPPS";

typedef struct {
    char magic[8];
    uint32_t format, sequence, size;
    uint8_t signature[OFFICIAL_SIGNATURE];
    uint8_t zero[2];
} copy_t;
_Static_assert(sizeof(copy_t) == 88 && sizeof(copy_t) <= PAGE, "official list header");

/* The copy the device goes by: its place, number and the SHA-256 of its
 * list, from a check of its signature. `address` 0 is none. */
static struct {
    uint32_t address, sequence, size;
    uint8_t digest[32];
    bool loaded;
} trusted;

static uint32_t copy_address(unsigned i)
{
    return OFFICIAL_AREA + i * OFFICIAL_COPY;
}

/* What reading a copy found. A read that failed says nothing about it. */
typedef enum { UNREADABLE, INVALID, VALID } found_t;

/* Reads a copy's list through `p` and gives its SHA-256. */
static found_t read_list(uint32_t address, uint32_t size, official_parse_t *p, uint8_t digest[32])
{
    _Alignas(4) uint8_t page[PAGE];
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    for (uint32_t at = 0; at < size; at += PAGE) {
        unsigned n = size - at < PAGE ? size - at : PAGE;
        if (!s3_official_io.read(address + OFFICIAL_LIST + at, page, (n + 3) & ~3u))
            return UNREADABLE;
        s3_sha256_add(&hash, page, n);
        if (!official_feed(p, page, n))
            return INVALID;
    }
    s3_sha256_end(&hash, digest);
    return official_end(p) ? VALID : INVALID;
}

/* A committed copy whose list parses and whose signature holds. */
static found_t check_copy(uint32_t address, uint32_t *sequence, uint32_t *size, uint8_t digest[32])
{
    _Alignas(4) union {
        copy_t copy;
        uint32_t commit;
    } u;
    if (!s3_official_io.read(address + OFFICIAL_COMMIT, &u.commit, 4))
        return UNREADABLE;
    if (u.commit != COMMITTED)
        return INVALID;
    if (!s3_official_io.read(address, &u.copy, sizeof u.copy))
        return UNREADABLE;
    const copy_t *c = &u.copy;
    if (memcmp(c->magic, MAGIC, sizeof c->magic) || c->format != FORMAT || !c->size ||
        c->size > OFFICIAL_MAX || c->zero[0] || c->zero[1])
        return INVALID;
    official_parse_t p;
    official_begin(&p, NULL, NULL);
    found_t found = read_list(address, c->size, &p, digest);
    if (found != VALID)
        return found;
    if (p.sequence != c->sequence || !signed_by_key(digest, c->signature))
        return INVALID;
    *sequence = c->sequence;
    *size = c->size;
    return VALID;
}

/* Finds the newest valid copy once after a start. False when the flash
 * could not be read: then nothing is known, not even that there is no list. */
static bool load(void)
{
    if (trusted.loaded)
        return true;
    trusted.address = 0;
    trusted.sequence = 0;
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t sequence = 0, size = 0;
        uint8_t digest[32] = {0};
        found_t found = check_copy(copy_address(i), &sequence, &size, digest);
        if (found == UNREADABLE) {
            trusted.address = 0;
            return false;
        }
        if (found == VALID && (!trusted.address || sequence > trusted.sequence)) {
            trusted.address = copy_address(i);
            trusted.sequence = sequence;
            trusted.size = size;
            memcpy(trusted.digest, digest, sizeof digest);
        }
    }
    trusted.loaded = true;
    return true;
}

void s3_official_forget(void)
{
    trusted.loaded = false;
}

uint32_t s3_official_sequence(void)
{
    return load() && trusted.address ? trusted.sequence : 0;
}

bool s3_official_each(void (*entry)(void *context, const official_entry_t *entry), void *context)
{
    if (!load() || !trusted.address)
        return false;
    official_parse_t p;
    official_begin(&p, entry, context);
    uint8_t digest[32] = {0};
    /* The list is read again in full, so a byte changed since the start
     * fails here instead of naming another package. */
    return read_list(trusted.address, trusted.size, &p, digest) == VALID &&
           !memcmp(digest, trusted.digest, sizeof digest);
}

typedef struct {
    const uint8_t *sha256;
    uint32_t size;
    char *id;
    bool found;
} lookup_t;

static void match(void *context, const official_entry_t *e)
{
    lookup_t *l = context;
    if (!l->found && e->kind == OFFICIAL_APP && e->size == l->size &&
        !memcmp(e->sha256, l->sha256, 32)) {
        memcpy(l->id, e->id, OFFICIAL_ID);
        l->found = true;
    }
}

bool s3_official(const uint8_t sha256[32], uint32_t size, char id[OFFICIAL_ID])
{
    char found[OFFICIAL_ID] = {0};
    lookup_t l = {sha256, size, found, false};
    if (!s3_official_each(match, &l) || !l.found)
        return false;
    memcpy(id, found, OFFICIAL_ID);
    return true;
}

typedef struct {
    const char *id;
    uint32_t size;
    bool found;
} named_t;

static void official_named_entry(void *context, const official_entry_t *e)
{
    named_t *n = context;
    n->found |= e->kind == OFFICIAL_APP && !strcmp(e->id, n->id) && (!n->size || e->size == n->size);
}

bool s3_official_named(const char *id, uint32_t size)
{
    named_t n = {id, size, false};
    return id && s3_official_each(official_named_entry, &n) && n.found;
}

static bool program_checked(uint32_t at, const void *bytes, unsigned n)
{
    _Alignas(4) uint8_t back[PAGE];
    return s3_official_io.program(at, bytes, n) && s3_official_io.read(at, back, n) &&
           !memcmp(back, bytes, n);
}

/* Erases the other copy, writes the list and its header, reads them
 * back, and only then programs the commit word. A cut before that word
 * leaves the stored list; after it, the new one. */
static bool store(uint32_t address, const uint8_t *list, uint32_t n, const uint8_t *signature,
                  uint32_t sequence, const uint8_t expected[32])
{
    _Alignas(4) uint8_t page[PAGE];
    for (uint32_t at = 0; at < OFFICIAL_COPY; at += SECTOR)
        if (!s3_official_io.erase(address + at))
            return false;
    for (uint32_t at = 0; at < n; at += PAGE) {
        unsigned size = n - at < PAGE ? n - at : PAGE, padded = (size + 3) & ~3u;
        memset(page, 0xff, padded);
        memcpy(page, list + at, size);
        if (!program_checked(address + OFFICIAL_LIST + at, page, padded))
            return false;
    }
    copy_t c = {.format = FORMAT, .sequence = sequence, .size = n};
    memcpy(c.magic, MAGIC, sizeof c.magic);
    memcpy(c.signature, signature, OFFICIAL_SIGNATURE);
    if (!program_checked(address, &c, sizeof c))
        return false;
    /* The whole list once more, as a start would read it. */
    official_parse_t p;
    official_begin(&p, NULL, NULL);
    uint8_t digest[32] = {0};
    if (read_list(address, n, &p, digest) != VALID || memcmp(digest, expected, sizeof digest))
        return false;
    uint32_t commit = COMMITTED;
    return program_checked(address + OFFICIAL_COMMIT, &commit, sizeof commit);
}

official_result_t s3_official_offer(const uint8_t *list, size_t n, const uint8_t *signature,
                                    size_t size)
{
    if (!list || !signature || size != OFFICIAL_SIGNATURE || !n)
        return OFFICIAL_UNSIGNED;
    if (n > OFFICIAL_MAX)
        return OFFICIAL_MALFORMED;
    uint8_t digest[32] = {0};
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, list, n);
    s3_sha256_end(&hash, digest);
    if (!signed_by_key(digest, signature))
        return OFFICIAL_UNSIGNED;
    official_parse_t p;
    official_begin(&p, NULL, NULL);
    if (!official_feed(&p, list, n) || !official_end(&p))
        return OFFICIAL_MALFORMED;
    if (!load())
        return OFFICIAL_FLASH;
    if (trusted.address) {
        if (p.sequence < trusted.sequence)
            return OFFICIAL_OLDER;
        if (p.sequence == trusted.sequence)
            return n == trusted.size && !memcmp(digest, trusted.digest, sizeof digest) ?
                       OFFICIAL_SAME : OFFICIAL_CONFLICT;
    }
    uint32_t address = trusted.address == copy_address(0) ? copy_address(1) : copy_address(0);
    /* Whatever happens next, the flash is read again before it is trusted. */
    trusted.loaded = false;
    if (!store(address, list, (uint32_t)n, signature, p.sequence, digest))
        return OFFICIAL_FLASH;
    trusted.address = address;
    trusted.sequence = p.sequence;
    trusted.size = (uint32_t)n;
    memcpy(trusted.digest, digest, sizeof digest);
    trusted.loaded = true;
    return OFFICIAL_OK;
}

#ifdef S3_BOOT_APPS
#include "../card/files.h"

static bool card_file(const char *path, uint8_t *out, uint32_t capacity, uint32_t *size)
{
    bool ok = s3_stream_open(path, size) && *size && *size <= capacity &&
              s3_stream_read(0, out, *size);
    s3_stream_close();
    return ok;
}

official_result_t s3_official_card(void *work, size_t capacity)
{
    uint8_t *bytes = work;
    uint32_t n = 0, size = 0;
    if (!bytes || capacity < OFFICIAL_CARD_WORK)
        return OFFICIAL_MISSING;
    uint8_t *signature = bytes + OFFICIAL_MAX;
    if (!card_file(OFFICIAL_CARD_SIGNATURE, signature, OFFICIAL_CARD_WORK - OFFICIAL_MAX, &size) ||
        !card_file(OFFICIAL_CARD_LIST, bytes, OFFICIAL_MAX, &n))
        return OFFICIAL_MISSING;
    return s3_official_offer(bytes, n, signature, size);
}
#endif
