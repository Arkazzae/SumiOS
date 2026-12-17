#include "portal/auth.h"

#include <string.h>

static const char hex_digits[] = "0123456789abcdef";

/* --- The code --- */

void portal_auth_new_code(portal_auth_t *a)
{
    /* Numbers from the top of the range would make the low codes more likely, so they are drawn
     * again. */
    const uint32_t codes = 1000000, fair = UINT32_MAX - UINT32_MAX % codes;
    uint32_t n;
    do {
        uint8_t b[4];
        a->io->random(a->io->context, b, sizeof b);
        n = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    } while (n >= fair);
    n %= codes;
    for (int i = PORTAL_CODE_DIGITS - 1; i >= 0; i--, n /= 10)
        a->code[i] = (char)('0' + n % 10);
    a->code[PORTAL_CODE_DIGITS] = 0;
}

void portal_auth_start(portal_auth_t *a, const portal_io_t *io)
{
    *a = (portal_auth_t){.io = io};
    portal_auth_new_code(a);
}

/* Takes as long whatever the code is, so the time of an answer says nothing about it. */
static bool right_code(const portal_auth_t *a, const char *code, size_t size)
{
    if (size != PORTAL_CODE_DIGITS)
        return false;
    uint8_t diff = 0;
    for (int i = 0; i < PORTAL_CODE_DIGITS; i++)
        diff |= (uint8_t)code[i] ^ (uint8_t)a->code[i];
    return !diff;
}

/* --- Addresses and waits --- */

static portal_address_t *address_of(portal_auth_t *a, uint32_t address)
{
    for (int i = 0; i < PORTAL_ADDRESSES; i++)
        if (a->addresses[i].on && a->addresses[i].address == address)
            return &a->addresses[i];
    return NULL;
}

/* A free entry, else the one seen longest ago among those not locked now, else the one seen longest
 * ago. Locked addresses go last so that a crowd of new ones cannot wash a lock away. */
static portal_address_t *address_new(portal_auth_t *a, uint32_t address, uint32_t now)
{
    portal_address_t *best = NULL;
    for (int i = 0; i < PORTAL_ADDRESSES; i++) {
        portal_address_t *e = &a->addresses[i];
        if (!e->on) {
            best = e;
            break;
        }
        if (!best)
            best = e;
        bool locked = e->until > now, best_locked = best->until > now;
        if (locked != best_locked ? !locked : e->seen < best->seen)
            best = e;
    }
    *best = (portal_address_t){.on = true, .address = address};
    return best;
}

static uint32_t global_wait(const portal_auth_t *a, uint32_t now)
{
    if (a->minute_wrong < PORTAL_WRONG_PER_MINUTE || now - a->minute >= 60)
        return 0;
    return a->minute + 60 - now;
}

uint32_t portal_auth_wait(const portal_auth_t *a, uint32_t address, uint32_t now)
{
    uint32_t wait = global_wait(a, now);
    for (int i = 0; i < PORTAL_ADDRESSES; i++) {
        const portal_address_t *e = &a->addresses[i];
        if (e->on && e->address == address && e->until > now && e->until - now > wait)
            wait = e->until - now;
    }
    return wait;
}

static void count_wrong(portal_auth_t *a, portal_address_t *e, uint32_t now)
{
    if (e->wrong < UINT8_MAX)
        e->wrong++;
    if (e->wrong >= PORTAL_WRONG_TO_LOCK) {
        /* 30 s, then twice as long each time: 960 s would pass 15 min. */
        int doubled = e->wrong - PORTAL_WRONG_TO_LOCK;
        uint32_t wait = doubled >= 5 ? PORTAL_LONGEST_WAIT : (uint32_t)PORTAL_FIRST_WAIT << doubled;
        e->until = now + (wait < PORTAL_LONGEST_WAIT ? wait : PORTAL_LONGEST_WAIT);
    }
    if (!a->minute_wrong || now - a->minute >= 60) {
        a->minute = now;
        a->minute_wrong = 0;
    }
    a->minute_wrong++;
}

/* --- Sessions --- */

static void hash_token(const portal_auth_t *a, const char *token, uint8_t digest[32])
{
    a->io->sha256(a->io->context, token, PORTAL_TOKEN_HEX, digest);
}

