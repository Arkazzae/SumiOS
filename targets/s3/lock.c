/* The PIN: its record, the tries and waits, and which key does what. See lock.h
 * and docs/architecture.md. */
#include "lock.h"
#include "keys.h"
#include "store.h"
#include "vault.h"
#include <string.h>

enum { FORMAT = 1, SALT = 16, HASH = 32, SECOND = 1000000 };
/* Fewer rounds than this were never written, and more would hold the lock for minutes. */
enum { ROUNDS_LEAST = 1000, ROUNDS_MOST = 1000000 };
enum { IDLE = 10 * SECOND, AGAIN = 3 * SECOND };
enum { UNSAID = 400000 }; /* A check says nothing for so long, as every wait. */

typedef struct {
    uint8_t format, when, wrong, zero, rounds[4], salt[SALT], hash[HASH];
} record_t;
_Static_assert(sizeof(record_t) == S3_LOCK_BYTES && _Alignof(record_t) == 1, "the record is its bytes");

static struct {
    vault_kdf_t job;
    int64_t until;  /* No try before. */
    int64_t key;    /* The last one, or when the lock came. */
    int64_t twice;  /* Until then Enter erases, else 0. */
    uint8_t salt[SALT];                         /* Of the PIN being made. */
    char typed[S3_PIN_MOST], first[S3_PIN_MOST]; /* The digits, and those of the new PIN. */
    uint16_t mine[4]; /* Keys whose press was not for the rest of the system. */
    uint8_t count, first_count;
    uint8_t when, wrong; /* As in the record. */
    uint8_t shows, wants, says, ask;
    bool set, broken, locked, owed, making, dialog, choice, erase;
} lock;

static uint32_t rounds_of(const record_t *r)
{
    return r->rounds[0] | (uint32_t)r->rounds[1] << 8 | (uint32_t)r->rounds[2] << 16 |
           (uint32_t)r->rounds[3] << 24;
}

/* Whether there is anything under the key, and into `r` what it is if it can be used. */
static bool load(record_t *r, bool *sound)
{
    size_t size = s3_app_load(S3_SYSTEM_ID, S3_LOCK_KEY, r, sizeof *r);
    uint32_t rounds = rounds_of(r);
    *sound = size == sizeof *r && r->format == FORMAT && r->when < S3_LOCK_WHENS && !r->zero &&
             rounds >= ROUNDS_LEAST && rounds <= ROUNDS_MOST;
    return size;
}

/* In flash when it returns true. */
static bool save(const record_t *r)
{
    if (!s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, r, r ? sizeof *r : 0))
        return false;
#ifdef S3_FLASH_STORE
    return s3_store_flush();
#else
    return true;
#endif
}

/* Every digit and key of this moment. */
static void forget(void)
{
    vault_wipe(&lock.job, sizeof lock.job);
    vault_wipe(lock.typed, sizeof lock.typed);
    vault_wipe(lock.first, sizeof lock.first);
    vault_wipe(lock.salt, sizeof lock.salt);
    lock.count = lock.first_count = 0;
    lock.making = lock.dialog = lock.choice = false;
    lock.twice = 0;
    lock.says = S3_LOCK_SAYS_KEYS;
}

static void show(unsigned what)
{
    forget();
    lock.shows = (uint8_t)what;
    lock.wants = S3_LOCK_TYPE;
}

static void waits(int64_t now)
{
    static const uint16_t seconds[] = {30, 60, 120, 300, 900};
    enum { LAST = sizeof seconds / sizeof *seconds - 1 };
    unsigned step = lock.wrong - S3_LOCK_TRIES;
    lock.until = lock.wrong < S3_LOCK_TRIES ? 0 :
                 now + (int64_t)seconds[step < LAST ? step : LAST] * SECOND;
}

bool s3_locked(void)
{
    return lock.locked;
}

bool s3_lock_set(void)
{
    return lock.set;
}

enum s3_lock_when s3_lock_when(void)
{
    return (enum s3_lock_when)lock.when;
}

void s3_lock_restore(int64_t now)
{
    record_t r = {0};
    bool sound;
    vault_wipe(&lock, sizeof lock);
    lock.set = load(&r, &sound);
    if (lock.set) {
        lock.broken = !sound;
        lock.when = sound ? r.when : S3_LOCK_DARK;
        lock.wrong = sound ? r.wrong : 0;
        waits(now);
        s3_lock_now(now);
    }
    vault_wipe(&r, sizeof r);
}

