/* Published vectors for the Wi-Fi primitives: FIPS 180-4, RFC 2202,
 * RFC 6070, IEEE 802.11-2020 annex J, FIPS 197 and RFC 3394. */
#include "test.h"
#include "../wifi/ccmp.h"
#include <string.h>

static unsigned hex(const char *text, uint8_t *out)
{
    unsigned n = 0;
    for (; text[0] && text[1]; text += 2) {
        unsigned v;
        sscanf(text, "%2x", &v);
        out[n++] = v;
    }
    return n;
}

static bool same(const uint8_t *got, const char *want)
{
    uint8_t buffer[256];
    unsigned n = hex(want, buffer);
    if (!memcmp(got, buffer, n))
        return true;
    printf("got ");
    for (unsigned i = 0; i < n; ++i)
        printf("%02x", got[i]);
    printf("\n");
    return false;
}

static void sha1(void)
{
    uint8_t d[20];
    wifi_sha1_t s;
    wifi_sha1_begin(&s);
    wifi_sha1_add(&s, "abc", 3);
    wifi_sha1_end(&s, d);
    CHECK(same(d, "a9993e364706816aba3e25717850c26c9cd0d89d"));
    const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    wifi_sha1_begin(&s);
    for (const char *p = two; *p; ++p)
        wifi_sha1_add(&s, p, 1);
    wifi_sha1_end(&s, d);
    CHECK(same(d, "84983e441c3bd26ebaae4aa1f95129e5e54670f1"));
    static char million[1000000];
    memset(million, 'a', sizeof million);
    wifi_sha1_begin(&s);
    wifi_sha1_add(&s, million, sizeof million);
    wifi_sha1_end(&s, d);
    CHECK(same(d, "34aa973cd4c4daa4f61eeb2bdbad27316534016f"));
}

static void hmac(void)
{
    uint8_t key[80], d[20];
    memset(key, 0x0b, 20);
    wifi_hmac(key, 20, "Hi There", 8, d);
    CHECK(same(d, "b617318655057264e28bc0b6fb378c8ef146be00"));
    wifi_hmac((const uint8_t *)"Jefe", 4, "what do ya want for nothing?", 28, d);
    CHECK(same(d, "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79"));
    memset(key, 0xaa, 80);
    wifi_hmac(key, 80, "Test Using Larger Than Block-Size Key - Hash Key First", 54, d);
    CHECK(same(d, "aa4ae5e15272d00e95705637ce8a3b55ed402112"));
}

static void pbkdf2(void)
{
    uint8_t out[40];
    wifi_pbkdf2("password", 8, (const uint8_t *)"salt", 4, 1, out, 20);
    CHECK(same(out, "0c60c80f961f0e71f3a9b524af6012062fe037a6"));
    wifi_pbkdf2("password", 8, (const uint8_t *)"salt", 4, 2, out, 20);
    CHECK(same(out, "ea6c014dc72d6f8ccd1ed92ace1d41f0d8de8957"));
    wifi_pbkdf2("password", 8, (const uint8_t *)"salt", 4, 4096, out, 20);
    CHECK(same(out, "4b007901b765489abead49d926f721d065a429c1"));
    /* RFC 6070's 16,777,216-iteration case is left out: it takes minutes
     * under the sanitizers and adds nothing the 4096 case does not cover. */
    wifi_pbkdf2("passwordPASSWORDpassword", 24,
                (const uint8_t *)"saltSALTsaltSALTsaltSALTsaltSALTsalt", 36, 4096, out, 25);
    CHECK(same(out, "3d2eec4fe41c849b80c8d83662c0e44a8b291a964cf2f07038"));
    wifi_pbkdf2("pass\0word", 9, (const uint8_t *)"sa\0lt", 5, 4096, out, 16);
    CHECK(same(out, "56fa6aa75548099dcc37d7f03425e0c3"));

    /* Annex J.4: passphrase to PMK. */
    static const struct {
        const char *pass, *ssid, *pmk;
    } psk[] = {
        {"password", "IEEE", "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e"},
        {"ThisIsAPassword", "ThisIsASSID",
         "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af"},
        {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ",
         "becb93866bb8c3832cb777c2f559807c8c59afcb6eae734885001300a981cc62"},
    };
    for (unsigned i = 0; i < sizeof psk / sizeof *psk; ++i) {
        wifi_pbkdf2_t p;
        CHECK(wifi_psk_begin(&p, psk[i].pass, (const uint8_t *)psk[i].ssid, strlen(psk[i].ssid)));
        unsigned steps = 0;
        while (!wifi_pbkdf2_step(&p, 100))
            ++steps;
        CHECK_EQ(steps, 8192 / 100);
        CHECK(same(p.out, psk[i].pmk));
        CHECK(wifi_pbkdf2_step(&p, 1));
    }
    wifi_pbkdf2_t p;
    CHECK(!wifi_psk_begin(&p, "seven77", (const uint8_t *)"IEEE", 4));
    CHECK(!wifi_psk_begin(&p, "0123456789012345678901234567890123456789012345678901234567890123",
                          (const uint8_t *)"IEEE", 4));
    CHECK(!wifi_psk_begin(&p, "password", (const uint8_t *)"", 0));
    CHECK(!wifi_psk_begin(&p, "pass\tword", (const uint8_t *)"IEEE", 4));
    CHECK(!wifi_pbkdf2_begin(&p, "x", 1, (const uint8_t *)"s", 1, 1, 41));
}