static bool token_form(const char *token, size_t size)
{
    if (size != PORTAL_TOKEN_HEX)
        return false;
    for (size_t i = 0; i < size; i++) {
        uint8_t c = (uint8_t)token[i];
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f'))
            return false;
    }
    return true;
}

/* Whether `s` was used before `t`: by day, then by what this start saw, then by when it was
 * made. */
static bool used_before(const portal_auth_t *a, int s, int t)
{
    const portal_session_t *x = &a->sessions[s], *y = &a->sessions[t];
    if (x->used != y->used)
        return x->used < y->used;
    if (a->touched[s] != a->touched[t])
        return a->touched[s] < a->touched[t];
    return x->made < y->made;
}

static void touch(portal_auth_t *a, int s, uint16_t day)
{
    portal_session_t *e = &a->sessions[s];
    a->touched[s] = ++a->touches;
    /* A clock that went back does not make a session younger or older. */
    if (day > e->used) {
        e->used = day;
        a->changed = true;
    }
}

void portal_auth_expire(portal_auth_t *a, uint16_t day)
{
    if (!day)
        return;
    for (int i = 0; i < PORTAL_SESSIONS; i++) {
        portal_session_t *e = &a->sessions[i];
        if (!e->on)
            continue;
        if (!e->used) {
            /* Made or last used while the clock was not set: its 90 days start now. */
            e->used = day;
            a->changed = true;
        } else if (day > e->used && day - e->used >= PORTAL_EXPIRY_DAYS) {
            portal_auth_logout(a, i);
        }
    }
}

int portal_auth_find(portal_auth_t *a, const char *token, size_t size, uint16_t day)
{
    if (!token || !token_form(token, size))
        return -1;
    portal_auth_expire(a, day);
    uint8_t digest[32];
    hash_token(a, token, digest);
    /* Every session is compared in full, so the time says nothing about which bytes matched. */
    int found = -1;
    for (int i = 0; i < PORTAL_SESSIONS; i++) {
        uint8_t diff = 0;
        for (int k = 0; k < 32; k++)
            diff |= digest[k] ^ a->sessions[i].hash[k];
        if (a->sessions[i].on && !diff)
            found = i;
    }
    if (found >= 0)
        touch(a, found, day);
    return found;
}

static int free_session(portal_auth_t *a)
{
    int oldest = 0;
    for (int i = 0; i < PORTAL_SESSIONS; i++) {
        if (!a->sessions[i].on)
            return i;
        if (used_before(a, i, oldest))
            oldest = i;
    }
    return oldest;
}

static void make_session(portal_auth_t *a, uint16_t day, const char *agent, size_t agent_size,
                         char token[PORTAL_TOKEN_HEX + 1])
{
    uint8_t bytes[PORTAL_TOKEN_BYTES];
    a->io->random(a->io->context, bytes, sizeof bytes);
    for (int i = 0; i < PORTAL_TOKEN_BYTES; i++) {
        token[2 * i] = hex_digits[bytes[i] >> 4];
        token[2 * i + 1] = hex_digits[bytes[i] & 15];
    }
    token[PORTAL_TOKEN_HEX] = 0;
    memset(bytes, 0, sizeof bytes);

    portal_auth_expire(a, day);
    int s = free_session(a);
    portal_session_t *e = &a->sessions[s];
    *e = (portal_session_t){.on = true, .made = day, .used = day};
    hash_token(a, token, e->hash);
    portal_device_name(agent, agent_size, e->name);
    a->touched[s] = ++a->touches;
    a->changed = true;
}

portal_pair_t portal_auth_pair(portal_auth_t *a, uint32_t address, const char *code,
                               size_t code_size, uint32_t now, uint16_t day, const char *agent,
                               size_t agent_size, char token[PORTAL_TOKEN_HEX + 1], uint32_t *wait)
{
    portal_address_t *e = address_of(a, address);
    if (!e)
        e = address_new(a, address, now);
    e->seen = now;
    *wait = portal_auth_wait(a, address, now);
    if (*wait)
        return PORTAL_LOCKED;
    if (!code || !right_code(a, code, code_size)) {
        count_wrong(a, e, now);
        return PORTAL_WRONG_CODE;
    }
    *e = (portal_address_t){0};
    make_session(a, day, agent, agent_size, token);
    portal_auth_new_code(a);
    return PORTAL_PAIRED;
}

