/* NIST CAVP and Wycheproof vectors for SHA-384, SHA-512, AES-GCM, ECDSA
 * and ECDH on P-256 and P-384. tls_vectors.py prints one case per line. */
#include "test.h"
#include "../boot/loader/sha256.h"
#include "../crypto/ec.h"
#include "../crypto/gcm.h"
#include "../crypto/sha512.h"
#include <stdbool.h>
#include <string.h>

enum { LINE = 1 << 17 };
static char line[LINE];
static uint8_t buffers[8][LINE / 2];
static size_t sizes[8];
static unsigned counts[8];

static bool hex(const char *s, uint8_t *out, size_t *size)
{
    size_t n = strlen(s);
    if (!strcmp(s, "-"))
        n = 0;
    if (n % 2)
        return false;
    for (size_t i = 0; i < n / 2; ++i) {
        unsigned v;
        if (sscanf(s + 2 * i, "%2x", &v) != 1)
            return false;
        out[i] = (uint8_t)v;
    }
    *size = n / 2;
    return true;
}

static const ec_curve_t *curve_of(unsigned size)
{
    return size == 32 ? &ec_p256 : &ec_p384;
}

static void digest(unsigned size, const uint8_t *p, size_t n, uint8_t *out)
{
    s3_sha512_t h;
    s3_sha512_begin(&h, size == 48);
    s3_sha512_add(&h, p, n);
    s3_sha512_end(&h, out, size);
}

static void run(char *kind, unsigned size, char **fields, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (!hex(fields[i], buffers[i], &sizes[i])) {
            printf("bad hex in %s\n", kind);
            test_failures++;
            return;
        }
    uint8_t out[1 + 2 * EC_BYTES];
    if (!strcmp(kind, "sha")) {
        digest(size, buffers[0], sizes[0], out);
        CHECK(!memcmp(out, buffers[1], size));
        counts[0]++;
    } else if (!strcmp(kind, "monte")) {
        /* SHAVS section 6.4: MD_i = SHA(MD_{i-3} || MD_{i-2} || MD_{i-1}). */
        uint8_t md[3][64], message[192];
        for (unsigned k = 0; k < 3; ++k)
            memcpy(md[k], buffers[0], size);
        for (unsigned i = 3; i < 1003; ++i) {
            memcpy(message, md[0], size);
            memcpy(message + size, md[1], size);
            memcpy(message + 2 * size, md[2], size);
            memmove(md[0], md[1], size);
            memmove(md[1], md[2], size);
            digest(size, message, 3 * size, md[2]);
        }
        CHECK(!memcmp(md[2], buffers[1], size));
        counts[1]++;
    } else if (!strcmp(kind, "gcm")) {
        /* key iv plain aad cipher tag valid */
        static uint8_t text[LINE / 2];
        uint8_t tag[16];
        bool valid = fields[6][0] == '1';
        if (valid) {
            memcpy(text, buffers[2], sizes[2]);
            s3_gcm_seal(buffers[0], sizes[0], buffers[1], buffers[3], sizes[3], text, sizes[2], tag);
            CHECK(sizes[2] == sizes[4] && !memcmp(text, buffers[4], sizes[4]) && sizes[5] == 16 &&
                  !memcmp(tag, buffers[5], 16));
        }
        memcpy(text, buffers[4], sizes[4]);
        bool opened = sizes[5] == 16 && s3_gcm_open(buffers[0], sizes[0], buffers[1], buffers[3], sizes[3],
                                                    text, sizes[4], buffers[5]);
        CHECK(opened == valid);
        if (valid)
            CHECK(!memcmp(text, buffers[2], sizes[2]));
        else
            CHECK(!memcmp(text, buffers[4], sizes[4]));
        counts[2]++;
    } else if (!strcmp(kind, "ecdsa")) {
        /* point hash r s valid */
        const ec_curve_t *c = curve_of(size);
        ec_point_t q;
        ec_job_t job;
        bool valid = fields[4][0] == '1', ok = false;
        if (ec_point_read(c, &q, buffers[0], sizes[0]) && sizes[2] == size && sizes[3] == size &&
            ec_verify_start(&job, c, &q, buffers[1], sizes[1], buffers[2], buffers[3])) {
            while (!ec_step(&job, 100000)) {}
            ok = ec_verify_result(&job);
        }
        if (ok != valid)
            printf("ecdsa case %u: got %d\n", counts[3], ok);
        CHECK(ok == valid);
        counts[3]++;
    } else if (!strcmp(kind, "ecdh") || !strcmp(kind, "public")) {
        const ec_curve_t *c = curve_of(size);
        ec_job_t job;
        ec_point_t q;
        bool public = kind[0] == 'p', ok = false;
        if (public) {
            /* private point */
            if (ec_scalar_ok(c, buffers[0])) {
                ec_mul_start(&job, c, buffers[0], NULL);
                while (!ec_step(&job, 100000)) {}
                ok = ec_mul_result(&job, out) && sizes[1] == 1 + 2 * size &&
                     !memcmp(out, buffers[1], sizes[1]);
            }
            CHECK(ok);
        } else {
            /* peer private shared valid, where 2 accepts either */
            unsigned valid = (unsigned)(fields[3][0] - '0');
            if (ec_point_read(c, &q, buffers[0], sizes[0]) && ec_scalar_ok(c, buffers[1])) {
                ec_mul_start(&job, c, buffers[1], &q);
                while (!ec_step(&job, 100000)) {}
                ok = ec_mul_result(&job, out) && sizes[2] == size && !memcmp(out + 1, buffers[2], size);
            }
            if (valid != 2 && ok != (valid == 1))
                printf("ecdh case %u: got %d\n", counts[4], ok);
            CHECK(valid == 2 || ok == (valid == 1));
        }
        counts[public ? 5 : 4]++;
    } else {
        printf("unknown kind %s\n", kind);
        test_failures++;
    }
}

int main(void)
{
    while (fgets(line, sizeof line, stdin)) {
        char *fields[10], *kind = strtok(line, " \n");
        unsigned count = 0, size = 0;
        if (!kind)
            continue;
        if (strcmp(kind, "gcm")) {
            char *s = strtok(NULL, " \n");
            size = s ? (unsigned)atoi(s) : 0;
        }
        for (char *f; count < 10 && (f = strtok(NULL, " \n"));)
            fields[count++] = f;
        /* The last field of some kinds is a flag, not hex. */
        unsigned data = count;
        if (!strcmp(kind, "gcm") || !strcmp(kind, "ecdsa") || !strcmp(kind, "ecdh"))
            --data;
        run(kind, size, fields, data);
    }
    printf("%u SHA, %u Monte, %u AES-GCM, %u ECDSA, %u ECDH and %u public key vectors\n", counts[0],
           counts[1], counts[2], counts[3], counts[4], counts[5]);
    CHECK(counts[0] && counts[1] && counts[2] && counts[3] && counts[4] && counts[5]);
    TEST_END();
}
