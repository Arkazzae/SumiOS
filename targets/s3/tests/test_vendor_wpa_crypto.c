/* The cryptography that Espressif's supplicant and the closed library get from
 * vendor/wpa, against published vectors, through the functions they call. Then
 * the supplicant's own tests of SAE, which hold the vectors of IEEE Std
 * 802.11-2020 annex J.10.
 *
 * Sources: FIPS 180-4, RFC 4231, RFC 3394, RFC 4493, RFC 3610, RFC 6979 A.2.5,
 * RFC 9380 J.1.1, and IEEE 802.11-2020 J.3, J.4 and J.6.4. */
#include "test.h"
#include "vendor_wpa_host.h"
#include "utils/includes.h"
#include "utils/common.h"
#include "common/sae.h"
#include "crypto/aes_wrap.h"
#include "crypto/crypto.h"
#include "crypto/dh_groups.h"
#include "crypto/md5.h"
#include "crypto/sha1.h"
#include "crypto/sha256.h"
#include "esp_wifi_crypto_types.h"

/* Asked for by the elements of a beacon, which are not read here. */
uint8_t esp_wifi_get_config_sae_pwe_h2e_internal(uint8_t ifx);
uint8_t esp_wifi_get_config_sae_pwe_h2e_internal(uint8_t ifx) { return ifx; }

struct crypto_ec_point *theirs_sswu(struct crypto_ec *ec, const struct crypto_bignum *u);

static size_t hex(uint8_t *out, const char *text)
{
    size_t n = strlen(text) / 2;
    CHECK(!wpa_hexstr2bin(text, out, n));
    return n;
}

static bool same(const uint8_t *got, const char *want)
{
    uint8_t b[128];
    return !memcmp(got, b, hex(b, want));
}

