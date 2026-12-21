/* SAE, its point map, AES-CMAC and BIP: published vectors, then the rules
 * that keep a bad commit or a bad frame out.
 *
 * Sources: RFC 9380 J.1.1 and RFC 4493 section 4. The SAE vectors are the
 * ones that the unit tests of hostapd name "IEEE Std 802.11-2020, Annex
 * J.10". They were taken from there; the standard itself was not at hand. */
#include "test.h"
#include "../crypto/ec_curve.h"
#include "../wifi/frame.h"
#include "../wifi/sae.h"
#include "../wifi/wpa3.h"
#include <string.h>

static unsigned hex(uint8_t *out, const char *text)
{
    unsigned n = 0;
    for (; text[2 * n]; ++n) {
        unsigned v = 0;
        for (unsigned i = 0; i < 2; ++i)
            v = v << 4 | (text[2 * n + i] <= '9' ? text[2 * n + i] - '0' : text[2 * n + i] - 'a' + 10);
        out[n] = v;
    }
    return n;
}

static bool equals(const uint8_t *got, const char *want, unsigned size)
{
    uint8_t b[128];
    return hex(b, want) == size && !memcmp(got, b, size);
}

/* The point as 04 || x || y, through a multiplication by one. */
static void plain(const ec_point_t *p, uint8_t out[65])
{
    static const uint8_t one[32] = {[31] = 1};
    ec_job_t j;
    ec_mul_start(&j, &ec_p256, one, p);
    while (!ec_step(&j, 65535))
        ;
    CHECK(ec_mul_result(&j, out));
}

