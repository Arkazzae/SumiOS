/* Pairing and sessions of the portal: the code, the waits after wrong codes, the table of
 * addresses, sessions that expire or make room, and the blob they are kept in. Random bytes come
 * from a script or a fixed generator, and the hash is a stand-in: what matters is that it is asked
 * about the token, and that the token is kept nowhere. */
#include <stdint.h>
#include <string.h>

#include "portal/auth.h"
#include "test.h"

/* --- The stand-ins --- */

typedef struct {
    uint64_t state;
    uint8_t script[64]; /* Given out first, when there is any. */
    size_t script_size, script_at;
    uint8_t last[64]; /* The last bytes given out. */
    size_t last_size;
    int hashes;
} device_t;

static device_t dev;

static void random_bytes(void *context, void *out, size_t size)
{
    device_t *d = context;
    uint8_t *o = out;
    for (size_t i = 0; i < size; i++) {
        if (d->script_at < d->script_size) {
            o[i] = d->script[d->script_at++];
            continue;
        }
        d->state ^= d->state << 13;
        d->state ^= d->state >> 7;
        d->state ^= d->state << 17;
        o[i] = (uint8_t)(d->state >> 24);
    }
    if (size <= sizeof d->last) {
        memcpy(d->last, out, size);
        d->last_size = size;
    }
}

/* Four lanes of FNV-1a with different starts. */
static void sha256(void *context, const void *data, size_t size, uint8_t digest[32])
{
    device_t *d = context;
    d->hashes++;
    uint64_t lanes[4];
    for (int i = 0; i < 4; i++)
        lanes[i] = 14695981039346656037u + (uint64_t)i * 0x9e3779b97f4a7c15u;
    const uint8_t *p = data;
    for (size_t k = 0; k < size; k++)
        for (int i = 0; i < 4; i++)
            lanes[i] = (lanes[i] ^ p[k]) * 1099511628211u;
    for (int i = 0; i < 32; i++)
        digest[i] = (uint8_t)(lanes[i / 8] >> (i % 8 * 8));
}

static const portal_io_t io = {.context = &dev, .random = random_bytes, .sha256 = sha256};

static void fresh(portal_auth_t *a)
{
    dev = (device_t){.state = 0x9e3779b97f4a7c15u};
    portal_auth_start(a, &io);
}

static const char *const chrome_mac =
    "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) "
    "Chrome/131.0.0.0 Safari/537.36";

static portal_pair_t pair(portal_auth_t *a, uint32_t address, const char *code, uint32_t now,
                          uint16_t day, char token[33], uint32_t *wait)
{
    return portal_auth_pair(a, address, code, strlen(code), now, day, chrome_mac,
                            strlen(chrome_mac), token, wait);
}

/* A code that is not the one on the screen. */
static const char *wrong(const portal_auth_t *a)
{
    return strcmp(a->code, "000000") ? "000000" : "111111";
}

/* Pairs with the right code and gives the session. */
static int paired(portal_auth_t *a, uint32_t address, uint32_t now, uint16_t day, char token[33])
{
    uint32_t wait;
    char code[7];
    memcpy(code, a->code, 7);
    CHECK_EQ(pair(a, address, code, now, day, token, &wait), PORTAL_PAIRED);
    return portal_auth_find(a, token, strlen(token), day);
}

static bool contains(const void *hay, size_t size, const void *needle, size_t n)
{
    for (size_t i = 0; i + n <= size; i++)
        if (!memcmp((const uint8_t *)hay + i, needle, n))
            return true;
    return false;
}

/* --- The code --- */