static void hashes(void)
{
    uint8_t mac[32], key[131];
    const uint8_t *parts[2] = {(const uint8_t *)"a", (const uint8_t *)"bc"};
    size_t sizes[2] = {1, 2};
    CHECK(!wpa_crypto.sha256_vector(2, parts, sizes, mac));
    CHECK(same(mac, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK(!hmac_sha256((const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28, mac));
    CHECK(same(mac, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    /* The library passes these as int. */
    memset(key, 0xaa, sizeof key);
    parts[0] = (const uint8_t *)"Test Using Larger Than Block-Size Key ";
    parts[1] = (const uint8_t *)"- Hash Key First";
    int lengths[2] = {38, 16};
    if (sizeof(int) == sizeof(size_t)) {
        CHECK(!wpa_crypto.hmac_sha256_vector(key, 131, 2, parts, lengths, mac));
    } else {
        sizes[0] = 38;
        sizes[1] = 16;
        CHECK(!hmac_sha256_vector(key, 131, 2, parts, sizes, mac));
    }
    CHECK(same(mac, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
}

static void passwords(void)
{
    static const struct {
        const char *pass, *ssid, *pmk;
    } v[] = {
        {"password", "IEEE", "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e"},
        {"ThisIsAPassword", "ThisIsASSID", "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af"},
        {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ",
         "becb93866bb8c3832cb777c2f559807c8c59afcb6eae734885001300a981cc62"},
    };
    uint8_t out[64], key[20];
    for (unsigned i = 0; i < sizeof v / sizeof *v; ++i) {
        CHECK(!pbkdf2_sha1(v[i].pass, (const uint8_t *)v[i].ssid, strlen(v[i].ssid), 4096, out, 32));
        CHECK(same(out, v[i].pmk));
    }
    CHECK(pbkdf2_sha1("password", (const uint8_t *)"IEEE", 4, -1, out, 32));
    memset(key, 0x0b, sizeof key);
    CHECK(!sha1_prf(key, 20, "prefix", (const uint8_t *)"Hi There", 8, out, 64));
    CHECK(same(out, "bcd4c650b30b9684951829e0d75f9d54b862175ed9f00606e17d8da35402ffee"
                    "75df78c3d31e0f889f012120c0862beb67753e7439ae242edb8373698356cf5a"));
}

static void ciphers(void)
{
    uint8_t key[16], text[64], out[64], back[64];
    hex(key, "000102030405060708090a0b0c0d0e0f");
    hex(text, "00112233445566778899aabbccddeeff");
    CHECK(!wpa_crypto.aes_wrap(key, 16, 2, text, out));
    CHECK(same(out, "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5"));
    CHECK(!wpa_crypto.aes_unwrap(key, 16, 2, out, back));
    CHECK(!memcmp(back, text, 16));
    /* As the supplicant does it: into the same place, 8 octets on. */
    CHECK(!aes_unwrap(key, 16, 2, out, out + 8));
    CHECK(!memcmp(out + 8, text, 16));
    for (unsigned i = 0; i < 24; ++i) {
        CHECK(!aes_wrap(key, 16, 2, text, out));
        out[i] ^= 0x10;
        CHECK(aes_unwrap(key, 16, 2, out, back));
    }
    CHECK(!aes_wrap(key, 16, 2, text, out));
    CHECK(aes_unwrap(key, 32, 2, out, back));   /* AES-256 is not here */
    CHECK(aes_wrap(key, 32, 2, text, out));

    static const struct {
        size_t size;
        const char *mac;
    } v[] = {{0, "bb1d6929e95937287fa37d129b756746"}, {16, "070a16b46b4d4144f79bdd9dd04a287c"},
             {40, "dfa66747de9ae63030ca32611497c827"}, {64, "51f0bebf7e3b9d92fc49741779363cfe"}};
    hex(key, "2b7e151628aed2a6abf7158809cf4f3c");
    hex(text, "6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
              "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710");
    for (unsigned i = 0; i < 4; ++i) {
        CHECK(!wpa_crypto.omac1_aes_128(key, text, v[i].size, out));
        CHECK(same(out, v[i].mac));
    }

    /* RFC 3610, packet vector 1. */
    uint8_t nonce[13], tag[8];
    hex(key, "c0c1c2c3c4c5c6c7c8c9cacbcccdcecf");
    hex(nonce, "00000003020100a0a1a2a3a4a5");
    hex(text, "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e");
    CHECK(!aes_ccm_ae(key, 16, nonce, 8, text + 8, 23, text, 8, out, tag));
    CHECK(same(out, "588c979a61c663d2f066d0c2c0f989806d5f6b61dac384"));
    CHECK(same(tag, "17e8d12cfdf926e0"));
    CHECK(!aes_ccm_ad(key, 16, nonce, 8, out, 23, text, 8, tag, back));
    CHECK(!memcmp(back, text + 8, 23));
    tag[7] ^= 1;
    CHECK(aes_ccm_ad(key, 16, nonce, 8, out, 23, text, 8, tag, back));
}

/* A whole frame, as the library hands it over. */
static void frames(void)
{
    uint8_t tk[16], frame[64], pn[6];
    hex(tk, "c97c1f67ce371185514a8a19f2bdd52f");
    hex(pn, "b5039776e70c");
    size_t n = hex(frame, "0808c32c0fd2e128a57c5030f1844408abaea5b8fcba8033"
                          "f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050"), size = 0;
    uint8_t in[64];                     /* 8 octets free behind the header */
    memcpy(in, frame, 24);
    memcpy(in + 32, frame + 24, n - 24);
    uint8_t *out = wpa_crypto.ccmp_encrypt(tk, in, n, 24, pn, 0, &size);
    CHECK(out && size == n + 16);
    CHECK(same(out, "0848c32c0fd2e128a57c5030f1844408abaea5b8fcba80330ce7002076970"
                    "3b5f3d0a2fe9a3dbf2342a643e43246e80c3c04d0197845ce0b16f97623"));
    uint8_t *back = wpa_crypto.ccmp_decrypt(tk, out, out + 24, size - 24, &n, false);
    CHECK(back && n == 20 && !memcmp(back, frame + 24, 20));
    os_free(back);
    out[size - 1] ^= 1;
    CHECK(!wpa_crypto.ccmp_decrypt(tk, out, out + 24, size - 24, &n, false));
    os_free(out);
}

static void noise(void)
{
    uint8_t b[100] = {0};
    CHECK(!os_get_random(b, sizeof b));
    for (unsigned i = 0; i < 96; i += 32)
        for (unsigned j = i + 32; j < 96; j += 32)
            CHECK(memcmp(b + i, b + j, 32));
    CHECK(b[96] | b[97] | b[98] | b[99]);

    /* Half of the numbers of 256 bits are above this. */
    uint8_t top[32] = {0x80};
    struct crypto_bignum *most = crypto_bignum_init_set(top, 32), *n = crypto_bignum_init();
    for (unsigned i = 0; i < 32; ++i) {
        CHECK(!crypto_bignum_rand(n, most));
        CHECK(crypto_bignum_cmp(n, most) < 0 && !crypto_bignum_is_zero(n));
    }
    wpa_random_stuck = true;
    CHECK(crypto_bignum_rand(n, most));
    CHECK(crypto_bignum_is_zero(n));
    wpa_random_stuck = false;
    memset(b, 0x55, sizeof b);
    CHECK_EQ(crypto_bignum_to_bin(most, b, 16, 32), -1);
    CHECK(b[0] == 0x55 && b[16] == 0x55);
    /* Written wider than any number is. */
    CHECK_EQ(crypto_bignum_to_bin(most, b, sizeof b, 64), 64);
    for (unsigned i = 0; i < 64; ++i)
        CHECK_EQ(b[i], i == 32 ? 0x80 : 0);
    crypto_bignum_deinit(most, 0);
    crypto_bignum_deinit(n, 1);

    struct os_time now;
    CHECK(!os_get_time(&now));
    CHECK(now.sec > 0 && now.usec < 1000000);
}

/* What is not here says so, and is counted. */
static void refusals(void)
{
    uint8_t b[32] = {0};
    uint32_t before = wpa_facts.refused;
    CHECK(hmac_md5(b, 16, b, 16, b));
    CHECK(rc4_skip(b, 16, 256, b, 16));
    CHECK(wpa_crypto.aes_128_encrypt(b, b, b, 16));
    CHECK(wpa_crypto.aes_128_decrypt(b, b, b, 16));
    CHECK(wpa_crypto.aes_gmac(b, 16, b, 12, b, 16, b));
    CHECK(aes_ccm_ae(b, 32, b, 8, b, 8, b, 8, b, b));
    CHECK(aes_ccm_ad(b, 32, b, 8, b, 8, b, 8, b, b));
    CHECK(aes_ccm_ae(b, 16, b, 0, b, 8, b, 8, b, b));   /* ESP-NOW without a tag */
    CHECK(aes_ccm_ad(b, 16, b, 0, b, 8, b, 8, b, b));
    CHECK_EQ(wpa_facts.refused - before, 9);
    CHECK(!crypto_ec_init(20));
    CHECK(!dh_groups_get(5));
    CHECK_EQ(wpa_crypto.size, sizeof wpa_crypto);
    CHECK_EQ(wpa_crypto.version, 1);
    for (void *const *p = (void *const *)&wpa_crypto.hmac_sha256_vector; p < (void *const *)(&wpa_crypto + 1); ++p)
        CHECK(*p);
}

static bool at(struct crypto_ec *e, const struct crypto_ec_point *p, const char *x, const char *y)
{
    uint8_t got[64];
    return p && !crypto_ec_point_to_bin(e, p, got, got + 32) && same(got, x) && same(got + 32, y);
}

static void curve(void)
{
    struct crypto_ec *e = crypto_ec_init(19);
    uint8_t b[64];
    hex(b, "c9afa9d845ba75166b5c215767b1d6934e50c3db36e89b127b8a622b120f6721");
    struct crypto_bignum *k = crypto_bignum_init_set(b, 32);
    hex(b, "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296");
    hex(b + 32, "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5");
    struct crypto_ec_point *g = crypto_ec_point_from_bin(e, b), *r = crypto_ec_point_init(e);
    CHECK(!crypto_ec_point_mul(e, g, k, r));
    CHECK(at(e, r, "60fed4ba255a9d31c961eb74c6356d68c049b8923b61fa6ce669622e60f29fb6",
                   "7903fe1008b8bc99a41ae9e95628bc64f2f1b20c2d7e9f5177a3c294d4462299"));
    crypto_bignum_deinit(k, 1);
    crypto_ec_point_deinit(g, 0);
    crypto_ec_point_deinit(r, 1);

    static const struct {
        const char *u, *x, *y;
    } v[] = {
        {"ad5342c66a6dd0ff080df1da0ea1c04b96e0330dd89406465eeba11582515009",
         "ab640a12220d3ff283510ff3f4b1953d09fad35795140b1c5d64f313967934d5",
         "dccb558863804a881d4fff3455716c836cef230e5209594ddd33d85c565b19b1"},
        {"8c0f1d43204bd6f6ea70ae8013070a1518b43873bcd850aafa0a9e220e2eea5a",
         "51cce63c50d972a6e51c61334f0f4875c9ac1cd2d3238412f84e31da7d980ef5",
         "b45d1a36d00ad90e5ec7840a60a4de411917fbe7c82c3949a6e699e5a1b66aac"},
        {"afe47f2ea2b10465cc26ac403194dfb68b7f5ee865cda61e9f3e07a537220af1",
         "5219ad0ddef3cc49b714145e91b2f7de6ce0a7a7dc7406c7726c7e373c58cb48",
         "7950144e52d30acbec7b624c203b1996c99617d0b61c2442354301b191d93ecf"},
        {"379a27833b0bfe6f7bdca08e1e83c760bf9a338ab335542704edcd69ce9e46e0",
         "019b7cb4efcfeaf39f738fe638e31d375ad6837f58a852d032ff60c69ee3875f",
         "589a62d2b22357fed5449bc38065b760095ebe6aeac84b01156ee4252715446e"},
    };
    /* The first and the second of the empty message and of "abc", and their sums. */
    static const char *const sums[2][2] = {
        {"2c15230b26dbc6fc9a37051158c95b79656e17a1a920b11394ca91c44247d3e4",
         "8a7a74985cc5c776cdfe4b1f19884970453912e9d31528c060be9ab5c43e8415"},
        {"0bb8b87485551aa43ed54f009230450b492fead5f1cc91658775dac4a3388a0f",
         "5c41b3d0731a27a7b14bc0bf0ccded2d8751f83493404c84a88e71ffd424212e"}};
    struct crypto_ec_point *q[4];
    for (unsigned i = 0; i < 4; ++i) {
        hex(b, v[i].u);
        struct crypto_bignum *u = crypto_bignum_init_set(b, 32);
        q[i] = theirs_sswu(e, u);
        CHECK(at(e, q[i], v[i].x, v[i].y));
        crypto_bignum_deinit(u, 1);
    }
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(!crypto_ec_point_add(e, q[2 * i], q[2 * i + 1], q[2 * i]));
        CHECK(at(e, q[2 * i], sums[i][0], sums[i][1]));
    }
    for (unsigned i = 0; i < 4; ++i)
        crypto_ec_point_deinit(q[i], 1);
}

/* Theirs. */
static struct {
    void (*fn)(void);
    const char *name;
} cases[4];
static unsigned n_cases;
void theirs_case(void (*fn)(void), const char *name);
void theirs_case(void (*fn)(void), const char *name)
{
    if (n_cases < 4) {
        cases[n_cases].fn = fn;
        cases[n_cases++].name = name;
    }
}
void theirs_failed(const char *file, int line, const char *what);
void theirs_failed(const char *file, int line, const char *what)
{
    printf("%s:%d: %s\n", file, line, what);
    ++test_failures;
}

int main(void)
{
    hashes();
    passwords();
    ciphers();
    frames();
    noise();
    refusals();
    curve();
    CHECK_EQ(n_cases, 2);
    for (unsigned i = 0; i < n_cases; ++i) {
        unsigned before = test_failures;
        cases[i].fn();
        if ((unsigned)test_failures != before)
            printf("in \"%s\"\n", cases[i].name);
    }
    CHECK_EQ(wpa_heap.blocks, 0);
    TEST_END();
}