static void map(void)
{
    static const char *const v[][3] = {
        {"ad5342c66a6dd0ff080df1da0ea1c04b96e0330dd89406465eeba11582515009",
         "ab640a12220d3ff283510ff3f4b1953d09fad35795140b1c5d64f313967934d5",
         "dccb558863804a881d4fff3455716c836cef230e5209594ddd33d85c565b19b1"},
        {"afe47f2ea2b10465cc26ac403194dfb68b7f5ee865cda61e9f3e07a537220af1",
         "5219ad0ddef3cc49b714145e91b2f7de6ce0a7a7dc7406c7726c7e373c58cb48",
         "7950144e52d30acbec7b624c203b1996c99617d0b61c2442354301b191d93ecf"},
        {"0fad9d125a9477d55cf9357105b0eb3a5c4259809bf87180aa01d651f53d312c",
         "a17bdf2965eb88074bc01157e644ed409dac97cfcf0c61c998ed0fa45e79e4a2",
         "4f1bc80c70d411a3cc1d67aeae6e726f0f311639fee560c7f5a664554e3c9c2e"},
        {"3bbc30446f39a7befad080f4d5f32ed116b9534626993d2cc5033f6f8d805919",
         "c76aaa823aeadeb3f356909cb08f97eee46ecb157c1f56699b5efebddf0e6398",
         "776a6f45f528a0e8d289a4be12c4fab80762386ec644abf2bffb9b627e4352b1"},
        {"4ebc95a6e839b1ae3c63b847798e85cb3c12d3817ec6ebc10af6ee51adb29fec",
         "d88b989ee9d1295df413d4456c5c850b8b2fb0f5402cc5c4c7e815412e926db8",
         "bb4a1edeff506cf16def96afff41b16fc74f6dbd55c2210e5b8f011ba32f4f40"},
        {"8c0f1d43204bd6f6ea70ae8013070a1518b43873bcd850aafa0a9e220e2eea5a",
         "51cce63c50d972a6e51c61334f0f4875c9ac1cd2d3238412f84e31da7d980ef5",
         "b45d1a36d00ad90e5ec7840a60a4de411917fbe7c82c3949a6e699e5a1b66aac"},
        {"379a27833b0bfe6f7bdca08e1e83c760bf9a338ab335542704edcd69ce9e46e0",
         "019b7cb4efcfeaf39f738fe638e31d375ad6837f58a852d032ff60c69ee3875f",
         "589a62d2b22357fed5449bc38065b760095ebe6aeac84b01156ee4252715446e"},
        {"b68597377392cd3419d8fcc7d7660948c8403b19ea78bbca4b133c9d2196c0fb",
         "7da48bb67225c1a17d452c983798113f47e438e4202219dd0715f8419b274d66",
         "b765696b2913e36db3016c47edb99e24b1da30e761a8a3215dc0ec4d8f96e6f9"},
        {"76bb02db019ca9d3c1e02f0c17f8baf617bbdae5c393a81d9ce11e3be1bf1d33",
         "418ac3d85a5ccc4ea8dec14f750a3a9ec8b85176c95a7022f391826794eb5a75",
         "fd6604f69e9d9d2b74b072d14ea13050db72c932815523305cb9e807cc900aff"},
        {"4e21af88e22ea80156aff790750121035b3eefaa96b425a8716e0d20b4e269ee",
         "a281e34e628f3a4d2a53fa87ff973537d68ad4fbc28d3be5e8d9f6a2571c5a4b",
         "f6ed88a7aab56a488100e6f1174fa9810b47db13e86be999644922961206e184"},
    };
    for (unsigned i = 0; i < sizeof v / sizeof *v; ++i) {
        uint8_t in[48] = {0}, out[65];
        ec_map_t j;
        ec_point_t p;
        hex(in + 16, v[i][0]);
        ec_map_start(&j, in);
        while (!ec_map_step(&j, 5000))
            ;
        ec_map_result(&j, &p);
        plain(&p, out);
        CHECK(equals(out + 1, v[i][1], 32));
        CHECK(equals(out + 33, v[i][2], 32));
    }
    /* 48 octets are reduced: p * 2^128 + 5 and 5 are the same value, and
     * zero, the exceptional case of the map, has a point too. */
    uint8_t in[48] = {[47] = 5}, a[65], b[65];
    ec_map_t j;
    ec_point_t p;
    for (unsigned i = 0; i < 3; ++i) {
        if (i == 1)
            hex(in, "ffffffff00000001000000000000000000000000ffffffffffffffffffffffff");
        if (i == 2)
            memset(in, 0, sizeof in);
        ec_map_start(&j, in);
        while (!ec_map_step(&j, 65535))
            ;
        ec_map_result(&j, &p);
        plain(&p, i ? b : a);
        if (i == 1)
            CHECK(!memcmp(a, b, 65));
    }
    CHECK(ec_point_read(&ec_p256, &p, b, 65));
}

static bool lift(const char *x, unsigned odd, uint8_t out[65])
{
    uint8_t in[32];
    ec_map_t j;
    ec_point_t p;
    hex(in, x);
    ec_lift_start(&j, in);
    while (!ec_map_step(&j, 777))
        ;
    uint32_t good = ec_lift_result(&j, odd, &p);
    CHECK(!good || good == UINT32_MAX);
    if (good)
        plain(&p, out);
    return good;
}

static void lifts(void)
{
    uint8_t out[65];
    /* The generator (FIPS 186-4 D.1.2.3), whose y is odd, and its inverse. */
    static const char gx[] = "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296";
    static const char gy[] = "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5";
    CHECK(lift(gx, 1, out) && equals(out + 1, gx, 32) && equals(out + 33, gy, 32));
    CHECK(lift(gx, 0, out) && !(out[64] & 1));
    ec_negate(out);
    CHECK(equals(out + 33, gy, 32));
    /* x = 1 has no point; x = p + 5 is 5, which has one, out of range. */
    CHECK(!lift("0000000000000000000000000000000000000000000000000000000000000001", 0, out));
    CHECK(lift("0000000000000000000000000000000000000000000000000000000000000005", 0, out));
    CHECK(!lift("ffffffff00000001000000000000000000000001000000000000000000000004", 0, out));
}

