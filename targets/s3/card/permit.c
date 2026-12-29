/* The owner's list of allowed apps. See permit.h. */
#include "permit.h"
#include "../store.h"
#include <string.h>

/* The value of S3_PERMIT_KEY: the switch, then the builds, oldest first. */
enum { SHA = 32 };
enum { OFF, ASK, QUIET }; /* The switch. Quiet is on without the question. */
typedef struct {
    uint8_t on;
    uint8_t sha256[PERMIT_MAX][SHA];
} permit_t;
_Static_assert(sizeof(permit_t) == 1 + PERMIT_MAX * SHA && sizeof(permit_t) <= 1024, "one value of the store");

/* How many builds there are, or -1 when nobody can tell: a store that is not
 * mounted or has failed, or a value that was not written here. Without a
 * value it is off and empty. s3_app_load says 0 for a store that failed too,
 * so that is asked first. A build without the flash store has its values in
 * RAM. */
static int load(permit_t *p)
{
#ifdef S3_FLASH_STORE
    if (s3_storage() != S3_FLASH && s3_storage() != S3_PENDING)
        return -1;
#endif
    size_t size = s3_app_load(S3_SYSTEM_ID, S3_PERMIT_KEY, p, sizeof *p);
    if (!size) {
        p->on = OFF;
        return 0;
    }
    if (size > sizeof *p || size % SHA != 1 || p->on > QUIET)
        return -1;
    return (int)(size / SHA);
}

static bool save(const permit_t *p, int count)
{
    /* Off and empty is what no value says. */
    size_t size = p->on || count ? 1 + (size_t)count * SHA : 0;
    return s3_app_save(S3_SYSTEM_ID, S3_PERMIT_KEY, p, size);
}

static int find(const permit_t *p, int count, const uint8_t *sha256)
{
    while (count-- && memcmp(p->sha256[count], sha256, SHA)) {
    }
    return count;
}

/* Takes a build off, if it is there, and returns how many are left. */
static int without(permit_t *p, int count, const uint8_t *sha256)
{
    int at = find(p, count, sha256);
    if (at < 0)
        return count;
    --count;
    memmove(p->sha256[at], p->sha256[at + 1], (size_t)(count - at) * SHA);
    return count;
}

bool permit_on(void)
{
    permit_t p;
    return load(&p) >= 0 && p.on;
}

/* A value that cannot be read stays as it is in all four below. */
bool permit_switch(bool on)
{
    permit_t p;
    int count = load(&p);
    p.on = on ? ASK : OFF;
    return count >= 0 && save(&p, count);
}

bool permit_asks(void)
{
    permit_t p;
    return load(&p) < 0 || p.on != QUIET;
}

bool permit_ask(bool on)
{
    permit_t p;
    int count = load(&p);
    if (count < 0 || !p.on)
        return false;
    p.on = on ? ASK : QUIET;
    return save(&p, count);
}

bool permit_has(const uint8_t *sha256)
{
    permit_t p;
    int count = load(&p);
    return count > 0 && (!sha256 || find(&p, count, sha256) >= 0);
}

bool permit_at(unsigned i, uint8_t sha256[32])
{
    permit_t p;
    int count = load(&p);
    if (count < 0 || i >= (unsigned)count)
        return false;
    memcpy(sha256, p.sha256[(unsigned)count - 1 - i], SHA);
    return true;
}

bool permit_add(const uint8_t sha256[32], const uint8_t *instead)
{
    permit_t p;
    int count = load(&p);
    if (count < 0)
        return false;
    count = without(&p, count, sha256);
    if (instead)
        count = without(&p, count, instead);
    if (count == PERMIT_MAX)
        count = without(&p, count, p.sha256[0]);
    memcpy(p.sha256[count++], sha256, SHA);
    return save(&p, count);
}

bool permit_drop(const uint8_t sha256[32])
{
    permit_t p;
    int count = load(&p);
    return count >= 0 && save(&p, without(&p, count, sha256));
}

bool permit_try(const uint8_t sha256[32], const uint8_t *instead, permit_try_t *how)
{
    memcpy(how->added, sha256, SHA);
    how->pushed = instead && permit_has(instead);
    if (how->pushed)
        memcpy(how->lost, instead, SHA);
    else /* The oldest of a full list. */
        how->pushed = permit_at(PERMIT_MAX - 1, how->lost);
    return permit_add(sha256, instead);
}

void permit_undo(const permit_try_t *how)
{
    if (how->pushed)
        permit_add(how->lost, how->added);
    else
        permit_drop(how->added);
}

bool permit_reserved(const char *id)
{
    /* Those of direct_app (system/src/direct), which the host test compares,
     * three that the system knows on its own, and keyboard: usb/hid.c and
     * usb/turn.c let it type into the owner's computer over USB or Bluetooth. */
    static const char ids[][10] = {
        "mail", "github", "nami", "news", "docker", "ftp", "ssh", "passwords", "chat", "vpn",
        "keyboard",
    };
    for (unsigned i = 0; i < sizeof ids / sizeof *ids; ++i)
        if (!strcmp(ids[i], id))
            return true;
    return false;
}

s3_apps_open_t permit_says(const char *id, const uint8_t *sha256)
{
    if (permit_reserved(id))
        return S3_APPS_RESERVED;
    permit_t p;
    int count = load(&p);
    if (count < 0 || !p.on)
        return S3_APPS_OFF;
    return sha256 && find(&p, count, sha256) >= 0 ? S3_APPS_READY : S3_APPS_ASKS;
}