bool s3_lock_choose(unsigned when)
{
    record_t r = {0};
    bool sound, ok = when < S3_LOCK_WHENS && load(&r, &sound) && sound;
    if (ok) {
        r.when = (uint8_t)when;
        ok = s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, &r, sizeof r);
    }
    if (ok)
        lock.when = (uint8_t)when;
    vault_wipe(&r, sizeof r);
    return ok;
}

bool s3_lock_now(int64_t now)
{
    if (!lock.set)
        return false;
    if (lock.job.rounds && !lock.making)
        waits(now); /* Its try is counted, though nobody hears the answer. */
    show(S3_LOCK_CLOCK);
    lock.locked = true;
    lock.owed = false;
    lock.key = now;
    return true;
}

void s3_lock_later(void)
{
    lock.owed = lock.set && !lock.locked;
}

bool s3_lock_tick(int64_t now, int64_t dark, bool busy)
{
    static const uint16_t seconds[] = {0, 60, 300};
    if (!lock.set)
        return false;
    if (!lock.locked) {
        if (dark >= 0 && lock.when < S3_LOCK_START && dark >= (int64_t)seconds[lock.when] * SECOND)
            lock.owed = true;
        return lock.owed && !busy && s3_lock_now(now);
    }
    if (lock.shows != S3_LOCK_PIN || lock.job.rounds || now - lock.key < IDLE)
        return false;
    show(S3_LOCK_CLOCK);
    return true;
}

void s3_lock_ask(enum s3_lock_ask what, int64_t now)
{
    if (lock.locked || (what == S3_LOCK_NEW) == lock.set)
        return;
    show(S3_LOCK_PIN);
    lock.ask = (uint8_t)what;
    lock.wants = what == S3_LOCK_NEW ? S3_LOCK_FIRST : S3_LOCK_PRESENT;
    lock.key = now;
}

bool s3_lock_working(void)
{
    return lock.job.rounds != 0;
}

/* The wrong try is in flash before anything of its answer can be seen, so that
 * cutting the power does not take it back. The right PIN takes it back.
 * If the flash itself fails, the count and its waits hold until the next start
 * only, and the owner still gets in: the other way a worn flash would cost all
 * that is stored. Nobody brings this about from outside. The record was
 * written whole when the PIN was set and is replaced by one of its size, for
 * which the store always has room, whatever apps and the Portal have saved. */
static void check(int64_t now)
{
    record_t r = {0};
    bool sound;
    if (load(&r, &sound) && sound) {
        lock.wrong = r.wrong = (uint8_t)(r.wrong + (r.wrong < UINT8_MAX));
        save(&r);
        if (!vault_kdf_start(&lock.job, lock.typed, lock.count, r.salt)) {
            forget();
            lock.says = S3_LOCK_SAYS_FAILED;
            waits(now);
        }
    } else {
        lock.broken = true;
    }
    vault_wipe(lock.typed, sizeof lock.typed);
    vault_wipe(&r, sizeof r);
}

static void make(void)
{
    lock.making = vault_random(lock.salt, sizeof lock.salt) &&
                  vault_kdf_start(&lock.job, lock.typed, lock.count, lock.salt);
    vault_wipe(lock.typed, sizeof lock.typed);
    vault_wipe(lock.first, sizeof lock.first);
    if (!lock.making) {
        forget();
        lock.wants = S3_LOCK_FIRST;
        lock.says = S3_LOCK_SAYS_FAILED;
    }
}

/* All of both are read whatever they hold. */
static bool same(const void *a, const void *b, size_t size)
{
    const volatile uint8_t *p = a, *q = b;
    unsigned differ = 0;
    while (size--)
        differ |= *p++ ^ *q++;
    return !differ;
}

static void enter(int64_t now)
{
    if (lock.count < S3_PIN_LEAST)
        return;
    switch (lock.wants) {
    case S3_LOCK_FIRST:
        memcpy(lock.first, lock.typed, sizeof lock.first);
        lock.first_count = lock.count;
        vault_wipe(lock.typed, sizeof lock.typed);
        lock.count = 0;
        lock.wants = S3_LOCK_AGAIN;
        lock.says = S3_LOCK_SAYS_KEYS;
        break;
    case S3_LOCK_AGAIN:
        if (lock.count == lock.first_count && same(lock.typed, lock.first, sizeof lock.typed)) {
            make();
            break;
        }
        forget();
        lock.wants = S3_LOCK_FIRST;
        lock.says = S3_LOCK_SAYS_DIFFER;
        break;
    default:
        check(now);
        break;
    }
}

