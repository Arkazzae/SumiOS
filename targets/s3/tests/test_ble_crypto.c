/* Published vectors: RFC 4493 for AES-CMAC, and for the Security
 * Manager the sample data of Bluetooth Core Specification Vol 3 Part H:
 * the c1 and s1 examples of 2.2.3 and 2.2.4, Appendix D for f4, f5, f6,
 * g2 and ah, and the debug key pair of 2.3.5.6.1 through the P-256
 * adapter. The specification prints values most significant octet
 * first; they are reversed here into the order the functions take. */
#include "test.h"
#include "../ble/crypto.h"
#include "../ble/p256.h"
#include <stdbool.h>
#include <string.h>

/* Hex text, most significant first, into least significant first. */
static unsigned le(const char *text, uint8_t *out)
{
    uint8_t tmp[128];
    unsigned n = 0;
    for (; text[0]; ) {
        if (text[0] == ' ') {
            ++text;
            continue;
        }
        unsigned v;
        sscanf(text, "%2x", &v);
        tmp[n++] = (uint8_t)v;
        text += 2;
    }
    for (unsigned i = 0; i < n; ++i)
        out[i] = tmp[n - 1 - i];
    return n;
}

static unsigned be(const char *text, uint8_t *out)
{
    unsigned n = le(text, out);
    for (unsigned i = 0; i < n / 2; ++i) {
        uint8_t t = out[i];
        out[i] = out[n - 1 - i];
        out[n - 1 - i] = t;
    }
    return n;
}

static bool same_le(const uint8_t *got, const char *want)
{
    uint8_t w[128];
    unsigned n = le(want, w);
    if (!memcmp(got, w, n))
        return true;
    printf("got ");
    for (unsigned i = n; i--;)
        printf("%02x", got[i]);
    printf("\n");
    return false;
}

static bool same_be(const uint8_t *got, const char *want)
{
    uint8_t w[128];
    unsigned n = be(want, w);
    if (!memcmp(got, w, n))
        return true;
    printf("got ");
    for (unsigned i = 0; i < n; ++i)
        printf("%02x", got[i]);
    printf("\n");
    return false;
}

static void cmac(void)
{
    uint8_t k[16], m[64], t[16];
    be("2b7e151628aed2a6abf7158809cf4f3c", k);
    be("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
       "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710", m);
    ble_cmac(k, m, 0, t);
    CHECK(same_be(t, "bb1d6929e95937287fa37d129b756746"));
    ble_cmac(k, m, 16, t);
    CHECK(same_be(t, "070a16b46b4d4144f79bdd9dd04a287c"));
    ble_cmac(k, m, 40, t);
    CHECK(same_be(t, "dfa66747de9ae63030ca32611497c827"));
    ble_cmac(k, m, 64, t);
    CHECK(same_be(t, "51f0bebf7e3b9d92fc49741779363cfe"));
}

static void legacy(void)
{
    /* Part H 2.2.3 and 2.2.4. */
    uint8_t k[16] = {0}, r[16], preq[7], pres[7], ia[6], ra[6], out[16];
    le("5783d52156ad6f0e6388274ec6702ee0", r);
    le("07071000000101", preq);
    le("05000800000302", pres);
    le("a1a2a3a4a5a6", ia);
    le("b1b2b3b4b5b6", ra);
    ble_c1(k, r, preq, pres, 1, ia, 0, ra, out);
    CHECK(same_le(out, "1e1e3fef878988ead2a74dc5bef13b86"));
    uint8_t r1[16], r2[16];
    le("000f0e0d0c0b0a091122334455667788", r1);
    le("010203040506070899aabbccddeeff00", r2);
    ble_s1(k, r1, r2, out);
    CHECK(same_le(out, "9a1fe1f0e8b0f49b5b4216ae796da062"));
}

static void secure(void)
{
    uint8_t u[32], v[32], x[16], y[16], out[16];
    /* Appendix D: f4. */
    le("20b003d2f297be2c5e2c83a7e9f9a5b9eff49111acf4fddbcc0301480e359de6", u);
    le("55188b3d32f6bb9a900afcfbeed4e72a59cb9ac2f19d7cfb6b4fdd49f47fc5fd", v);
    le("d5cb8454d177733effffb2ec712baeab", x);
    ble_f4(u, v, x, 0, out);
    CHECK(same_le(out, "f2c916f107a9bd1cf1eda1bea974872d"));
    /* Appendix D: f5. */
    uint8_t w[32], n1[16], n2[16], a1[7], a2[7], mackey[16], ltk[16];
    le("ec0234a357c8ad05341010a60a397d9b99796b13b4f866f1868d34f373bfa698", w);
    le("d5cb8454d177733effffb2ec712baeab", n1);
    le("a6e8e7cc25a75f6e216583f7ff3dc4cf", n2);
    le("0056123737bfce", a1);
    le("00a713702dcfc1", a2);
    ble_f5(w, n1, n2, a1, a2, mackey, ltk);
    CHECK(same_le(mackey, "2965f176a1084a02fd3f6a20ce636e20"));
    CHECK(same_le(ltk, "69867911 69d7cd23 980522b5 94750a38"));
    /* Appendix D: f6. */
    uint8_t r[16], io[3];
    le("12a3343bb453bb5408da42d20c2d0fc8", r);
    le("010102", io);
    ble_f6(mackey, n1, n2, r, io, a1, a2, out);
    CHECK(same_le(out, "e3c473989cd0e8c5d26c0b09da958f61"));
    /* Appendix D: g2. */
    le("a6e8e7cc25a75f6e216583f7ff3dc4cf", y);
    CHECK_EQ(ble_g2(u, v, x, y), 0x2f9ed5ba);
    /* Appendix D: ah. */
    uint8_t irk[16], prand[3], hash[3];
    le("ec0234a357c8ad05341010a60a397d9b", irk);
    le("708194", prand);
    ble_ah(irk, prand, hash);
    CHECK(same_le(hash, "0dfbaa"));
    uint8_t rpa[6];
    memcpy(rpa, hash, 3);
    memcpy(rpa + 3, prand, 3);
    CHECK(ble_resolve(irk, rpa));
    rpa[0] ^= 1;
    CHECK(!ble_resolve(irk, rpa));
}

static void p256(void)
{
    /* The debug key pair of Part H 2.3.5.6.1. */
    uint8_t secret[32], pk[64], other[32], other_pk[64], x1[32], x2[32];
    be("3f49f6d4a3c55f3874c9b3e3d2103f504aff607beb40b7995899b8a6cd3c1abd", secret);
    CHECK(ble_p256_public(secret, pk));
    CHECK(same_be(pk, "20b003d2f297be2c5e2c83a7e9f9a5b9eff49111acf4fddbcc0301480e359de6"
                      "dc809c49652aeb6d63329abf5a52155c766345c28fed3024741c8ed01589d28b"));
    CHECK(ble_p256_valid(pk));
    be("55188b3d32f6bb9a900afcfbeed4e72a59cb9ac2f19d7cfb6b4fdd49f47fc5fd", other);
    CHECK(ble_p256_public(other, other_pk));
    CHECK(ble_p256_shared(secret, other_pk, x1));
    CHECK(ble_p256_shared(other, pk, x2));
    CHECK(!memcmp(x1, x2, 32));
    pk[63] ^= 1;
    CHECK(!ble_p256_valid(pk));
    CHECK(!ble_p256_shared(secret, pk, x1));
    uint8_t zero[32] = {0};
    CHECK(!ble_p256_public(zero, other_pk));
}

int main(void)
{
    cmac();
    legacy();
    secure();
    p256();
    TEST_END();
}