void portal_auth_logout(portal_auth_t *a, int session)
{
    if (session < 0 || session >= PORTAL_SESSIONS || !a->sessions[session].on)
        return;
    a->sessions[session] = (portal_session_t){0};
    a->touched[session] = 0;
    a->changed = true;
}

void portal_auth_logout_all(portal_auth_t *a)
{
    for (int i = 0; i < PORTAL_SESSIONS; i++)
        portal_auth_logout(a, i);
}

/* --- The blob --- */

static uint32_t crc32(const uint8_t *p, size_t size)
{
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < size; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = c >> 1 ^ (0xedb88320u & (0u - (c & 1)));
    }
    return ~c;
}

void portal_auth_save(portal_auth_t *a, uint8_t blob[PORTAL_BLOB_SIZE])
{
    memset(blob, 0, PORTAL_BLOB_SIZE);
    blob[0] = PORTAL_BLOB_VERSION;
    for (int i = 0; i < PORTAL_SESSIONS; i++) {
        const portal_session_t *e = &a->sessions[i];
        uint8_t *p = blob + 1 + i * PORTAL_BLOB_SESSION;
        if (!e->on)
            continue;
        p[0] = 1;
        memcpy(p + 1, e->hash, 32);
        memcpy(p + 33, e->name, strnlen(e->name, PORTAL_NAME_MAX));
        p[65] = (uint8_t)e->made;
        p[66] = (uint8_t)(e->made >> 8);
        p[67] = (uint8_t)e->used;
        p[68] = (uint8_t)(e->used >> 8);
    }
    uint32_t c = crc32(blob, PORTAL_BLOB_SIZE - 4);
    for (int k = 0; k < 4; k++)
        blob[PORTAL_BLOB_SIZE - 4 + k] = (uint8_t)(c >> 8 * k);
    a->changed = false;
}

/* A session as portal_auth_save writes it: one that is off is all zeros, one that is on has a name
 * of printable bytes ended by zeros. */
static bool session_form(const uint8_t *p)
{
    if (p[0] > 1)
        return false;
    if (!p[0]) {
        for (int k = 1; k < PORTAL_BLOB_SESSION; k++)
            if (p[k])
                return false;
        return true;
    }
    const uint8_t *name = p + 33;
    size_t n = strnlen((const char *)name, PORTAL_NAME_MAX + 1);
    if (!n || n > PORTAL_NAME_MAX)
        return false;
    for (size_t k = 0; k <= PORTAL_NAME_MAX; k++)
        if (k < n ? name[k] < 0x20 || name[k] > 0x7e : name[k] != 0)
            return false;
    return true;
}

bool portal_auth_load(portal_auth_t *a, const void *blob, size_t size)
{
    const uint8_t *b = blob;
    for (int i = 0; i < PORTAL_SESSIONS; i++)
        a->sessions[i] = (portal_session_t){0};
    memset(a->touched, 0, sizeof a->touched);
    a->changed = false;
    if (!b || size != PORTAL_BLOB_SIZE || b[0] != PORTAL_BLOB_VERSION)
        return false;
    uint32_t c = (uint32_t)b[size - 4] | (uint32_t)b[size - 3] << 8 | (uint32_t)b[size - 2] << 16 |
                 (uint32_t)b[size - 1] << 24;
    if (c != crc32(b, size - 4))
        return false;
    for (int i = 0; i < PORTAL_SESSIONS; i++)
        if (!session_form(b + 1 + i * PORTAL_BLOB_SESSION))
            return false;
    for (int i = 0; i < PORTAL_SESSIONS; i++) {
        const uint8_t *p = b + 1 + i * PORTAL_BLOB_SESSION;
        portal_session_t *e = &a->sessions[i];
        if (!p[0])
            continue;
        e->on = true;
        memcpy(e->hash, p + 1, 32);
        memcpy(e->name, p + 33, PORTAL_NAME_MAX + 1);
        e->made = (uint16_t)(p[65] | p[66] << 8);
        e->used = (uint16_t)(p[67] | p[68] << 8);
    }
    return true;
}