static void codes(void)
{
    portal_auth_t a;
    fresh(&a);
    CHECK_EQ(strlen(a.code), 6);
    for (int i = 0; i < 6; i++)
        CHECK(a.code[i] >= '0' && a.code[i] <= '9');

    /* 42 comes out with its zeros in front. */
    dev.script_size = 4, dev.script_at = 0;
    memcpy(dev.script, (uint8_t[]){42, 0, 0, 0}, 4);
    portal_auth_new_code(&a);
    CHECK(!strcmp(a.code, "000042"));

    /* The top of the range is drawn again: 4294967295 would favour low codes. */
    dev.script_size = 8, dev.script_at = 0;
    memcpy(dev.script, (uint8_t[]){0xff, 0xff, 0xff, 0xff, 0x3f, 0x42, 0x0f, 0}, 8);
    portal_auth_new_code(&a);
    CHECK_EQ(dev.script_at, 8);
    CHECK(!strcmp(a.code, "999999"));

    /* Every digit turns up in every place. */
    int seen[6][10] = {0};
    dev.script_size = 0;
    for (int i = 0; i < 2000; i++) {
        portal_auth_new_code(&a);
        for (int k = 0; k < 6; k++)
            seen[k][a.code[k] - '0']++;
    }
    for (int k = 0; k < 6; k++)
        for (int d = 0; d < 10; d++)
            CHECK(seen[k][d] > 100);

    /* A right code draws a new one, after the 16 bytes of the token. */
    char token[33];
    memset(dev.script, 0xab, 16);
    memcpy(dev.script + 16, (uint8_t[]){7, 0, 0, 0}, 4);
    dev.script_size = 20, dev.script_at = 0;
    a.code[0] = '1';
    paired(&a, 1, 0, 1, token);
    CHECK(!strcmp(token, "abababababababababababababababab"));
    CHECK(!strcmp(a.code, "000007"));
}

/* --- Waits --- */