static void prf(void)
{
    /* Annex J.3, test case 1. PRF-384 for CCMP is the first 48 bytes. */
    uint8_t key[20], out[64];
    memset(key, 0x0b, 20);
    wifi_prf(key, 20, "prefix", (const uint8_t *)"Hi There", 8, out, 64);
    CHECK(same(out, "bcd4c650b30b9684951829e0d75f9d54b862175ed9f00606e17d8da35402ffee"
                    "75df78c3d31e0f889f012120c0862beb67753e7439ae242edb8373698356cf5a"));
    uint8_t short_out[48];
    wifi_prf(key, 20, "prefix", (const uint8_t *)"Hi There", 8, short_out, 48);
    CHECK(!memcmp(short_out, out, 48));
}

static void aes(void)
{
    uint8_t key[16], in[16], out[16];
    hex("000102030405060708090a0b0c0d0e0f", key);
    hex("00112233445566778899aabbccddeeff", in);
    wifi_aes_t a;
    wifi_aes_key(&a, key);
    wifi_aes_encrypt(&a, in, out);
    CHECK(same(out, "69c4e0d86a7b0430d8cdb78070b4c55a"));
    wifi_aes_decrypt(&a, out, out);
    CHECK(!memcmp(out, in, 16));
    /* FIPS 197 appendix B. */
    hex("2b7e151628aed2a6abf7158809cf4f3c", key);
    hex("3243f6a8885a308d313198a2e0370734", in);
    wifi_aes_key(&a, key);
    wifi_aes_encrypt(&a, in, out);
    CHECK(same(out, "3925841d02dc09fbdc118597196a0b32"));
}

static void wrap(void)
{
    uint8_t kek[16], data[16], out[24], back[16];
    hex("000102030405060708090a0b0c0d0e0f", kek);
    hex("00112233445566778899aabbccddeeff", data);
    CHECK(wifi_wrap(kek, data, 16, out));
    CHECK(same(out, "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5"));
    CHECK(wifi_unwrap(kek, out, 24, back));
    CHECK(!memcmp(back, data, 16));
    out[23] ^= 1;
    CHECK(!wifi_unwrap(kek, out, 24, back));
    CHECK(!wifi_unwrap(kek, out, 16, back));
    CHECK(!wifi_unwrap(kek, out, 20, back));
    CHECK(!wifi_wrap(kek, data, 8, out));

    uint8_t long_data[32], long_out[40], long_back[32];
    for (unsigned i = 0; i < 32; ++i)
        long_data[i] = i * 7;
    CHECK(wifi_wrap(kek, long_data, 32, long_out));
    CHECK(wifi_unwrap(kek, long_out, 40, long_back));
    CHECK(!memcmp(long_back, long_data, 32));
}

static void ccm(void)
{
    /* RFC 3610 packet vector 1: 8-byte tag, L = 2, 13-byte nonce. */
    uint8_t key[16], nonce[13], packet[64], tag[8];
    hex("c0c1c2c3c4c5c6c7c8c9cacbcccdcecf", key);
    hex("00000003020100a0a1a2a3a4a5", nonce);
    unsigned n = hex("0001020304050607" "08090a0b0c0d0e0f101112131415161718191a1b1c1d1e", packet);
    wifi_aes_t a;
    wifi_aes_key(&a, key);
    wifi_ccm_seal(&a, nonce, packet, 8, packet + 8, n - 8, tag);
    CHECK(same(packet + 8, "588c979a61c663d2f066d0c2c0f989806d5f6b61dac384"));
    CHECK(same(tag, "17e8d12cfdf926e0"));
    CHECK(wifi_ccm_open(&a, nonce, packet, 8, packet + 8, n - 8, tag));
    CHECK(same(packet + 8, "08090a0b0c0d0e0f101112131415161718191a1b1c1d1e"));
    wifi_ccm_seal(&a, nonce, packet, 8, packet + 8, n - 8, tag);
    tag[0] ^= 1;
    CHECK(!wifi_ccm_open(&a, nonce, packet, 8, packet + 8, n - 8, tag));
}

