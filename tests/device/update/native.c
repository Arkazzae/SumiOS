/* Identical verifier on the host and the emulated S3. */
#include <string.h>
#include "update/verify.h"
#include "update/p256.h"
#include "update_vectors.h"

#ifdef __XTENSA__
#include "boot/uart.h"
#include "boot/loader/trial.h"
extern volatile unsigned stack_guard[];
#define CHECK(c) do { if (!(c)) { emit("!update " #c "\n"); return; } } while (0)
void probe(void)
#else
#include "test.h"
#define emit(s) ((void)0)
int main(void)
#endif
{
#ifdef __XTENSA__
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
#endif
    static s3_update_t check;
    uint8_t digest[32], key[65], sig[64];
    for (unsigned n = 0; n <= 130; ++n) {
        s3_sha256_begin(&check.hash);
        for (unsigned j = 0; j < n; ++j)
            s3_sha256_add(&check.hash, sample_update + j, 1);
        s3_sha256_end(&check.hash, digest);
        CHECK(!memcmp(digest, hashes + n * 32, 32));
    }
    s3_sha256_begin(&check.hash);
    s3_sha256_add(&check.hash, "sample", 6);
    s3_sha256_end(&check.hash, digest);
    CHECK(s3_verify_p256(sample_key, digest, sample_signature));
    memcpy(key, sample_key, sizeof key);
    key[0] = 2;
    CHECK(!s3_verify_p256(key, digest, sample_signature));
    key[0] = 4;
    key[33] ^= 1;
    CHECK(!s3_verify_p256(key, digest, sample_signature));
    memset(key + 1, 0xff, 32);
    CHECK(!s3_verify_p256(key, digest, sample_signature));
    for (unsigned at = 0; at < 64; at += 32) {
        memcpy(sig, sample_signature, sizeof sig);
        memset(sig + at, 0, 32);
        CHECK(!s3_verify_p256(sample_key, digest, sig));
        memcpy(sig + at, group_order, 32);
        CHECK(!s3_verify_p256(sample_key, digest, sig));
    }
    emit("@update-vector\n");

    s3_update_begin(&check);
    update_description_t d;
    CHECK(update_trust(&check.io, S3_RELEASE_BOARD, release_text, sizeof release_text,
                       release_signature, sizeof release_signature, &d) == UPDATE_OK);
    CHECK(update_trust(&check.io, "other", release_text, sizeof release_text,
                       release_signature, sizeof release_signature, &d) == UPDATE_WRONG_BOARD);
    CHECK(update_trust(&check.io, S3_RELEASE_BOARD, release_text, sizeof release_text - 1,
                       release_signature, sizeof release_signature, &d) == UPDATE_BAD_SIGNATURE);
    emit("@update-public\n");

    for (unsigned at = 0; at < sizeof sample_update;) {
        unsigned n = sizeof sample_update - at;
        if (n > 509)
            n = 509;
        CHECK(s3_update_feed(&check, sample_update + at, n) == UPDATE_OK);
        at += n;
    }
    CHECK(s3_update_end(&check) == UPDATE_OK);
    CHECK(!strcmp(check.file.d.version, "1.2.3-rc.7"));
    CHECK(s3_update_end(&check) == UPDATE_STOPPED);
    emit("@update-file\n");
    s3_update_begin(&check);
    CHECK(s3_update_feed(&check, sample_update, sizeof sample_update - 1) == UPDATE_OK);
    CHECK(s3_update_end(&check) == UPDATE_CUT);
    s3_update_begin(&check);
    CHECK(s3_update_feed(&check, sample_update, sizeof sample_update - 1) == UPDATE_OK);
    uint8_t last = sample_update[sizeof sample_update - 1] ^ 1;
    CHECK(s3_update_feed(&check, &last, 1) == UPDATE_OK);
    CHECK(s3_update_end(&check) == UPDATE_DAMAGED);

#ifdef __XTENSA__
    for (unsigned i = 0; i < 16; ++i)
        CHECK(stack_guard[i] == 0xace0face);
    s3_confirm_boot();
    emit("@update-done\n");
#else
    /* Every split near the header boundaries and an extra trailing byte. */
    for (unsigned split = 0; split < 415; split += 7) {
        s3_update_begin(&check);
        CHECK(s3_update_feed(&check, sample_update, split) == UPDATE_OK);
        CHECK(s3_update_feed(&check, sample_update + split, sizeof sample_update - split) == UPDATE_OK);
        CHECK(s3_update_end(&check) == UPDATE_OK);
    }
    s3_update_begin(&check);
    CHECK(s3_update_feed(&check, sample_update, sizeof sample_update) == UPDATE_OK);
    CHECK(s3_update_feed(&check, &last, 1) == UPDATE_DAMAGED);
    CHECK(s3_update_end(&check) == UPDATE_DAMAGED);
    for (unsigned i = 0; i < sizeof sig; ++i) {
        memcpy(sig, sample_signature, sizeof sig);
        sig[i] ^= 1;
        CHECK(!s3_verify_p256(sample_key, digest, sig));
    }
    TEST_END();
#endif
}