static void lockouts(void)
{
    portal_auth_t a;
    fresh(&a);
    char token[33];
    uint32_t wait, now = 1000;
    const uint32_t ip = 0xc0a80105;

    CHECK_EQ(pair(&a, ip, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(pair(&a, ip, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(portal_auth_wait(&a, ip, now), 0);
    CHECK_EQ(pair(&a, ip, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(portal_auth_wait(&a, ip, now), 30);

    /* While locked even the right code is not looked at, and nothing is counted. */
    CHECK_EQ(pair(&a, ip, a.code, now + 10, 1, token, &wait), PORTAL_LOCKED);
    CHECK_EQ(wait, 20);
    CHECK_EQ(pair(&a, ip, wrong(&a), now + 29, 1, token, &wait), PORTAL_LOCKED);
    CHECK_EQ(wait, 1);
    CHECK_EQ(portal_auth_wait(&a, ip + 1, now + 10), 0); /* Others are not. */

    /* Every further wrong code doubles the wait, up to 15 min. */
    static const uint32_t waits[] = {60, 120, 240, 480, 900, 900, 900};
    now += 30;
    for (int i = 0; i < 7; i++) {
        CHECK_EQ(portal_auth_wait(&a, ip, now), 0);
        CHECK_EQ(pair(&a, ip, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
        CHECK_EQ(portal_auth_wait(&a, ip, now), waits[i]);
        now += waits[i];
    }

    /* The right code clears the address: three more wrong ones are needed for a lock. */
    char code[7];
    memcpy(code, a.code, 7);
    CHECK_EQ(pair(&a, ip, code, now, 1, token, &wait), PORTAL_PAIRED);
    CHECK_EQ(pair(&a, ip, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(pair(&a, ip, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(portal_auth_wait(&a, ip, now), 0);
    CHECK_EQ(pair(&a, ip, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(portal_auth_wait(&a, ip, now), 30);

    /* Codes of other forms are wrong codes too. */
    fresh(&a);
    static const char *const odd[] = {"", "12345", "1234567", "12345a", "-12345"};
    for (int i = 0; i < 3; i++)
        CHECK_EQ(pair(&a, ip, odd[i], now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(portal_auth_wait(&a, ip, now), 30);
    CHECK_EQ(portal_auth_pair(&a, ip + 1, NULL, 0, now, 1, NULL, 0, token, &wait),
             PORTAL_WRONG_CODE);
    CHECK_EQ(pair(&a, ip + 1, odd[3], now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(pair(&a, ip + 1, odd[4], now, 1, token, &wait), PORTAL_WRONG_CODE);

    /* A code with the right digits and more after them. */
    char longer[8];
    memcpy(longer, a.code, 6);
    memcpy(longer + 6, "0", 2);
    CHECK_EQ(pair(&a, ip + 2, longer, now, 1, token, &wait), PORTAL_WRONG_CODE);
}

static void global_limit(void)
{
    portal_auth_t a;
    fresh(&a);
    char token[33];
    uint32_t wait, now = 500;

    /* Ten wrong codes from ten addresses within a minute. */
    for (uint32_t i = 0; i < 10; i++)
        CHECK_EQ(pair(&a, 100 + i, wrong(&a), now + i, 1, token, &wait), PORTAL_WRONG_CODE);
    /* Then every address waits until the minute that began with the first is over. */
    CHECK_EQ(portal_auth_wait(&a, 999, now + 20), 40);
    CHECK_EQ(pair(&a, 999, a.code, now + 20, 1, token, &wait), PORTAL_LOCKED);
    CHECK_EQ(wait, 40);
    CHECK_EQ(pair(&a, 100, a.code, now + 59, 1, token, &wait), PORTAL_LOCKED);
    CHECK_EQ(wait, 1);
    CHECK_EQ(a.minute_wrong, 10); /* Refused codes are not counted. */
    CHECK_EQ(portal_auth_wait(&a, 999, now + 60), 0);
    char code[7];
    memcpy(code, a.code, 7);
    CHECK_EQ(pair(&a, 999, code, now + 60, 1, token, &wait), PORTAL_PAIRED);

    /* An address's own lock outlasts the limit, and the longer of the two is what it hears. */
    fresh(&a);
    for (int i = 0; i < 3; i++)
        pair(&a, 7, wrong(&a), now, 1, token, &wait);
    for (uint32_t i = 0; i < 7; i++)
        pair(&a, 200 + i, wrong(&a), now + 1, 1, token, &wait);
    CHECK_EQ(portal_auth_wait(&a, 7, now + 2), 58);
    CHECK_EQ(portal_auth_wait(&a, 8, now + 2), 58);
    CHECK_EQ(portal_auth_wait(&a, 7, now + 60), 0);

    /* Codes spread over more than a minute never meet the limit. */
    fresh(&a);
    for (uint32_t i = 0; i < 40; i++) {
        CHECK_EQ(pair(&a, 300 + i, wrong(&a), now + i * 7, 1, token, &wait), PORTAL_WRONG_CODE);
        CHECK_EQ(portal_auth_wait(&a, 9999, now + i * 7), 0);
    }
}

static portal_address_t *entry(portal_auth_t *a, uint32_t address)
{
    for (int i = 0; i < PORTAL_ADDRESSES; i++)
        if (a->addresses[i].on && a->addresses[i].address == address)
            return &a->addresses[i];
    return NULL;
}

static void address_table(void)
{
    portal_auth_t a;
    fresh(&a);
    char token[33];
    uint32_t wait, now = 0;

    /* Sixteen addresses with two wrong codes each, spread out so that the limit for everyone never
     * holds. */
    for (uint32_t i = 0; i < 16; i++) {
        for (int k = 0; k < 2; k++, now += 7)
            CHECK_EQ(pair(&a, 1000 + i, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    }
    /* The first one locks itself now. Had it been seen longest ago, it would still stay. */
    CHECK_EQ(pair(&a, 1000, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    entry(&a, 1000)->seen = 0;
    CHECK_EQ(portal_auth_wait(&a, 1000, now), 30);

    /* So a seventeenth takes the place of 1001, seen longest ago of those not locked. */
    CHECK_EQ(pair(&a, 2000, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK(!entry(&a, 1001));
    CHECK(entry(&a, 1000) && entry(&a, 2000));
    CHECK_EQ(portal_auth_wait(&a, 1000, now), 30);
    now += 30;
    /* 1002 kept its two wrong codes: one more locks it. 1001 starts from nothing. */
    CHECK_EQ(pair(&a, 1002, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(portal_auth_wait(&a, 1002, now), 30);
    now += 7;
    CHECK_EQ(pair(&a, 1001, wrong(&a), now, 1, token, &wait), PORTAL_WRONG_CODE);
    CHECK_EQ(portal_auth_wait(&a, 1001, now), 0);
    /* 1000 made room for it: seen longest ago, and its lock is over. */
    CHECK(!entry(&a, 1000));

    /* A new attempt makes an address recent again. */
    fresh(&a);
    now = 0;
    for (uint32_t i = 0; i < 16; i++, now += 7)
        pair(&a, 1000 + i, wrong(&a), now, 1, token, &wait);
    pair(&a, 1000, wrong(&a), now, 1, token, &wait);
    now += 7;
    pair(&a, 3000, wrong(&a), now, 1, token, &wait);
    CHECK(entry(&a, 1000) && entry(&a, 3000));
    CHECK(!entry(&a, 1001));

    /* All sixteen locked: the one seen longest ago goes. */
    fresh(&a);
    for (uint32_t i = 0; i < 16; i++)
        a.addresses[i] = (portal_address_t){
            .on = true, .wrong = 5, .address = 1000 + i, .seen = 100 + (i + 5) % 16, .until = 900};
    pair(&a, 4000, wrong(&a), 200, 1, token, &wait);
    CHECK(!entry(&a, 1011));
    CHECK(entry(&a, 4000));
    for (uint32_t i = 0; i < 16; i++)
        CHECK(i == 11 || portal_auth_wait(&a, 1000 + i, 200) == 700);
}

/* --- Sessions --- */

static void sessions(void)
{
    portal_auth_t a;
    fresh(&a);
    char token[33];
    int s = paired(&a, 1, 0, 100, token);
    CHECK(s >= 0);
    CHECK_EQ(strlen(token), 32);
    for (int i = 0; i < 32; i++)
        CHECK((token[i] >= '0' && token[i] <= '9') || (token[i] >= 'a' && token[i] <= 'f'));
    CHECK(!strcmp(a.sessions[s].name, "Chrome on Mac"));
    CHECK_EQ(a.sessions[s].made, 100);
    CHECK(a.changed);

    /* The token is not kept, neither as text nor as the random bytes it came from. */
    uint8_t raw[16];
    for (int i = 0; i < 16; i++) {
        unsigned v;
        sscanf(token + 2 * i, "%2x", &v);
        raw[i] = (uint8_t)v;
    }
    uint8_t blob[PORTAL_BLOB_SIZE];
    portal_auth_save(&a, blob);
    CHECK(!a.changed);
    CHECK(!contains(&a, sizeof a, token, 32));
    CHECK(!contains(&a, sizeof a, raw, 16));
    CHECK(!contains(blob, sizeof blob, token, 32));
    CHECK(!contains(blob, sizeof blob, raw, 16));
    uint8_t digest[32];
    sha256(&dev, token, 32, digest);
    CHECK(!memcmp(a.sessions[s].hash, digest, 32));

    /* Other tokens and other forms of this one find nothing. */
    char other[33];
    memcpy(other, token, 33);
    other[5] = other[5] == 'a' ? 'b' : 'a';
    CHECK_EQ(portal_auth_find(&a, other, 32, 100), -1);
    char upper[33];
    memcpy(upper, token, 33);
    for (int i = 0; i < 32; i++)
        if (upper[i] >= 'a')
            upper[i] = (char)(upper[i] - 32);
    if (strcmp(upper, token))
        CHECK_EQ(portal_auth_find(&a, upper, 32, 100), -1);
    CHECK_EQ(portal_auth_find(&a, token, 31, 100), -1);
    CHECK_EQ(portal_auth_find(&a, NULL, 0, 100), -1);
    CHECK_EQ(portal_auth_find(&a, "", 0, 100), -1);
    CHECK_EQ(portal_auth_find(&a, token, 32, 100), s);

    /* Unused for 90 days it is gone; used, it lasts. */
    CHECK_EQ(portal_auth_find(&a, token, 32, 189), s);
    CHECK_EQ(a.sessions[s].used, 189);
    CHECK_EQ(portal_auth_find(&a, token, 32, 278), s);
    portal_auth_save(&a, blob);
    CHECK_EQ(portal_auth_find(&a, token, 32, 278), s);
    CHECK(!a.changed); /* The same day again is nothing to store. */
    CHECK_EQ(portal_auth_find(&a, token, 32, 278 + 90), -1);
    CHECK(!a.sessions[s].on);
    CHECK(a.changed);

    /* A clock that goes back neither ends nor renews a session. */
    fresh(&a);
    s = paired(&a, 1, 0, 500, token);
    CHECK_EQ(portal_auth_find(&a, token, 32, 400), s);
    CHECK_EQ(a.sessions[s].used, 500);
    CHECK_EQ(portal_auth_find(&a, token, 32, 589), s);

    /* Made without a clock: its days start on the first known day. */
    fresh(&a);
    s = paired(&a, 1, 0, 0, token);
    CHECK_EQ(a.sessions[s].used, 0);
    CHECK_EQ(portal_auth_find(&a, token, 32, 0), s);
    portal_auth_expire(&a, 0);
    CHECK(a.sessions[s].on);
    CHECK_EQ(portal_auth_find(&a, token, 32, 20000), s);
    CHECK_EQ(a.sessions[s].used, 20000);
    CHECK_EQ(portal_auth_find(&a, token, 32, 20089), s);
    CHECK_EQ(portal_auth_find(&a, token, 32, 20179), -1);

    /* Logging out ends one session; logging out of all ends all. */
    fresh(&a);
    char tokens[3][33];
    int ids[3];
    for (int i = 0; i < 3; i++)
        ids[i] = paired(&a, 1, 0, 10, tokens[i]);
    portal_auth_logout(&a, ids[1]);
    CHECK_EQ(portal_auth_find(&a, tokens[1], 32, 10), -1);
    CHECK_EQ(portal_auth_find(&a, tokens[0], 32, 10), ids[0]);
    portal_auth_logout(&a, -1);
    portal_auth_logout(&a, PORTAL_SESSIONS);
    portal_auth_logout_all(&a);
    for (int i = 0; i < 3; i++)
        CHECK_EQ(portal_auth_find(&a, tokens[i], 32, 10), -1);
    for (int i = 0; i < PORTAL_SESSIONS; i++)
        CHECK(!a.sessions[i].on);
}

static void replacement(void)
{
    portal_auth_t a;
    fresh(&a);
    char tokens[10][33];
    int ids[10];
    /* Eight sessions made on days 1 to 8, then the second one used on day 20. */
    for (int i = 0; i < 8; i++)
        ids[i] = paired(&a, 1, 0, (uint16_t)(1 + i), tokens[i]);
    for (int i = 0; i < 8; i++)
        for (int k = 0; k < i; k++)
            CHECK(ids[i] != ids[k]);
    CHECK_EQ(portal_auth_find(&a, tokens[1], 32, 20), ids[1]);
    CHECK_EQ(portal_auth_find(&a, tokens[0], 32, 20), ids[0]);
    /* The ninth takes the place of the one used longest ago, made on day 3. */
    ids[8] = paired(&a, 1, 0, 21, tokens[8]);
    CHECK_EQ(ids[8], ids[2]);
    CHECK_EQ(portal_auth_find(&a, tokens[2], 32, 21), -1);
    for (int i = 0; i < 9; i++)
        if (i != 2)
            CHECK_EQ(portal_auth_find(&a, tokens[i], 32, 21), ids[i]);

    /* All used on the same day: the order they were used in decides. */
    fresh(&a);
    for (int i = 0; i < 8; i++)
        ids[i] = paired(&a, 1, 0, 50, tokens[i]);
    static const int order[] = {3, 0, 7, 1, 2, 4, 6, 5};
    for (int i = 0; i < 8; i++)
        CHECK_EQ(portal_auth_find(&a, tokens[order[i]], 32, 50), ids[order[i]]);
    ids[8] = paired(&a, 1, 0, 50, tokens[8]);
    CHECK_EQ(ids[8], ids[3]);
    ids[9] = paired(&a, 1, 0, 50, tokens[9]);
    CHECK_EQ(ids[9], ids[0]);

    /* A session that expired is gone before the ninth looks for room. */
    fresh(&a);
    for (int i = 0; i < 8; i++)
        ids[i] = paired(&a, 1, 0, 10, tokens[i]);
    for (int i = 1; i < 8; i++)
        CHECK_EQ(portal_auth_find(&a, tokens[i], 32, 95), ids[i]);
    ids[8] = paired(&a, 1, 0, 100, tokens[8]);
    CHECK_EQ(ids[8], ids[0]);
    CHECK_EQ(portal_auth_find(&a, tokens[0], 32, 100), -1);
}

/* --- The blob --- */

static uint32_t crc(const uint8_t *p, size_t size)
{
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < size; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = c & 1 ? c >> 1 ^ 0xedb88320u : c >> 1;
    }
    return ~c;
}

static void seal(uint8_t *blob)
{
    uint32_t c = crc(blob, PORTAL_BLOB_SIZE - 4);
    for (int k = 0; k < 4; k++)
        blob[PORTAL_BLOB_SIZE - 4 + k] = (uint8_t)(c >> 8 * k);
}

static void blobs(void)
{
    CHECK_EQ(PORTAL_BLOB_SIZE, 557);
    portal_auth_t a, b;
    fresh(&a);
    char tokens[5][33];
    int ids[5];
    for (int i = 0; i < 5; i++)
        ids[i] = paired(&a, 1, 0, (uint16_t)(300 + i), tokens[i]);
    portal_auth_logout(&a, ids[2]);
    static const char agent[] =
        "Mozilla/5.0 (X11; Linux x86_64; rv:133.0) Gecko/20100101 Firefox/133.0";
    char token[33];
    uint32_t wait;
    char code[7];
    memcpy(code, a.code, 7);
    CHECK_EQ(portal_auth_pair(&a, 2, code, 6, 0, 305, agent, strlen(agent), token, &wait),
             PORTAL_PAIRED);
    uint8_t blob[PORTAL_BLOB_SIZE];
    portal_auth_save(&a, blob);
    CHECK_EQ(blob[0], PORTAL_BLOB_VERSION);

    fresh(&b);
    CHECK(portal_auth_load(&b, blob, sizeof blob));
    CHECK(!b.changed);
    for (int i = 0; i < PORTAL_SESSIONS; i++) {
        CHECK_EQ(b.sessions[i].on, a.sessions[i].on);
        CHECK(!memcmp(b.sessions[i].hash, a.sessions[i].hash, 32));
        CHECK(!strcmp(b.sessions[i].name, a.sessions[i].name));
        CHECK_EQ(b.sessions[i].made, a.sessions[i].made);
        CHECK_EQ(b.sessions[i].used, a.sessions[i].used);
    }
    for (int i = 0; i < 5; i++)
        CHECK_EQ(portal_auth_find(&b, tokens[i], 32, 306), i == 2 ? -1 : ids[i]);
    int s = portal_auth_find(&b, token, 32, 306);
    CHECK(s >= 0 && !strcmp(b.sessions[s].name, "Firefox on Linux"));
    uint8_t again[PORTAL_BLOB_SIZE];
    portal_auth_save(&b, again);
    portal_auth_save(&a, blob);
    /* The same sessions give the same bytes; only the days of use differ here. */
    CHECK(!memcmp(blob, again, 1 + 65));

    /* Any one byte changed, any length other than the right one: refused, and nothing loaded. */
    for (size_t i = 0; i < sizeof blob; i++) {
        for (int bit = 0; bit < 8; bit++) {
            uint8_t bad[PORTAL_BLOB_SIZE];
            memcpy(bad, blob, sizeof bad);
            bad[i] ^= (uint8_t)(1u << bit);
            CHECK(!portal_auth_load(&b, bad, sizeof bad));
            for (int k = 0; k < PORTAL_SESSIONS; k++)
                CHECK(!b.sessions[k].on);
        }
    }
    CHECK(!portal_auth_load(&b, blob, sizeof blob - 1));
    CHECK(!portal_auth_load(&b, NULL, 0));
    uint8_t longer[PORTAL_BLOB_SIZE + 1] = {0};
    memcpy(longer, blob, sizeof blob);
    CHECK(!portal_auth_load(&b, longer, sizeof longer));

    /* A right checksum does not make the rest right. */
    uint8_t bad[PORTAL_BLOB_SIZE];
    struct {
        size_t at;
        uint8_t value;
    } const changes[] = {
        {0, 2},                                      /* Another version. */
        {1, 2},                                      /* On is 0 or 1. */
        {1 + 33 + 31, 'x'},                          /* A name without its zero. */
        {1 + 33, 0},                                 /* An empty name. */
        {1 + 33 + 3, 0x07},                          /* A control byte in a name. */
        {1 + 33 + 3, 0xc3},                          /* Not ASCII. */
        {1 + 6 * PORTAL_BLOB_SESSION + 5, 1},       /* A session that is off but has a hash, */
        {1 + 6 * PORTAL_BLOB_SESSION + 33, 'q'},    /* or a name. */
    };
    CHECK(a.sessions[0].on && !a.sessions[6].on);
    for (size_t i = 0; i < sizeof changes / sizeof *changes; i++) {
        memcpy(bad, blob, sizeof bad);
        bad[changes[i].at] = changes[i].value;
        seal(bad);
        CHECK(!portal_auth_load(&b, bad, sizeof bad));
    }
    /* Bytes after a name's zero. */
    memcpy(bad, blob, sizeof bad);
    bad[1 + 33 + strlen(a.sessions[0].name) + 1] = 'x';
    seal(bad);
    CHECK(!portal_auth_load(&b, bad, sizeof bad));
    /* And the untouched one sealed again still loads. */
    memcpy(bad, blob, sizeof bad);
    seal(bad);
    CHECK(portal_auth_load(&b, bad, sizeof bad));

    /* No sessions at all is a blob as well. */
    fresh(&a);
    portal_auth_save(&a, blob);
    CHECK(portal_auth_load(&b, blob, sizeof blob));
}

/* --- Names --- */

static void names(void)
{
    static const struct {
        const char *agent, *name;
    } cases[] = {
        {"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) "
         "Chrome/131.0.0.0 Safari/537.36",
         "Chrome on Mac"},
        {"Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:133.0) Gecko/20100101 Firefox/133.0",
         "Firefox on Windows"},
        {"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
         "Chrome/131.0.0.0 Safari/537.36 Edg/131.0.0.0",
         "Edge on Windows"},
        {"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) "
         "Version/18.1 Safari/605.1.15",
         "Safari on Mac"},
        {"Mozilla/5.0 (iPhone; CPU iPhone OS 18_1 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like "
         "Gecko) Version/18.1 Mobile/15E148 Safari/604.1",
         "Safari on iPhone"},
        {"Mozilla/5.0 (iPhone; CPU iPhone OS 18_1 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like "
         "Gecko) CriOS/131.0.6778.73 Mobile/15E148 Safari/604.1",
         "Chrome on iPhone"},
        {"Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) "
         "Chrome/131.0.0.0 Mobile Safari/537.36",
         "Chrome on Android"},
        {"Mozilla/5.0 (Linux; Android 14; SM-S918B) AppleWebKit/537.36 (KHTML, like Gecko) "
         "SamsungBrowser/26.0 Chrome/122.0.0.0 Mobile Safari/537.36",
         "Samsung Internet on Android"},
        {"Mozilla/5.0 (X11; CrOS x86_64 14541.0.0) AppleWebKit/537.36 (KHTML, like Gecko) "
         "Chrome/131.0.0.0 Safari/537.36 OPR/115.0.0.0",
         "Opera on ChromeOS"},
        {"Mozilla/5.0 (X11; Linux x86_64; rv:133.0) Gecko/20100101 Firefox/133.0",
         "Firefox on Linux"},
        {"sumi/0.1.0-alpha.3", "sumi"},
        {"sumi", "sumi"},
        {"sumitomo/1.0", "Browser"},
        {"curl/8.7.1", "Browser"},
        {"", "Browser"},
        {"Windows", "Browser on Windows"},
    };
    char out[PORTAL_NAME_MAX + 1];
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        portal_device_name(cases[i].agent, strlen(cases[i].agent), out);
        if (strcmp(out, cases[i].name))
            printf("%s\n  gives %s, want %s\n", cases[i].agent, out, cases[i].name);
        CHECK(!strcmp(out, cases[i].name));
    }
    portal_device_name(NULL, 99, out);
    CHECK(!strcmp(out, "Browser"));

    /* Only what is inside the given length counts, zeros included. */
    static const char cut[] = "Mozilla/5.0 (Windows NT 10.0)\0 Firefox/1";
    portal_device_name(cut, sizeof cut - 1, out);
    CHECK(!strcmp(out, "Firefox on Windows"));
    portal_device_name(cut, 12, out);
    CHECK(!strcmp(out, "Browser"));

    /* Any bytes at all give a short name of printable characters. */
    uint64_t state = 12345;
    uint8_t agent[600];
    for (int round = 0; round < 3000; round++) {
        size_t n = (size_t)(state % sizeof agent);
        for (size_t i = 0; i < n; i++) {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            agent[i] = (uint8_t)state;
            /* Now and then a word that means something. */
            if (state % 97 == 0 && i + 8 < n) {
                memcpy(agent + i, state & 1 ? "Firefox/" : "Android;", 8);
                i += 7;
            }
        }
        memset(out, 0x55, sizeof out);
        portal_device_name((const char *)agent, n, out);
        size_t len = strnlen(out, sizeof out);
        CHECK(len > 0 && len <= PORTAL_NAME_MAX);
        for (size_t i = 0; i < len; i++)
            CHECK(out[i] >= 0x20 && out[i] < 0x7f);
        state += (uint64_t)round * 7919;
    }
}

int main(void)
{
    codes();
    lockouts();
    global_limit();
    address_table();
    sessions();
    replacement();
    blobs();
    names();
    TEST_END();
}