/* The new PIN goes into the store or nothing changes. */
static void made(void)
{
    record_t old = {0}, r = {.format = FORMAT, .when = lock.when};
    bool sound, had = load(&old, &sound);
    uint32_t rounds = S3_LOCK_ROUNDS;
    for (unsigned i = 0; i < sizeof r.rounds; ++i)
        r.rounds[i] = (uint8_t)(rounds >> 8 * i);
    memcpy(r.salt, lock.salt, sizeof r.salt);
    memcpy(r.hash, lock.job.key, sizeof r.hash);
    bool ok = save(&r);
    if (ok) {
        lock.set = true;
        lock.wrong = 0;
        show(S3_LOCK_AWAY);
    } else {
        s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, &old, had ? sizeof old : 0);
        forget();
        lock.wants = S3_LOCK_FIRST;
        lock.says = S3_LOCK_SAYS_UNSAVED;
    }
    vault_wipe(&r, sizeof r);
    vault_wipe(&old, sizeof old);
}

static void right(record_t *r)
{
    lock.wrong = r->wrong = 0;
    lock.until = 0;
    if (lock.locked) {
        s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, r, sizeof *r);
        show(S3_LOCK_AWAY);
        lock.locked = false;
    } else if (lock.ask == S3_LOCK_REMOVE) {
        if (save(NULL)) {
            lock.set = lock.owed = false;
            lock.when = S3_LOCK_DARK;
            show(S3_LOCK_AWAY);
        } else {
            s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, r, sizeof *r);
            forget();
            lock.says = S3_LOCK_SAYS_UNSAVED;
        }
    } else {
        s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, r, sizeof *r);
        forget();
        lock.wants = S3_LOCK_FIRST;
    }
}

bool s3_lock_step(int64_t now)
{
    if (!lock.job.rounds)
        return false;
    record_t r = {0};
    bool sound = true;
    uint32_t rounds = S3_LOCK_ROUNDS;
    if (!lock.making) {
        load(&r, &sound);
        rounds = rounds_of(&r);
    }
    bool ended = true;
    if (!sound) {
        forget();
        lock.broken = true;
    } else if (!vault_kdf_turn(&lock.job, rounds)) {
        unsigned wants = lock.making ? S3_LOCK_FIRST : lock.wants;
        forget();
        lock.wants = (uint8_t)wants;
        lock.says = S3_LOCK_SAYS_FAILED;
        waits(now); /* The try counts, or a failure would give one for nothing. */
    } else if (lock.job.rounds < rounds) {
        ended = false;
    } else if (lock.making) {
        made();
    } else if (same(lock.job.key, r.hash, sizeof r.hash)) {
        right(&r);
    } else {
        forget();
        lock.says = S3_LOCK_SAYS_WRONG;
        waits(now);
    }
    if (ended)
        lock.key = now;
    vault_wipe(&r, sizeof r);
    return ended;
}

bool s3_lock_erases(void)
{
    bool erase = lock.erase;
    lock.erase = false;
    return erase;
}

void s3_lock_erase_failed(void)
{
    if (lock.locked) {
        show(S3_LOCK_PIN);
        lock.says = S3_LOCK_SAYS_UNERASED;
    }
}

void s3_lock_rings(void)
{
    if (lock.locked && !lock.job.rounds)
        show(S3_LOCK_CLOCK);
}

void s3_lock_drop(void)
{
    if (!lock.locked && lock.shows != S3_LOCK_AWAY)
        show(S3_LOCK_AWAY);
}

/* ---- The keys ---- */

enum { MINE = sizeof lock.mine / sizeof *lock.mine };

static unsigned mine(uint16_t code)
{
    unsigned i = 0;
    while (i < MINE && lock.mine[i] != code)
        ++i;
    return i;
}

void s3_lock_swallow(uint16_t code)
{
    if (mine(code) < MINE)
        return;
    unsigned at = mine(0);
    if (at == MINE) { /* The oldest is forgotten. */
        memmove(lock.mine, lock.mine + 1, sizeof lock.mine - sizeof *lock.mine);
        at = MINE - 1;
    }
    lock.mine[at] = code;
}