static void ccmp(void)
{
    /* Annex J.6.4: a non-QoS data frame, PN 0xb5039776e70c, key ID 0. */
    uint8_t tk[16], frame[128], plain[128];
    hex("c97c1f67ce371185514a8a19f2bdd52f", tk);
    unsigned n = hex("0808c32c0fd2e128a57c5030f1844408abaea5b8fcba8033"
                     "f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050", frame);
    memcpy(plain, frame, n);
    wifi_key_t k;
    wifi_key_set(&k, tk, 0, NULL);
    k.next = 0xb5039776e70cull;
    unsigned sealed = wifi_ccmp_seal(&k, frame, n, sizeof frame);
    CHECK_EQ(sealed, n + 16);
    CHECK(same(frame, "0848c32c0fd2e128a57c5030f1844408abaea5b8fcba8033"
                      "0ce70020769703b5"));
    CHECK(same(frame + 32, "f3d0a2fe9a3dbf2342a643e43246e80c3c04d019"));
    CHECK(same(frame + 52, "7845ce0b16f97623"));
    CHECK_EQ(wifi_ccmp_key_id(frame, sealed), 0);
    CHECK_EQ(k.next, 0xb5039776e70dull);

    uint8_t copy[128];
    memcpy(copy, frame, sealed);
    wifi_key_t r;
    wifi_key_set(&r, tk, 0, NULL);
    CHECK_EQ(wifi_ccmp_open(&r, frame, sealed), n);
    CHECK(!memcmp(frame, plain, n));
    CHECK_EQ(r.seen[16], 0xb5039776e70cull);
    /* The same packet again is a replay. */
    memcpy(frame, copy, sealed);
    CHECK_EQ(wifi_ccmp_open(&r, frame, sealed), 0);
    /* A counter set from an RSC refuses older packets. */
    uint8_t rsc[6] = {0x0c, 0xe7, 0x76, 0x97, 0x03, 0xb5};
    wifi_key_set(&r, tk, 0, rsc);
    memcpy(frame, copy, sealed);
    CHECK_EQ(wifi_ccmp_open(&r, frame, sealed), 0);
    rsc[0] = 0x0b;
    wifi_key_set(&r, tk, 0, rsc);
    memcpy(frame, copy, sealed);
    CHECK_EQ(wifi_ccmp_open(&r, frame, sealed), n);
    /* Wrong key ID, flipped MIC, flipped masked and unmasked header bits. */
    wifi_key_set(&r, tk, 1, NULL);
    memcpy(frame, copy, sealed);
    CHECK_EQ(wifi_ccmp_open(&r, frame, sealed), 0);
    wifi_key_set(&r, tk, 0, NULL);
    memcpy(frame, copy, sealed);
    frame[sealed - 1] ^= 1;
    CHECK_EQ(wifi_ccmp_open(&r, frame, sealed), 0);
    CHECK_EQ(r.seen[16], 0);
    memcpy(frame, copy, sealed);
    frame[1] ^= WIFI_RETRY | WIFI_MORE_DATA;
    frame[22] ^= 0x50; /* sequence number, not fragment */
    CHECK_EQ(wifi_ccmp_open(&r, frame, sealed), n);
    wifi_key_set(&r, tk, 0, NULL);
    memcpy(frame, copy, sealed);
    frame[22] ^= 1; /* fragment number is authenticated */
    CHECK_EQ(wifi_ccmp_open(&r, frame, sealed), 0);
    memcpy(frame, copy, sealed);
    frame[10] ^= 1; /* A2 is in the nonce and the AAD */
    CHECK_EQ(wifi_ccmp_open(&r, frame, sealed), 0);
    memcpy(frame, copy, sealed);
    CHECK_EQ(wifi_ccmp_open(&r, frame, 24 + 15), 0);
    CHECK_EQ(wifi_ccmp_seal(&k, plain, n, n + 15), 0);
    k.next = 1ull << 48;
    CHECK_EQ(wifi_ccmp_seal(&k, plain, n, sizeof plain), 0);
}

int main(void)
{
    sha1();
    hmac();
    pbkdf2();
    prf();
    aes();
    wrap();
    ccm();
    ccmp();
    CHECK(wifi_equal("abc", "abc", 3));
    CHECK(!wifi_equal("abc", "abd", 3));
    TEST_END();
}
