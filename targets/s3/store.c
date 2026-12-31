#include "store.h"
#include "flash.h"
#include <string.h>

/* A single packed copy in RAM for all tools. The wire format is little
 * endian and contains no pointers, unused record capacity or tail padding. */
typedef struct {
    uint32_t magic, generation, size, crc;
} header_t;
enum {
    BANK = 3 * S3_SECTOR,
    PREFIX = sizeof(header_t) + 2 * S3_KEYS,
    FIXED = S3_NOTE_MAX + 4 + (S3_KEYS - S3_QR_FIRST) * S3_QR_MAX,
#if defined(S3_BOOT_APPS) || defined(S3_FLASH_STORE)
    CAPACITY = BANK - PREFIX,
#else
    CAPACITY = FIXED + 34 + S3_DISPLAY_BYTES, /* Desktop preferences in the temporary RAM build. */
#endif
};
typedef struct {
    header_t header;
    uint16_t lengths[S3_KEYS];
    uint8_t bytes[CAPACITY];
} image_t;
_Static_assert(offsetof(image_t, bytes) == PREFIX && PREFIX == 54, "native snapshot layout");

static image_t image;
static unsigned used;
static enum s3_storage mode;

enum s3_storage s3_storage(void)
{
    return mode;
}

/* Where a value of an app has a key of its own from the first volumes. */
static unsigned numbered(const char *id, const char *name)
{
    return id && name && !strcmp(id, "qr") ? s3_qr_key(name) : S3_KEYS;
}

unsigned s3_qr_key(const char *name)
{
    if (!strncmp(name, "place", 6))
        return S3_QR_PLACE;
    if (name[0] == 'c' && name[1] >= 'a' && name[1] <= 'p' && !name[2])
        return S3_QR_FIRST + name[1] - 'a';
    return S3_KEYS;
}

static unsigned limit(unsigned key)
{
    return key == S3_NOTE ? S3_NOTE_MAX : key == S3_DURATION ? 4 : S3_QR_MAX;
}

static unsigned start(unsigned key)
{
    unsigned n = 0;
    for (unsigned i = 0; i < key; ++i)
        n += image.lengths[i];
    return n;
}

size_t s3_load(unsigned key, void *data, size_t capacity)
{
    if (key >= S3_KEYS)
        return 0;
    unsigned n = image.lengths[key];
    if (data && capacity && n)
        memcpy(data, image.bytes + start(key), n < capacity ? n : capacity);
    return n;
}

static void replace(unsigned at, unsigned old, unsigned size)
{
    uint8_t *p = image.bytes + at;
    if (old != size)
        memmove(p + size, p + old, used - at - old);
    used = used - old + size;
    if (old > size)
        memset(image.bytes + used, 0, old - size);
    if (mode == S3_FLASH)
        mode = S3_PENDING;
}

static unsigned reserve(void);

bool s3_save(unsigned key, const void *data, size_t size)
{
    if (key >= S3_KEYS || size > limit(key) || (size && !data))
        return false;
    unsigned at = start(key), old = image.lengths[key];
    if (old == size && (!size || !memcmp(image.bytes + at, data, size)))
        return true;
    if (size > old && used - old + size + (key < S3_QR_FIRST ? 0 : reserve()) > CAPACITY)
        return false;
    replace(at, old, size);
    if (size)
        memcpy(image.bytes + at, data, size);
    image.lengths[key] = size;
    return true;
}

/* The optional SKV2 tail is ordered by the two zero-padded names. The
 * length is little endian, including on an odd address after a short value. */
enum { NAME = 16, KEY = NAME * 2, VALUE = KEY + 2, MAX_VALUE = 1024 };

static bool key_of(uint8_t key[KEY], const char *id, const char *name)
{
    if (!id || !name)
        return false;
    size_t i = strnlen(id, NAME), n = strnlen(name, NAME);
    if (!i || !n || i == NAME || n == NAME)
        return false;
    memset(key, 0, KEY);
    memcpy(key, id, i);
    memcpy(key + NAME, name, n);
    return true;
}