static bool offers(void)
{
    return lock.locked && (lock.broken || lock.wrong >= S3_LOCK_TRIES);
}

static int dialog_key(const os_key_t *event, int64_t now)
{
    int key = event->code;
    bool again = lock.twice > now;
    if (event->kind != OS_PRESS)
        return S3_LOCK_KEPT;
    lock.twice = 0;
    if (key == S3_KEY_LEFT || key == S3_KEY_RIGHT) {
        lock.choice = key == S3_KEY_RIGHT;
    } else if (key == S3_KEY_ENTER && lock.choice && !again) {
        lock.twice = now + AGAIN;
    } else if (key == S3_KEY_ENTER || key == S3_KEY_ESC) {
        lock.erase = key == S3_KEY_ENTER && lock.choice;
        lock.dialog = lock.choice = false;
    }
    return S3_LOCK_DID;
}

static int pin_key(const os_key_t *event, int64_t now)
{
    int key = event->code;
    if (event->kind == OS_REPEAT && key != S3_KEY_BACKSPACE)
        return S3_LOCK_KEPT;
    if (key == S3_KEY_ESC) {
        show(lock.locked ? S3_LOCK_CLOCK : S3_LOCK_AWAY);
        return S3_LOCK_DID;
    }
    if (key == S3_KEY_TAB && offers()) {
        lock.dialog = true;
        return S3_LOCK_DID;
    }
    if (lock.broken || (now < lock.until && lock.wants <= S3_LOCK_PRESENT))
        return S3_LOCK_KEPT;
    if (key == S3_KEY_ENTER) {
        enter(now);
    } else if (key == S3_KEY_BACKSPACE && lock.count) {
        lock.typed[--lock.count] = 0;
    } else if (key >= '0' && key <= '9' && lock.count < S3_PIN_MOST) {
        lock.typed[lock.count++] = (char)key;
        lock.says = S3_LOCK_SAYS_KEYS;
    } else {
        return S3_LOCK_KEPT;
    }
    return S3_LOCK_DID;
}

int s3_lock_key(const os_key_t *event, int64_t now)
{
    unsigned at = mine(event->code);
    bool held = event->code && at < MINE;
    if (event->kind == OS_RELEASE && held)
        lock.mine[at] = 0;
    if (lock.shows == S3_LOCK_AWAY) {
        if (event->kind == OS_PRESS && held)
            lock.mine[at] = 0; /* Its release was lost. */
        return event->kind != OS_PRESS && held ? S3_LOCK_KEPT : S3_LOCK_PASS;
    }
    if (event->kind == OS_RELEASE)
        return held ? S3_LOCK_KEPT : S3_LOCK_PASS;
    if (event->kind == OS_PRESS)
        s3_lock_swallow(event->code);
    if (lock.job.rounds)
        return S3_LOCK_KEPT;
    lock.key = now;
    if (lock.dialog)
        return dialog_key(event, now);
    if (lock.shows == S3_LOCK_PIN)
        return pin_key(event, now);
    bool digit = event->code >= '0' && event->code <= '9';
    if (event->kind != OS_PRESS || (!digit && event->code != S3_KEY_ENTER))
        return S3_LOCK_KEPT;
    show(S3_LOCK_PIN);
    if (digit)
        pin_key(event, now);
    return S3_LOCK_DID;
}

s3_lock_view_t s3_lock_view(int64_t now)
{
    bool waiting = now < lock.until && lock.wants <= S3_LOCK_PRESENT;
    s3_lock_view_t v = {
        .shows = lock.shows, .wants = lock.wants, .says = lock.says, .typed = lock.count,
        .left = lock.wrong < S3_LOCK_TRIES ? S3_LOCK_TRIES - lock.wrong : 1,
        .wait = waiting ? (uint16_t)((lock.until - now + SECOND - 1) / SECOND) : 0,
        .working = lock.job.rounds && now - lock.key >= UNSAID, .broken = lock.broken, .offers = offers(),
        .asks = lock.dialog, .again = lock.twice > now, .choice = lock.choice, .next = INT64_MAX,
    };
    if (v.wait)
        v.next = lock.until - (int64_t)(v.wait - 1) * SECOND;
    if (lock.job.rounds && !v.working && lock.key + UNSAID < v.next)
        v.next = lock.key + UNSAID;
    if (v.again && lock.twice < v.next)
        v.next = lock.twice;
    return v;
}