static void scalars(void)
{
    static const char n[] = "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551";
    uint8_t a[32], b[32];
    hex(a, n);
    ec_scalar_fold(a); /* n mod (n - 1) + 1 */
    CHECK(equals(a, "0000000000000000000000000000000000000000000000000000000000000002", 32));
    hex(a, n);
    a[31] -= 1;
    ec_scalar_fold(a);
    CHECK(equals(a, "0000000000000000000000000000000000000000000000000000000000000001", 32));
    memset(a, 0, 32);
    ec_scalar_fold(a);
    CHECK(equals(a, "0000000000000000000000000000000000000000000000000000000000000001", 32));
    hex(a, n);
    a[31] -= 1;
    memset(b, 0, 32);
    b[31] = 9;
    ec_scalar_add(a, a, b);
    CHECK(equals(a, "0000000000000000000000000000000000000000000000000000000000000008", 32));
}

static const char password[] = "mekmitasdigoat";

static void run(wifi_sae_t *s)
{
    while (!wifi_sae_step(s, 40000))
        ;
}

static void begin(wifi_sae_t *s)
{
    uint8_t own[6], peer[6], secret[64];
    hex(own, "4d3f2fffe387");
    hex(peer, "a5d8aa958e3c");
    hex(secret,
        "992465fd3daa3c60aa6565b7f62a2a7f2e12dd12f198faf4fbed89d7ff1ace94"
        "9507a90f777a044d6a0830b91ea3d5dd70bece44e1acffb86983b5e1bf9fb322");
    CHECK(wifi_sae_begin(s, password, NULL, 0, own, peer, false, secret));
    run(s);
}