static unsigned length(const uint8_t *entry)
{
    return entry[KEY] | entry[KEY + 1] << 8;
}

static unsigned locate(const uint8_t key[KEY], unsigned *size)
{
    unsigned at = start(S3_KEYS);
    *size = 0;
    while (at < used) {
        const uint8_t *p = image.bytes + at;
        int order = memcmp(p, key, KEY);
        if (order >= 0) {
            if (!order)
                *size = length(p);
            break;
        }
        at += VALUE + length(p);
    }
    return at;
}

size_t s3_app_load(const char *id, const char *name, void *data, size_t capacity)
{
    uint8_t key[KEY];
    if (numbered(id, name) < S3_KEYS)
        return s3_load(numbered(id, name), data, capacity);
    if (!key_of(key, id, name))
        return 0;
    unsigned n, at = locate(key, &n);
    if (data && capacity && n)
        memcpy(data, image.bytes + at + VALUE, n < capacity ? n : capacity);
    return n;
}

/* Even a full app store must leave the desktop editable. */
static unsigned reserve(void)
{
    size_t display = s3_app_load(S3_SYSTEM_ID, S3_DISPLAY_KEY, NULL, 0);
    unsigned room = S3_NOTE_MAX + 4 - image.lengths[S3_NOTE] - image.lengths[S3_DURATION];
    if (display < S3_DISPLAY_BYTES)
        room += S3_DISPLAY_BYTES - display + (display ? 0 : VALUE);
#if defined(S3_BOOT_APPS) || defined(S3_FLASH_STORE)
    size_t home = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, NULL, 0);
    if (home < S3_HOME_BYTES)
        room += S3_HOME_BYTES - home + (home ? 0 : VALUE);
#endif
    return room;
}

size_t s3_store_free(void)
{
    unsigned taken = used + reserve();
    return taken < CAPACITY ? CAPACITY - taken : 0;
}

bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    uint8_t key[KEY];
    if (numbered(id, name) < S3_KEYS)
        return s3_save(numbered(id, name), data, size);
    if (!key_of(key, id, name) || size > MAX_VALUE || (size && !data))
        return false;
    unsigned old, at = locate(key, &old);
    uint8_t *p = image.bytes + at;
    if (old == size && (!size || !memcmp(p + VALUE, data, size)))
        return true;
    unsigned before = old ? VALUE + old : 0, after = size ? VALUE + size : 0;
    bool system = !strncmp(id, S3_SYSTEM_ID, NAME) && !strncmp(name, S3_DISPLAY_KEY, NAME);
#if defined(S3_BOOT_APPS) || defined(S3_FLASH_STORE)
    system |= !strncmp(id, S3_SYSTEM_ID, NAME) && !strncmp(name, S3_HOME_KEY, NAME);
#endif
    if (after > before && used - before + after + (system ? 0 : reserve()) > CAPACITY)
        return false;
    replace(at, before, after);
    if (size) {
        memcpy(p, key, KEY);
        p[KEY] = size;
        p[KEY + 1] = size >> 8;
        memcpy(p + VALUE, data, size);
    }
    return true;
}

#ifdef S3_FLASH_STORE

/* Sector zero identifies the volume. Five independent banks hold page-
 * aligned snapshots. Never erase the bank with the last valid commit. */
enum {
    SPACE = S3_VOLUME - S3_SECTOR,
    MAGIC = 0x31564b53, /* SKV1 */
    APPS = 0x32564b53, /* SKV2 */
};
_Static_assert(SPACE == 5 * BANK && sizeof(image_t) <= BANK, "native flash layout");
_Static_assert(S3_STORE_SCRATCH == (unsigned)BANK, "one bank per mount buffer");
static const _Alignas(4) char signature[16] = "SumiOS S3 KV 01";
static unsigned bank, next, occupied;
static bool virgin;

static unsigned rounded(unsigned n, unsigned alignment)
{
    return (n + alignment - 1) & ~(alignment - 1);
}

