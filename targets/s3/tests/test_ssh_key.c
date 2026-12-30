/* The names of login keys and OpenSSH's private key files, made here with
 * OpenSSL. Files of ssh-keygen itself are in ssh_interop.py. */
#include "test.h"
#include "../ssh/ed25519.h"
#include "../ssh/key.h"
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdlib.h>
#include <string.h>

static uint8_t file[600];
static size_t size;

static void add(const void *p, size_t n)
{
    CHECK(size + n <= sizeof file);
    memcpy(file + size, p, n);
    size += n;
}

static void add32(uint32_t v)
{
    add((uint8_t[]){(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}, 4);
}

static void string(const void *p, size_t n)
{
    add32((uint32_t)n);
    add(p, n);
}

static void word(const char *s)
{
    string(s, strlen(s));
}

enum { PLAIN, LOCKED, TWO_KEYS, CHECKS, OUTSIDE, INSIDE, HALF, SEED, SHORT, NO_MAGIC };

static void make(const uint8_t key[SSH_KEY], const char *type, int how)
{
    uint8_t other[SSH_KEY];
    memcpy(other, key, SSH_KEY);
    other[40] ^= 1;
    size = 0;
    add(how == NO_MAGIC ? "openssh-key-v2" : "openssh-key-v1", 15);
    word(how == LOCKED ? "aes256-ctr" : "none");
    word(how == LOCKED ? "bcrypt" : "none");
    string("", 0);
    add32(how == TWO_KEYS ? 2 : 1);
    size_t at = size;
    add32(0);
    word(type);
    string((how == OUTSIDE ? other : key) + 32, 32);
    size_t end = size;
    size = at;
    add32((uint32_t)(end - at - 4));
    size = end;
    add32(0);
    add32(0x01020304);
    add32(how == CHECKS ? 0x01020305 : 0x01020304);
    word(type);
    string((how == INSIDE ? other : key) + 32, 32);
    uint8_t both[SSH_KEY];
    memcpy(both, how == HALF ? other : key, SSH_KEY);
    if (how == SEED)
        both[3] ^= 1;
    string(both, how == SHORT ? 32 : SSH_KEY);
    word("somebody");
    for (uint8_t pad = 1; (size - end - 4) % 8; ++pad)
        add(&pad, 1);
    size_t last = size;
    size = end;
    add32((uint32_t)(last - end - 4));
    size = last;
}

static char text[1200];

/* As ssh-keygen writes it: lines of 70. */
static size_t armour(const char *label, const char *ends)
{
    char raw[900];
    int n = EVP_EncodeBlock((unsigned char *)raw, file, (int)size);
    size_t at = (size_t)snprintf(text, sizeof text, "-----BEGIN %s-----%s", label, ends);
    for (int i = 0; i < n; i += 70)
        at += (size_t)snprintf(text + at, sizeof text - at, "%.70s%s", raw + i, ends);
    return at + (size_t)snprintf(text + at, sizeof text - at, "-----END %s-----%s", label, ends);
}

static int read_text(size_t n, uint8_t out[SSH_KEY])
{
    memset(out, 0, SSH_KEY);
    int why = ssh_key_read((uint8_t *)text, n, out);
    for (size_t i = 0; i < n; ++i)
        CHECK(!text[i]); /* Nothing of the file stays. */
    return why;
}

static void files(void)
{
    static const char own[] = "OPENSSH PRIVATE KEY";
    uint8_t key[SSH_KEY], out[SSH_KEY];
    for (unsigned round = 0; round < 8; ++round) {
        CHECK(RAND_bytes(key, 32) == 1);
        ed_public(key, key + 32);
        make(key, "ssh-ed25519", PLAIN);
        CHECK_EQ(read_text(armour(own, round % 2 ? "\r\n" : "\n"), out), 0);
        CHECK(!memcmp(out, key, SSH_KEY));
    }
    static const struct {
        int how, why;
    } bad[] = {{LOCKED, SSH_KEY_LOCKED}, {TWO_KEYS, SSH_KEY_NONE}, {CHECKS, SSH_KEY_NONE}, {OUTSIDE, SSH_KEY_NONE},
               {INSIDE, SSH_KEY_NONE}, {HALF, SSH_KEY_NONE}, {SEED, SSH_KEY_NONE}, {SHORT, SSH_KEY_NONE},
               {NO_MAGIC, SSH_KEY_NONE}};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        make(key, "ssh-ed25519", bad[i].how);
        CHECK_EQ(read_text(armour(own, "\n"), out), bad[i].why);
    }
    /* What it is comes before the password. */
    static const struct {
        const char *type;
        int why;
    } types[] = {{"ssh-rsa", SSH_KEY_RSA}, {"ecdsa-sha2-nistp256", SSH_KEY_ECDSA}, {"ecdsa-sha2-nistp521", SSH_KEY_ECDSA},
                 {"ssh-dss", SSH_KEY_OTHER}, {"sk-ssh-ed25519@openssh.com", SSH_KEY_OTHER}, {"", SSH_KEY_OTHER}};
    for (unsigned i = 0; i < sizeof types / sizeof *types; ++i)
        for (int how = PLAIN; how <= LOCKED; ++how) {
            make(key, types[i].type, how);
            CHECK_EQ(read_text(armour(own, "\n"), out), types[i].why);
        }
    /* Other files that people have. */
    static const struct {
        const char *label;
        int why;
    } labels[] = {{"RSA PRIVATE KEY", SSH_KEY_RSA}, {"EC PRIVATE KEY", SSH_KEY_ECDSA}, {"DSA PRIVATE KEY", SSH_KEY_OTHER},
                  {"ENCRYPTED PRIVATE KEY", SSH_KEY_LOCKED}, {"PRIVATE KEY", SSH_KEY_NONE}, {"CERTIFICATE", SSH_KEY_NONE}};
    for (unsigned i = 0; i < sizeof labels / sizeof *labels; ++i) {
        make(key, "ssh-ed25519", PLAIN);
        CHECK_EQ(read_text(armour(labels[i].label, "\n"), out), labels[i].why);
    }
    strcpy(text, SSH_KEY_LINE "AAAA cardputer\n");
    CHECK_EQ(read_text(strlen(text), out), SSH_KEY_NONE);
    CHECK_EQ(read_text(0, out), SSH_KEY_NONE);
    /* Cut anywhere, in the text and before the base64, and any byte changed. */
    make(key, "ssh-ed25519", PLAIN);
    size_t whole = size, all = armour(own, "\n");
    for (size_t n = 0; n < all - 30; ++n) {
        size = whole;
        armour(own, "\n");
        uint8_t *exact = malloc(n + 1); /* The sanitizer sees a byte too far. */
        CHECK(exact);
        memcpy(exact, text, n);
        CHECK(ssh_key_read(exact, n, out) == SSH_KEY_NONE);
        free(exact);
    }
    for (size_t n = 1; n < whole; ++n) {
        size = n;
        int why = read_text(armour(own, "\n"), out);
        /* The private half is there, and what comes after it is a comment. */
        CHECK(why == SSH_KEY_NONE);
        size = whole;
    }
    for (size_t at = 0; at < whole; ++at)
        for (unsigned bit = 0; bit < 8; bit += 7) {
            size = whole;
            file[at] ^= (uint8_t)(1u << bit);
            int why = read_text(armour(own, "\n"), out);
            file[at] ^= (uint8_t)(1u << bit);
            CHECK(why || !memcmp(out, key, SSH_KEY));
        }
}