static void exchange(void)
{
    static const char local[] =
        "2e2c0f0db52440ad146d967114ce005ce1eab0aa2c2e5c2871b774f6c2575c65"
        "d5ad9e00829707aa36ba8b859738fc961d08243505f47c035376d7ac4bc8d7b9"
        "5083bf43827d0fc31ed778dd3671fd21a46d1091d64b6f9a1e1272621325dbe1";
    static const char remote[] =
        "591b96f3397fb945100848e7b550543b6720d88337ee93fc49fd6df7e08b5223"
        "e71b9bb048d3873f20556953a96c91536fd8ee6ca9b4a68a148b056a909be03e"
        "83ae208f60f8ef5537858074db06687032399862999b511e0a1552a5fea317c2";
    uint8_t commit[WIFI_SAE_COMMIT], bad[WIFI_SAE_COMMIT], confirm[WIFI_SAE_CONFIRM];
    wifi_sae_t s;
    begin(&s);
    CHECK_EQ(s.stage, WIFI_SAE_COMMITTED);
    CHECK(equals(s.own, local, WIFI_SAE_COMMIT));
    CHECK(!s.password);
    hex(commit, remote);

    /* Commits that must not be used. Each leaves everything as it was. */
    CHECK(!wifi_sae_peer(&s, s.own));
    memcpy(bad, commit, sizeof bad);
    memcpy(bad, s.own, 32); /* our scalar with another element */
    CHECK(!wifi_sae_peer(&s, bad));
    memcpy(bad, s.own, sizeof bad);
    memcpy(bad, commit, 32); /* and the other way round */
    CHECK(!wifi_sae_peer(&s, bad));
    static const char *const scalar[] = {
        "0000000000000000000000000000000000000000000000000000000000000000",
        "0000000000000000000000000000000000000000000000000000000000000001",
        "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551",
        "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff",
    };
    for (unsigned i = 0; i < 4; ++i) {
        memcpy(bad, commit, sizeof bad);
        hex(bad, scalar[i]);
        CHECK(!wifi_sae_peer(&s, bad));
    }
    memcpy(bad, commit, sizeof bad);
    bad[95] ^= 1; /* off the curve */
    CHECK(!wifi_sae_peer(&s, bad));
    memset(bad + 32, 0, 64);
    CHECK(!wifi_sae_peer(&s, bad));
    /* x = p + 5 with the y of x = 5: on the curve only after a reduction. */
    uint8_t five[65];
    CHECK(lift("0000000000000000000000000000000000000000000000000000000000000005", 0, five));
    hex(bad + 32, "ffffffff00000001000000000000000000000001000000000000000000000004");
    memcpy(bad + 64, five + 33, 32);
    CHECK(!wifi_sae_peer(&s, bad));
    CHECK_EQ(s.stage, WIFI_SAE_COMMITTED);

    CHECK(wifi_sae_peer(&s, commit));
    CHECK(!wifi_sae_peer(&s, commit));
    run(&s);
    CHECK_EQ(s.stage, WIFI_SAE_CONFIRMED);
    CHECK(equals(s.kck, "1e733f6d9bd53256287304338831b09a39406d121017073a5c30db36f36cb81a", 32));
    CHECK(equals(s.pmk, "4e4dfab1a2dd8ac1a91790f953faaa452ae5c6873ab75b63605ba663f8a7fe59", 32));
    CHECK(equals(s.pmkid, "8747a600eea3f9f22475df58ca1e5498", 16));

    /* The confirm counts up; our own sent back proves nothing. */
    wifi_sae_confirm(&s, confirm);
    CHECK(confirm[0] == 1 && !confirm[1]);
    CHECK(!wifi_sae_verify(&s, confirm));
    wifi_sae_confirm(&s, confirm);
    CHECK(confirm[0] == 2 && !confirm[1]);
    CHECK(!wifi_sae_verify(&s, confirm));
    wifi_hmac256_t h;
    wifi_hmac256_begin(&h, s.kck, 32);
    memcpy(confirm, "\7\0", 2);
    wifi_hmac256_add(&h, confirm, 2);
    wifi_hmac256_add(&h, commit, sizeof commit);
    wifi_hmac256_add(&h, s.own, sizeof s.own);
    wifi_hmac256_end(&h, confirm + 2);
    confirm[33] ^= 0x80;
    CHECK(!wifi_sae_verify(&s, confirm));
    confirm[33] ^= 0x80;
    confirm[0] = 8;
    CHECK(!wifi_sae_verify(&s, confirm));
    confirm[0] = 7;
    CHECK(wifi_sae_verify(&s, confirm));
    CHECK_EQ(s.stage, WIFI_SAE_ACCEPTED);
}

/* Hash-to-element with the addresses, SSID and password of the same source.
 * Its password identifier is appended to the password in the hash, so the
 * two joined stand in for it. */
static void direct(void)
{
    uint8_t own[6], peer[6], want[65] = {4}, secret[64];
    hex(own, "00095b66ec1e");
    hex(peer, "000b6bd90246");
    hex(want + 1, "c93049b9e64000f848201649e999f2b5c22dea69b5632c9df4d633b8aa1f6c1e");
    hex(want + 33, "73634e94b53d82e7383a8d258199d9dc1a5ee8269d060382ccbf33e614ff59a0");
    memset(secret, 0x21, sizeof secret);
    for (unsigned i = 0; i < 2; ++i) {
        wifi_sae_t s;
        uint8_t got[65];
        /* Both sides find the same element. */
        CHECK(wifi_sae_begin(&s, "mekmitasdigoatpsk4internet", (const uint8_t *)"byteme", 6,
                             i ? peer : own, i ? own : peer, true, secret));
        run(&s);
        CHECK_EQ(s.stage, WIFI_SAE_COMMITTED);
        plain(&s.pwe, got);
        CHECK(!memcmp(got, want, 65));
    }
}