static uint32_t checksum(const uint8_t *p, unsigned size)
{
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < size; ++i) {
        if (i >= offsetof(header_t, crc) && i < sizeof(header_t))
            continue;
        crc ^= p[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return ~crc;
}

static bool blank(const uint8_t *p, unsigned n)
{
    while (n--)
        if (*p++ != 0xff)
            return false;
    return true;
}

/* The record that asks for a reset. Package ids cannot contain '!'. */
#define ERASE_KEY "erase"

static bool valid(const uint8_t *p, const header_t *h, unsigned room)
{
    if ((h->magic != MAGIC && h->magic != APPS) || h->size < PREFIX || h->size > PREFIX + CAPACITY ||
        h->size > room || checksum(p, h->size) != h->crc)
        return false;
    uint16_t lengths[S3_KEYS];
    memcpy(lengths, p + sizeof *h, sizeof lengths);
    unsigned size = PREFIX;
    for (unsigned i = 0; i < S3_KEYS; ++i) {
        if (lengths[i] > limit(i))
            return false;
        size += lengths[i];
    }
    if (h->magic == MAGIC)
        return size == h->size;
    if (size >= h->size || h->size + S3_NOTE_MAX + 4 - lengths[S3_NOTE] - lengths[S3_DURATION] > BANK)
        return false;
    const uint8_t *last = NULL;
    while (size < h->size) {
        const uint8_t *entry = p + size;
        uint8_t key[KEY];
        if (h->size - size < VALUE || !length(entry) || length(entry) > MAX_VALUE ||
            !key_of(key, (const char *)entry, (const char *)entry + NAME) ||
            memcmp(key, entry, KEY) || (last && memcmp(last, entry, KEY) >= 0))
            return false;
        last = entry;
        size += VALUE + length(entry);
    }
    return size == h->size;
}

static bool finish(void);

bool s3_store_mount(void *scratch, size_t capacity)
{
    uint8_t *p = scratch;
    memset(&image, 0, sizeof image);
    used = bank = next = occupied = 0;
    mode = S3_FAILED;
    if (!p || ((uintptr_t)p & 3) || capacity < BANK || !s3_flash_read(0, p, S3_SECTOR))
        return false;
    /* A foreign format (including NVS) stays untouched. Allow recovery of
     * a torn first signature only on an otherwise entirely erased volume. */
    if (!blank(p + sizeof signature, S3_SECTOR - sizeof signature))
        return false;
    unsigned matched = 0;
    while (matched < sizeof signature && p[matched] == signature[matched])
        ++matched;
    virgin = matched != sizeof signature;
    if (virgin && !blank(p + matched, sizeof signature - matched))
        return false;
    for (unsigned base = 0; base < SPACE; base += BANK) {
        for (unsigned off = 0; off < BANK; off += S3_SECTOR) {
            if (!s3_flash_read(S3_SECTOR + base + off, p + off, S3_SECTOR)) {
                /* An unread bank could hold a later commit. Discard any
                 * tentative result before allowing volatile edits. */
                memset(&image, 0, sizeof image);
                used = bank = next = occupied = 0;
                return false;
            }
            if (!blank(p + off, S3_SECTOR)) {
                if (virgin)
                    return false;
                occupied |= 1u << ((base + off) / S3_SECTOR);
            }
        }
        for (unsigned at = 0; at < BANK;) {
            const uint8_t *record = p + at;
            header_t h;
            memcpy(&h, record, sizeof h);
            /* A damaged older snapshot must not hide a later commit.
             * Only trust the size of a record that passed all checks. */
            if (!valid(record, &h, BANK - at)) {
                at += S3_PAGE;
                continue;
            }
            at += rounded(h.size, S3_PAGE);
            if (next && h.generation - image.header.generation > INT32_MAX)
                continue;
            memcpy(&image, record, h.size);
            used = h.size - PREFIX;
            bank = base;
            next = at;
        }
        /* Check the winning tail before the next bank reuses scratch.
         * A failed program may have left dirty pages after the commit. */
        if (next && bank == base && !blank(p + next, BANK - next))
            next = BANK;
    }
    /* A reset was cut short. Nothing from before it is valid any more. */
    if (s3_app_load(S3_SYSTEM_ID, ERASE_KEY, NULL, 0)) {
#ifdef S3_BOOT_PICKER
        return false; /* Only the system may finish a pending reset. */
#else
        return finish();
#endif
    }
    mode = S3_FLASH;
    return true;
}

static bool program(unsigned at, const void *data, unsigned size)
{
    uint32_t check[S3_PAGE / 4];
    return s3_flash_program(at, data, size) && s3_flash_read(at, check, size) &&
           !memcmp(check, data, size);
}

static bool commit(void)
{
    if (virgin) {
        /* Constants can live in mapped flash. ROM writes need a source
         * that remains accessible while both caches are disabled. */
        _Alignas(4) char tag[sizeof signature];
        memcpy(tag, signature, sizeof tag);
        if (!program(0, tag, sizeof tag))
            return false;
    }
    virgin = false;
    unsigned size = PREFIX + used;
    if (size > BANK - next) {
        bank = (bank + BANK) % SPACE;
        next = 0;
    }
    if (!next) {
        for (unsigned at = bank; at < bank + BANK; at += S3_SECTOR) {
            unsigned bit = 1u << (at / S3_SECTOR);
            if ((occupied & bit) && !s3_flash_erase(S3_SECTOR + at))
                return false;
            occupied &= ~bit;
        }
    }

    uint32_t magic = used == start(S3_KEYS) ? MAGIC : APPS;
    image.header = (header_t){magic, image.header.generation + 1, size, 0};
    uint8_t *p = (uint8_t *)&image;
    image.header.crc = checksum(p, size);
    unsigned end = rounded(size, 4);
    memset(p + size, 0, end - size);
    unsigned offset = S3_SECTOR + bank + next;
    for (unsigned at = sizeof(header_t); at < end;) {
        unsigned n = S3_PAGE - at % S3_PAGE;
        if (n > end - at)
            n = end - at;
        if (!program(offset + at, p + at, n))
            return false;
        occupied |= 1u << ((bank + next + at) / S3_SECTOR);
        at += n;
    }
    /* Publish only after every payload page has passed readback. */
    if (!program(offset, &image.header, sizeof image.header))
        return false;
    next += rounded(size, S3_PAGE);
    return true;
}

bool s3_store_flush(void)
{
    if (mode == S3_PENDING)
        mode = commit() ? S3_FLASH : S3_FAILED;
    return mode == S3_FLASH;
}

/* Erase every bank that holds something but the one with the request,
 * which has nothing else in it. A newer commit then takes the request
 * back and asks for the first start. Until it is whole the request is the
 * newest and the next mount comes back here. */
static bool finish(void)
{
    s3_app_save(S3_SYSTEM_ID, ERASE_KEY, NULL, 0);
    s3_app_save(S3_SYSTEM_ID, S3_FRESH_KEY, "1", 1);
    mode = S3_FAILED;
    for (unsigned i = 1; i < SPACE / BANK; ++i) {
        unsigned base = (bank + i * BANK) % SPACE;
        for (unsigned at = base; at < base + BANK; at += S3_SECTOR) {
            unsigned bit = 1u << (at / S3_SECTOR);
            if ((occupied & bit) && !s3_flash_erase(S3_SECTOR + at))
                return false;
            occupied &= ~bit;
        }
    }
    if (!commit())
        return false;
    mode = S3_FLASH;
    return true;
}

bool s3_store_erase(void)
{
    if (mode != S3_FLASH && mode != S3_PENDING)
        return false;
    /* The generation stays, so the request is newer than all the rest. */
    memset(image.lengths, 0, sizeof image.lengths);
    memset(image.bytes, 0, sizeof image.bytes);
    used = 0;
    mode = S3_FLASH;
    s3_app_save(S3_SYSTEM_ID, ERASE_KEY, "1", 1);
    if (!virgin)
        next = BANK; /* In a bank of its own. */
    if (!s3_store_flush())
        return false;
    return finish();
}
#endif