static void names(void)
{
    uint8_t blob[51] = {0, 0, 0, 11, 's', 's', 'h', '-', 'e', 'd', '2', '5', '5', '1', '9', 0, 0, 0, 32}, key[32];
    char line[120], name[120], tail[SSH_KEY_TAIL + 1];
    for (unsigned round = 0; round < 200; ++round) {
        CHECK(RAND_bytes(blob + 19, 32) == 1);
        if (round < 2)
            memset(blob + 19, round ? 0xff : 0, 32);
        ssh_key_tail(blob + 19, tail);
        /* The line as OpenSSL has the base64 of the whole. */
        strcpy(line, "ssh-ed25519 ");
        EVP_EncodeBlock((unsigned char *)line + 12, blob, sizeof blob);
        snprintf(name, sizeof name, SSH_KEY_LINE "%s", tail);
        CHECK(!strcmp(line, name));
        unsigned slot = round % SSH_KEY_SLOTS + 1;
        snprintf(name, sizeof name, "%u %s%s", slot, tail, (const char *[]){"", "\n", "\r\nx", "\nkey"}[round % 4]);
        CHECK(ssh_key_named(name, key) == slot && !memcmp(key, blob + 19, 32));
    }
    static const char *const wrong[] = {"", "1", "1 ", "0 %s", "17 %s", "01 %s", "99999999999 %s", " 1 %s", "1  %s", "x %s", "-1 %s",
                                        "1\t%s", "1 %s ", "1 %sA", "1 %.42s", "1 Q%.42s", "1 =%.42s", "1 %.42s=", "1 %.42s\n"};
    memset(key, 7, 32);
    ssh_key_tail(key, tail);
    for (unsigned i = 0; i < sizeof wrong / sizeof *wrong; ++i) {
        strcpy(name, wrong[i]);
        char *at = strchr(name, '%');
        if (at) {
            size_t take = at[1] == '.' ? 42 : 43;
            char rest[4];
            strcpy(rest, at + (take == 42 ? 5 : 2));
            memcpy(at, tail, take);
            strcpy(at + take, rest);
        }
        CHECK_EQ(ssh_key_named(name, key), 0);
    }
}

int main(void)
{
    names();
    files();
    TEST_END();
}