/* Pairs of secrets that must be drawn again (12.4.5.2). */
static void secrets(void)
{
    static const char n1[] = "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632550";
    static const char two[] = "0000000000000000000000000000000000000000000000000000000000000002";
    static const char one[] = "0000000000000000000000000000000000000000000000000000000000000001";
    static const char none[] = "0000000000000000000000000000000000000000000000000000000000000000";
    static const char *const v[][2] = {
        {none, two}, {two, none}, {one, two}, {two, one},
        {n1, two},                      /* the sum is one */
        {"ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc63254f", two}, /* zero */
        {"ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551", two},
    };
    uint8_t secret[64], own[6] = {2}, peer[6] = {4};
    wifi_sae_t s;
    for (unsigned i = 0; i < sizeof v / sizeof *v; ++i) {
        hex(secret, v[i][0]);
        hex(secret + 32, v[i][1]);
        CHECK(!wifi_sae_begin(&s, password, NULL, 0, own, peer, false, secret));
        CHECK_EQ(s.stage, WIFI_SAE_IDLE);
    }
    hex(secret, two);
    hex(secret + 32, two);
    CHECK(wifi_sae_begin(&s, password, NULL, 0, own, peer, false, secret));
}

/* The number of steps says nothing about the password. */
static void effort(void)
{
    uint8_t secret[64], own[6] = {2}, peer[6] = {4};
    memset(secret, 0x42, sizeof secret);
    for (unsigned h2e = 0; h2e < 2; ++h2e) {
        unsigned first = 0;
        for (unsigned i = 0; i < 24; ++i) {
            char text[] = "password a";
            wifi_sae_t s;
            unsigned steps = 0;
            text[9] += i;
            CHECK(wifi_sae_begin(&s, text, (const uint8_t *)"Sumi", 4, own, peer, h2e, secret));
            do
                ++steps;
            while (!wifi_sae_step(&s, 1));
            CHECK_EQ(s.stage, WIFI_SAE_COMMITTED);
            if (!h2e)
                CHECK_EQ(s.round, WIFI_SAE_ROUNDS);
            if (!i)
                first = steps;
            CHECK_EQ(steps, first);
        }
    }
}

static void cmac(void)
{
    static const struct {
        unsigned size;
        const char *mac;
    } v[] = {{0, "bb1d6929e95937287fa37d129b756746"}, {16, "070a16b46b4d4144f79bdd9dd04a287c"},
             {40, "dfa66747de9ae63030ca32611497c827"}, {64, "51f0bebf7e3b9d92fc49741779363cfe"}};
    uint8_t key[16], text[64], mac[16];
    hex(key, "2b7e151628aed2a6abf7158809cf4f3c");
    hex(text, "6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
              "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710");
    for (unsigned i = 0; i < 4; ++i)
        for (unsigned cut = 0; cut <= v[i].size; ++cut) {
            wifi_cmac_t c;
            wifi_cmac_begin(&c, key);
            wifi_cmac_add(&c, text, cut);
            wifi_cmac_add(&c, text + cut, v[i].size - cut);
            wifi_cmac_end(&c, mac);
            CHECK(equals(mac, v[i].mac, 16));
        }
}

/* Frames that are too short or no group management frames, read from
 * copies of their exact size. The MIC itself is checked against the
 * access point in test_wifi_wpa3.py. */
static void bip(void)
{
    static const uint8_t igtk[16] = {1};
    uint8_t f[24 + 2 + 18] = {WIFI_DEAUTH};
    memset(f + 4, 0xff, 6);
    f[26] = 76;
    f[27] = 16;
    f[28] = 4;
    f[30] = 1;
    uint64_t ipn = 0;
    for (unsigned n = 0; n <= sizeof f; ++n) {
        uint8_t *copy = malloc(n + 1);
        memcpy(copy + 1, f, n);
        CHECK(!wifi_bip_open(igtk, 4, &ipn, copy + 1, n));
        free(copy);
    }
    CHECK(!ipn);
}

int main(void)
{
    map();
    lifts();
    scalars();
    secrets();
    exchange();
    direct();
    effort();
    cmac();
    bip();
    TEST_END();
}
