/* IEEE 802.11-2020 12.4.4.2 and 12.4.5. Hunting and pecking runs all of
 * its rounds and keeps the first point with masks; hash-to-element has no
 * search at all. Nothing in this file branches on the password, on a
 * value derived from it or on our secrets, except that a failed check
 * ends the exchange. */
#include "sae.h"
#include "wpa3.h"
#include <string.h>

/* Two rounds of the map for the two halves of PT. */
static const char *const labels[2] = {"SAE Hash to Element u1 P1", "SAE Hash to Element u2 P2"};

static void hash_begin(wifi_hmac256_t *h, const wifi_sae_t *s)
{
    wifi_hmac256_begin(h, s->macs, sizeof s->macs);
}

/* One candidate of hunting and pecking (12.4.4.2.2). */
static void hunt(wifi_sae_t *s, uint8_t seed[32])
{
    static const uint8_t prime[32] = {
        0xff, 0xff, 0xff, 0xff, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    uint8_t value[32], counter = s->round + 1;
    wifi_hmac256_t h;
    hash_begin(&h, s);
    wifi_hmac256_add(&h, s->password, strlen(s->password));
    wifi_hmac256_add(&h, &counter, 1);
    wifi_hmac256_end(&h, seed);
    wifi_kdf(seed, "SAE Hunting and Pecking", prime, sizeof prime, value, sizeof value);
    ec_lift_start(&s->map, value);
    wifi_wipe(value, sizeof value);
}

/* HKDF-Expand (RFC 5869) of 48 octets, then the map (12.4.4.2.3). */
static void spread(wifi_sae_t *s)
{
    const char *label = labels[s->round];
    uint8_t value[64], counter = 1;
    for (; counter < 3; ++counter) {
        wifi_hmac256_t h;
        wifi_hmac256_begin(&h, s->seed, 32);
        if (counter == 2)
            wifi_hmac256_add(&h, value, 32);
        wifi_hmac256_add(&h, label, strlen(label));
        wifi_hmac256_add(&h, &counter, 1);
        wifi_hmac256_end(&h, value + 32 * (counter - 1));
    }
    ec_map_start(&s->map, value);
    wifi_wipe(value, sizeof value);
}

bool wifi_sae_begin(wifi_sae_t *s, const char *password, const uint8_t *ssid, unsigned ssid_size,
                    const uint8_t own[6], const uint8_t peer[6], bool h2e, const uint8_t seed[64])
{
    static const uint8_t one[32] = {[31] = 1};
    wifi_wipe(s, sizeof *s);
    /* Both secrets and their sum must be above one (12.4.5.2). */
    memcpy(s->rand, seed, 32);
    memcpy(s->mask, seed + 32, 32);
    bool ok = ec_scalar_ok(&ec_p256, s->rand) && ec_scalar_ok(&ec_p256, s->mask);
    if (ok) {
        ec_scalar_add(s->own, s->rand, s->mask);
        ok = !wifi_equal(s->rand, one, 32) && !wifi_equal(s->mask, one, 32) &&
             ec_scalar_ok(&ec_p256, s->own) && !wifi_equal(s->own, one, 32);
    }
    if (!ok) {
        wifi_wipe(s, sizeof *s);
        return false;
    }
    bool greater = memcmp(own, peer, 6) > 0;
    memcpy(s->macs, greater ? own : peer, 6);
    memcpy(s->macs + 6, greater ? peer : own, 6);
    s->password = password;
    s->h2e = h2e;
    s->stage = WIFI_SAE_ELEMENT;
    if (h2e) {
        wifi_hmac256_t h;
        wifi_hmac256_begin(&h, ssid, ssid_size);
        wifi_hmac256_add(&h, password, strlen(password));
        wifi_hmac256_end(&h, s->seed);
        spread(s);
    } else {
        hunt(s, s->seed);
        s->odd = s->seed[31] & 1;
    }
    return true;
}

/* PWE = val * PT, val from the addresses. */
static void bind(wifi_sae_t *s)
{
    static const uint8_t zero[32];
    uint8_t value[32];
    wifi_hmac256_t h;
    wifi_hmac256_begin(&h, zero, 32);
    wifi_hmac256_add(&h, s->macs, sizeof s->macs);
    wifi_hmac256_end(&h, value);
    ec_scalar_fold(value);
    ec_point_t pt = s->pwe;
    ec_mul_start(&s->job, &ec_p256, value, &pt);
    wifi_wipe(&pt, sizeof pt);
}

static void own_element(wifi_sae_t *s)
{
    ec_mul_start(&s->job, &ec_p256, s->mask, &s->pwe);
    s->stage = WIFI_SAE_OWN;
}

static void fail(wifi_sae_t *s)
{
    wifi_wipe(s, sizeof *s);
    s->stage = WIFI_SAE_FAILED;
}

/* A candidate is ready. */
static void element(wifi_sae_t *s)
{
    ec_point_t p;
    if (s->h2e) {
        if (s->round == 2) {
            uint8_t bytes[65];
            if (ec_mul_result(&s->job, bytes) && ec_point_read(&ec_p256, &s->pwe, bytes, 65))
                own_element(s);
            else
                fail(s);
            wifi_wipe(bytes, sizeof bytes);
            return;
        }
        ec_map_result(&s->map, &p);
        if (s->round)
            ec_add(&ec_p256, &s->pwe, &s->pwe, &p);
        else
            s->pwe = p;
        if (++s->round == 2)
            bind(s);
        else
            spread(s);
    } else {
        uint32_t good = ec_lift_result(&s->map, s->odd, &p) & ~s->found;
        ec_point_choose(&s->pwe, &p, good);
        s->found |= good;
        if (++s->round < WIFI_SAE_ROUNDS) {
            uint8_t seed[32];
            hunt(s, seed);
            s->odd = seed[31] & 1;
            wifi_wipe(seed, sizeof seed);
        } else if (s->found) {
            own_element(s);
        } else {
            fail(s); /* About one password in 2^40. */
        }
    }
    wifi_wipe(&p, sizeof p);
}

/* K is ready: its x-coordinate makes every key (12.4.5.4). */
static void keys(wifi_sae_t *s, const uint8_t k[32])
{
    static const uint8_t zero[32];
    uint8_t seed[32], sum[32], out[64];
    wifi_hmac256_t h;
    wifi_hmac256_begin(&h, zero, 32); /* The salt without rejected groups. */
    wifi_hmac256_add(&h, k, 32);
    wifi_hmac256_end(&h, seed);
    ec_scalar_add(sum, s->own, s->peer);
    wifi_kdf(seed, "SAE KCK and PMK", sum, 32, out, 64);
    memcpy(s->kck, out, 32);
    memcpy(s->pmk, out + 32, 32);
    memcpy(s->pmkid, sum, 16);
    wifi_wipe(seed, sizeof seed);
    wifi_wipe(out, sizeof out);
}

bool wifi_sae_step(wifi_sae_t *s, unsigned budget)
{
    if (s->stage == WIFI_SAE_ELEMENT) {
        bool map = !s->h2e || s->round < 2;
        if (map ? ec_map_step(&s->map, budget) : ec_step(&s->job, budget))
            element(s);
        return s->stage == WIFI_SAE_FAILED;
    }
    if (s->stage != WIFI_SAE_OWN && s->stage != WIFI_SAE_FIRST && s->stage != WIFI_SAE_SECOND)
        return true;
    if (!ec_step(&s->job, budget))
        return false;
    uint8_t bytes[65];
    ec_point_t p, q;
    bool ok = ec_mul_result(&s->job, bytes);
    if (!ok) {
        fail(s);
    } else if (s->stage == WIFI_SAE_OWN) {
        ec_negate(bytes);
        memcpy(s->own + 32, bytes + 1, 64);
        wifi_wipe(s->mask, sizeof s->mask);
        s->password = NULL;
        s->stage = WIFI_SAE_COMMITTED;
    } else if (s->stage == WIFI_SAE_FIRST) {
        /* K = rand * (scalar * PWE + element) */
        ok = ec_point_read(&ec_p256, &p, bytes, 65);
        memcpy(bytes + 1, s->peer + 32, 64);
        ok = ok && ec_point_read(&ec_p256, &q, bytes, 65);
        if (ok) {
            ec_add(&ec_p256, &p, &p, &q);
            ec_mul_start(&s->job, &ec_p256, s->rand, &p);
            s->stage = WIFI_SAE_SECOND;
        } else {
            fail(s);
        }
        wifi_wipe(&p, sizeof p);
    } else {
        keys(s, bytes + 1);
        wifi_wipe(s->rand, sizeof s->rand);
        wifi_wipe(&s->pwe, sizeof s->pwe);
        s->stage = WIFI_SAE_CONFIRMED;
    }
    wifi_wipe(bytes, sizeof bytes);
    return s->stage != WIFI_SAE_SECOND;
}

bool wifi_sae_peer(wifi_sae_t *s, const uint8_t commit[WIFI_SAE_COMMIT])
{
    static const uint8_t one[32] = {[31] = 1};
    uint8_t bytes[65];
    ec_point_t p;
    /* Either half of our own commit is enough to call it a reflection. */
    if (s->stage != WIFI_SAE_COMMITTED || !memcmp(commit, s->own, 32) ||
        !memcmp(commit + 32, s->own + 32, 64) || !memcmp(commit, one, 32) ||
        !ec_scalar_ok(&ec_p256, commit))
        return false;
    bytes[0] = 4;
    memcpy(bytes + 1, commit + 32, 64);
    if (!ec_point_read(&ec_p256, &p, bytes, 65))
        return false;
    memcpy(s->peer, commit, WIFI_SAE_COMMIT);
    ec_mul_start(&s->job, &ec_p256, s->peer, &s->pwe);
    s->stage = WIFI_SAE_FIRST;
    return true;
}

static void tag(const wifi_sae_t *s, const uint8_t counter[2], const uint8_t *from, const uint8_t *to,
                uint8_t out[32])
{
    wifi_hmac256_t h;
    wifi_hmac256_begin(&h, s->kck, 32);
    wifi_hmac256_add(&h, counter, 2);
    wifi_hmac256_add(&h, from, WIFI_SAE_COMMIT);
    wifi_hmac256_add(&h, to, WIFI_SAE_COMMIT);
    wifi_hmac256_end(&h, out);
}

void wifi_sae_confirm(wifi_sae_t *s, uint8_t out[WIFI_SAE_CONFIRM])
{
    if (s->sent < UINT16_MAX)
        ++s->sent;
    out[0] = (uint8_t)s->sent;
    out[1] = (uint8_t)(s->sent >> 8);
    tag(s, out, s->own, s->peer, out + 2);
}

bool wifi_sae_verify(wifi_sae_t *s, const uint8_t confirm[WIFI_SAE_CONFIRM])
{
    uint8_t want[32];
    if (s->stage != WIFI_SAE_CONFIRMED)
        return false;
    tag(s, confirm, s->peer, s->own, want);
    bool ok = wifi_equal(want, confirm + 2, 32);
    wifi_wipe(want, sizeof want);
    if (ok)
        s->stage = WIFI_SAE_ACCEPTED;
    return ok;
}
