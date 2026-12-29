/* The SSH client against the scripted server over a socket pair: every
 * host key, kex and cipher, the login, the answer limit, the messages a
 * real server adds, and one broken byte or rule at a time. Packets on
 * their own against OpenSSL, and the fingerprint format. */
#include "test.h"
#include "ssh_server.h"
#include "../ssh/ssh.h"
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

static unsigned yields, stop_at;

static int io_read(void *context, void *data, size_t size)
{
    ssize_t n = read(*(int *)context, data, size);
    return n > 0 ? (int)n : n == 0 ? 0 : -1;
}

static bool io_write(void *context, const void *data, size_t size)
{
    const uint8_t *p = data;
    while (size) {
        ssize_t n = write(*(int *)context, p, size);
        if (n <= 0)
            return false;
        p += n;
        size -= (size_t)n;
    }
    return true;
}

static bool io_yield(void *context)
{
    (void)context;
    return ++yields != stop_at;
}

static void io_random(void *data, size_t size)
{
    REQUIRE(RAND_bytes(data, (int)size) == 1);
}

static ssh_t session;
static char answer[20000];
static char pin[64];

/* Runs a job against a server set up by the caller. */
static int run(server_t *srv, ssh_job_t *job)
{
    int pair[2];
    REQUIRE(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
    struct timeval limit = {10, 0};
    setsockopt(pair[0], SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    setsockopt(pair[1], SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(pair[0], SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
    setsockopt(pair[1], SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    server_start(srv, pair[1]);
    ssh_io_t io = {io_read, io_write, io_yield, io_random, &pair[0]};
    if (!job->out) {
        job->out = answer;
        if (!job->limit)
            job->limit = 8192;
    }
    if (!job->user)
        job->user = "tester";
    if (!job->password)
        job->password = "right password";
    if (!job->command)
        job->command = "uname -a";
    if (!job->pin) {
        server_fingerprint(srv->host, pin);
        job->pin = pin;
    }
    int r = ssh_run(&session, &io, job);
    shutdown(pair[0], SHUT_RDWR);
    server_wait();
    close(pair[0]);
    /* Nothing secret stays behind. */
    static const ssh_t zero;
    CHECK(!memcmp(&session, &zero, sizeof zero));
    return r;
}

static const char OUTPUT[] = "Linux test 6.1.0 x86_64 GNU/Linux\n";

static server_t plain(int host)
{
    return (server_t){.host = host, .password = "right password", .output = OUTPUT,
                      .output_size = sizeof OUTPUT - 1, .status = 0};
}

/* Every host key with every cipher and kex the client offers. */
static void matrix(void)
{
    static const struct {
        int host;
        uint8_t mask;
    } hosts[] = {{SERVER_ED25519, SSH_HOST_ED25519}, {SERVER_ECDSA, SSH_HOST_P256},
                 {SERVER_RSA, SSH_HOST_RSA512}, {SERVER_RSA, SSH_HOST_RSA256}};
    static const uint8_t ciphers[] = {SSH_CIPHER_CHACHA, SSH_CIPHER_AES128, SSH_CIPHER_AES256};
    static const uint8_t kexes[] = {SSH_KEX_X25519, SSH_KEX_X25519_LIBSSH, SSH_KEX_P256};
    static const char *const kex_names[] = {"curve25519-sha256", "curve25519-sha256@libssh.org",
                                            "ecdh-sha2-nistp256"};
    for (unsigned h = 0; h < 4; ++h)
        for (unsigned c = 0; c < 3; ++c)
            for (unsigned k = 0; k < 3; ++k) {
                server_t srv = plain(hosts[h].host);
                ssh_job_t job = {.host = hosts[h].mask, .cipher = ciphers[c], .kex = kexes[k]};
                unsigned before = yields;
                CHECK_EQ(run(&srv, &job), SSH_OK);
                CHECK_EQ(job.error, SSH_E_NONE);
                CHECK_EQ(job.used, sizeof OUTPUT - 1);
                CHECK(!memcmp(answer, OUTPUT, sizeof OUTPUT - 1));
                CHECK_EQ(job.chosen_host, hosts[h].mask);
                CHECK_EQ(job.chosen_cipher, ciphers[c]);
                CHECK_EQ(job.chosen_kex, kexes[k]);
                CHECK(!strcmp(srv.kex_used, kex_names[k]));
                CHECK(!strcmp(job.fingerprint, pin));
                CHECK(srv.password_seen && srv.authenticated && srv.eof_seen && srv.close_seen &&
                      srv.disconnect_seen);
                CHECK(!strcmp(srv.command, "uname -a") && !strcmp(srv.user, "tester"));
                CHECK_EQ(srv.window, 8192);
                CHECK_EQ(srv.max_packet, SSH_DATA_MAX);
                /* Long work yields: kex, then the signature. */
                CHECK(yields - before >= 20);
            }
    /* With everything offered the first of each list wins. */
    server_t srv = plain(SERVER_ED25519);
    ssh_job_t job = {0};
    CHECK_EQ(run(&srv, &job), SSH_OK);
    CHECK_EQ(job.chosen_kex, SSH_KEX_X25519);
    CHECK_EQ(job.chosen_cipher, SSH_CIPHER_CHACHA);
    CHECK(!strcmp(srv.cipher_used, "chacha20-poly1305@openssh.com"));
}

static void logins(void)
{
    /* A wrong pin: denied before any credential is sent. */
    server_t srv = plain(SERVER_ED25519);
    ssh_job_t job = {.pin = "SHA256:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK_EQ(job.error, SSH_E_PIN);
    CHECK(!srv.logins && !srv.password_seen);
    char other[64];
    server_fingerprint(SERVER_ECDSA, other);
    srv = plain(SERVER_ED25519);
    job = (ssh_job_t){.pin = other};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK(!srv.logins);
    /* A wrong password. */
    srv = plain(SERVER_ECDSA);
    job = (ssh_job_t){.password = "wrong password"};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK_EQ(job.error, SSH_E_AUTH);
    CHECK(srv.password_seen && !srv.authenticated && srv.logins == 1);
    /* A password that must change first. */
    srv = plain(SERVER_ED25519);
    srv.change_password = true;
    job = (ssh_job_t){0};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK_EQ(job.error, SSH_E_AUTH);
    /* A key. The password beside it is never sent, with success or without. */
    uint8_t key[64], other_key[64];
    for (int i = 0; i < 2; ++i) {
        uint8_t *k = i ? other_key : key;
        io_random(k, 32);
        ed_public(k, k + 32);
    }
    srv = plain(SERVER_RSA);
    srv.password = NULL;
    srv.user_key = key + 32;
    job = (ssh_job_t){.key = key};
    CHECK_EQ(run(&srv, &job), SSH_OK);
    CHECK(srv.authenticated && !srv.password_seen && srv.logins == 1);
    srv = plain(SERVER_RSA);
    srv.user_key = key + 32;
    job = (ssh_job_t){.key = other_key};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK(job.error == SSH_E_AUTH && srv.logins == 1 && !srv.password_seen && !srv.authenticated);
    /* A wrong pin: not even the public half. */
    srv = plain(SERVER_ED25519);
    srv.user_key = key + 32;
    job = (ssh_job_t){.key = key, .pin = other};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK(job.error == SSH_E_PIN && !srv.logins);
    /* A public half of another key: nothing is signed for it. */
    uint8_t mixed[64];
    memcpy(mixed, key, 32);
    memcpy(mixed + 32, other_key + 32, 32);
    srv = plain(SERVER_ED25519);
    srv.user_key = other_key + 32;
    job = (ssh_job_t){.key = mixed};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK(job.error == SSH_E_KEY && !srv.logins);
    /* A user, password and command too long for a packet. */
    static char longer[2000];
    memset(longer, 'x', sizeof longer - 1);
    srv = plain(SERVER_ED25519);
    job = (ssh_job_t){.password = longer};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK_EQ(job.error, SSH_E_TOO_LONG);
    CHECK(!srv.password_seen);
    srv = plain(SERVER_ED25519);
    job = (ssh_job_t){.key = key, .user = longer};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK(job.error == SSH_E_TOO_LONG && !srv.logins);
    /* Stopped in the middle of the signature. */
    unsigned before = yields;
    srv = plain(SERVER_ED25519);
    srv.user_key = key + 32;
    job = (ssh_job_t){.key = key};
    CHECK_EQ(run(&srv, &job), SSH_OK);
    unsigned all = yields - before;
    CHECK(all > 512 / 10 + 20);
    stop_at = yields + all - 20;
    srv = plain(SERVER_ED25519);
    srv.user_key = key + 32;
    job = (ssh_job_t){.key = key};
    CHECK_EQ(run(&srv, &job), SSH_DENIED);
    CHECK(job.error == SSH_E_STOPPED && !srv.logins);
    stop_at = 0;
}

static void outputs(void)
{
    /* Larger than the answer: the window stops the server at the limit. */
    static char big[12000];
    for (size_t i = 0; i < sizeof big; ++i)
        big[i] = (char)('a' + i % 26);
    server_t srv = plain(SERVER_ED25519);
    srv.output = big;
    srv.output_size = sizeof big;
    ssh_job_t job = {.limit = 5000};
    CHECK_EQ(run(&srv, &job), SSH_OK);
    CHECK_EQ(job.used, 5000);
    CHECK(!memcmp(answer, big, 5000));
    CHECK_EQ(srv.window, 5000);
    /* Exactly the limit, then EOF. */
    srv = plain(SERVER_ED25519);
    srv.output = big;
    srv.output_size = 4096;
    job = (ssh_job_t){.limit = 4096};
    CHECK_EQ(run(&srv, &job), SSH_OK);
    CHECK_EQ(job.used, 4096);
    /* A command that fails: its stderr follows stdout, the result is the
     * output, as in the release, which ignores the exit status. */
    srv = plain(SERVER_ECDSA);
    srv.output = "partial\n";
    srv.output_size = 8;
    srv.errors = "ls: cannot access 'x': No such file or directory\n";
    srv.status = 2;
    job = (ssh_job_t){.command = "ls x"};
    CHECK_EQ(run(&srv, &job), SSH_OK);
    CHECK_EQ(job.used, 8 + strlen(srv.errors));
    CHECK(!memcmp(answer, "partial\nls: cannot", 18));
    /* Killed by a signal, no output. */
    srv = plain(SERVER_ED25519);
    srv.output = NULL;
    srv.status = -1;
    job = (ssh_job_t){0};
    CHECK_EQ(run(&srv, &job), SSH_OK);
    CHECK_EQ(job.used, 0);
    /* Every message a chatty OpenSSH sends: a line before the version, a
     * banner, IGNORE, DEBUG, ext-info, a global request and a channel
     * request that want replies. */
    srv = plain(SERVER_RSA);
    srv.chatty = true;
    job = (ssh_job_t){0};
    CHECK_EQ(run(&srv, &job), SSH_OK);
    CHECK_EQ(job.used, sizeof OUTPUT - 1);
    CHECK(srv.request_refused && srv.channel_request_refused);
    /* The connection cut in the middle: what came stays, the run fails. */
    srv = plain(SERVER_ED25519);
    srv.output = big;
    srv.output_size = 3000;
    srv.cut = true;
    job = (ssh_job_t){0};
    CHECK_EQ(run(&srv, &job), SSH_FAILED);
    CHECK_EQ(job.error, SSH_E_IO);
    CHECK_EQ(job.used, 1500);
    CHECK(job.running);
    /* The channel or the command refused. */
    srv = plain(SERVER_ED25519);
    srv.refuse_open = true;
    job = (ssh_job_t){0};
    CHECK_EQ(run(&srv, &job), SSH_FAILED);
    CHECK_EQ(job.error, SSH_E_CHANNEL);
    srv = plain(SERVER_ED25519);
    srv.refuse_exec = true;
    job = (ssh_job_t){0};
    CHECK_EQ(run(&srv, &job), SSH_FAILED);
    CHECK_EQ(job.error, SSH_E_CHANNEL);
}

/* Breaks in the first encrypted packets are read for the login, and the
 * release denies whatever stops its login. */
static void refuse(server_t srv, ssh_job_t job, int error)
{
    int r = run(&srv, &job);
    CHECK_EQ(r, error == SSH_E_MAC || srv.big_packet ? SSH_DENIED : SSH_FAILED);
    /* A wrong ChaCha20 nonce garbles the length before the tag is seen. */
    CHECK(job.error == error || (error == SSH_E_MAC && job.error == SSH_E_PACKET));
    CHECK(!srv.logins && !srv.password_seen);
}

/* One broken byte or rule at a time, each refused. */
static void mutations(void)
{
    static const uint8_t ciphers[] = {SSH_CIPHER_CHACHA, SSH_CIPHER_AES128, SSH_CIPHER_AES256};
    for (int host = SERVER_ED25519; host <= SERVER_RSA; ++host) {
        for (int byte = 1; byte <= 64; byte += 21) {
            server_t srv = plain(host);
            srv.flip_signature = byte;
            refuse(srv, (ssh_job_t){0}, SSH_E_SIGNATURE);
        }
        server_t srv = plain(host);
        srv.wrong_hash = true;
        refuse(srv, (ssh_job_t){0}, SSH_E_SIGNATURE);
    }
    /* ssh-rsa named in a signature for rsa-sha2-512. */
    server_t srv = plain(SERVER_RSA);
    srv.ssh_rsa_signature = true;
    refuse(srv, (ssh_job_t){0}, SSH_E_SIGNATURE);
    /* A 1024-bit RSA host key. */
    srv = plain(SERVER_RSA1024);
    refuse(srv, (ssh_job_t){0}, SSH_E_HOST_KEY);
    for (unsigned c = 0; c < 3; ++c) {
        /* A flipped byte in the first encrypted packet: the tag fails. */
        srv = plain(SERVER_ED25519);
        srv.flip_packet = true;
        refuse(srv, (ssh_job_t){.cipher = ciphers[c]}, SSH_E_MAC);
        /* Sequence numbers kept across NEWKEYS, as without strict kex:
         * ChaCha20's nonce no longer matches. AES-GCM counts its own
         * nonce instead, so skip one there. */
        srv = plain(SERVER_ED25519);
        if (ciphers[c] == SSH_CIPHER_CHACHA)
            srv.no_seq_reset = true;
        else
            srv.skip_gcm_nonce = true;
        refuse(srv, (ssh_job_t){.cipher = ciphers[c]}, SSH_E_MAC);
    }
    /* Strict kex: none offered, an IGNORE before KEXINIT or inside the
     * exchange (the Terrapin prefix). */
    srv = plain(SERVER_ED25519);
    srv.no_strict = true;
    refuse(srv, (ssh_job_t){0}, SSH_E_STRICT);
    srv = plain(SERVER_ED25519);
    srv.ignore_first = true;
    refuse(srv, (ssh_job_t){0}, SSH_E_STRICT);
    srv = plain(SERVER_ED25519);
    srv.ignore_in_kex = true;
    refuse(srv, (ssh_job_t){0}, SSH_E_STRICT);
    /* Nothing in common, or a guessed kex packet. */
    srv = plain(SERVER_ED25519);
    srv.kex = "diffie-hellman-group14-sha256,ecdh-sha2-nistp384";
    refuse(srv, (ssh_job_t){0}, SSH_E_ALGORITHM);
    srv = plain(SERVER_ED25519);
    srv.ciphers = "aes128-ctr,aes256-cbc";
    refuse(srv, (ssh_job_t){0}, SSH_E_ALGORITHM);
    srv = plain(SERVER_ED25519);
    srv.guess = true;
    refuse(srv, (ssh_job_t){0}, SSH_E_ALGORITHM);
    /* A packet over SSH_PACKET_MAX. */
    srv = plain(SERVER_ED25519);
    srv.big_packet = true;
    refuse(srv, (ssh_job_t){0}, SSH_E_PACKET);
    /* After the login: a rekey, an unknown message, data past the window. */
    srv = plain(SERVER_ED25519);
    srv.rekey = true;
    ssh_job_t job = {0};
    CHECK_EQ(run(&srv, &job), SSH_FAILED);
    CHECK_EQ(job.error, SSH_E_PROTOCOL);
    srv = plain(SERVER_ED25519);
    srv.unknown = true;
    job = (ssh_job_t){0};
    CHECK_EQ(run(&srv, &job), SSH_FAILED);
    CHECK_EQ(job.error, SSH_E_PROTOCOL);
    static char big[3000];
    memset(big, 'z', sizeof big);
    srv = plain(SERVER_ED25519);
    srv.output = big;
    srv.output_size = sizeof big;
    srv.over_window = true;
    job = (ssh_job_t){.limit = 1000};
    CHECK_EQ(run(&srv, &job), SSH_FAILED);
    CHECK_EQ(job.error, SSH_E_PROTOCOL);
}

/* Packets alone: OpenSSL builds the expected bytes from the documents. */
static void packets(void)
{
    for (unsigned cipher = SSH_PLAIN; cipher <= SSH_AES256; ++cipher)
        for (size_t size = 1; size < 300; size += 37) {
            ssh_keys_t a = {.cipher = (uint8_t)cipher, .seq = 5}, b;
            REQUIRE(RAND_bytes(a.key, 64) == 1 && RAND_bytes(a.iv, 12) == 1);
            b = a;
            uint8_t p[400], q[400], pad[32] = {0};
            REQUIRE(RAND_bytes(p + 5, (int)size) == 1);
            memcpy(q, p, sizeof q);
            size_t n = ssh_packet_seal(&a, p, size, sizeof p, pad);
            size_t length = n - 4 - (cipher ? SSH_TAG : 0);
            CHECK(n && a.seq == 6);
            /* Lengths and padding per block. */
            CHECK(cipher ? length % (cipher == SSH_CHACHA ? 8 : 16) == 0 : (4 + length) % 8 == 0);
            if (cipher == SSH_CHACHA) {
                /* PROTOCOL.chacha20poly1305: the length under K_1, the rest
                 * under K_2 from block 1, Poly1305 keyed by K_2's block 0. */
                uint8_t iv[16] = {0}, expect[400], zeros[64] = {0}, poly[64];
                iv[15] = 5;
                int got;
                EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
                memcpy(expect, (uint8_t[]){(uint8_t)(length >> 24), (uint8_t)(length >> 16),
                                           (uint8_t)(length >> 8), (uint8_t)length}, 4);
                expect[4] = (uint8_t)(length - 1 - size);
                memcpy(expect + 5, q + 5, size);
                memset(expect + 5 + size, 0, length - 1 - size);
                REQUIRE(EVP_EncryptInit_ex(c, EVP_chacha20(), NULL, a.key + 32, iv) == 1 &&
                        EVP_EncryptUpdate(c, expect, &got, expect, 4) == 1);
                REQUIRE(EVP_EncryptInit_ex(c, EVP_chacha20(), NULL, a.key, iv) == 1 &&
                        EVP_EncryptUpdate(c, poly, &got, zeros, 64) == 1);
                iv[0] = 1;
                REQUIRE(EVP_EncryptInit_ex(c, EVP_chacha20(), NULL, a.key, iv) == 1 &&
                        EVP_EncryptUpdate(c, expect + 4, &got, expect + 4, (int)length) == 1);
                EVP_MAC *mac = EVP_MAC_fetch(NULL, "POLY1305", NULL);
                EVP_MAC_CTX *m = EVP_MAC_CTX_new(mac);
                size_t tag_size = 16;
                REQUIRE(EVP_MAC_init(m, poly, 32, NULL) == 1 && EVP_MAC_update(m, expect, 4 + length) == 1 &&
                        EVP_MAC_final(m, expect + 4 + length, &tag_size, 16) == 1);
                CHECK(!memcmp(p, expect, n));
                EVP_MAC_CTX_free(m);
                EVP_MAC_free(mac);
                EVP_CIPHER_CTX_free(c);
            } else if (cipher) {
                /* The length is the additional data; the IV counts up. */
                uint8_t expect[400], tag[16];
                int got;
                EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
                memcpy(expect, p, 4);
                expect[4] = (uint8_t)(length - 1 - size);
                memcpy(expect + 5, q + 5, size);
                memset(expect + 5 + size, 0, length - 1 - size);
                REQUIRE(EVP_EncryptInit_ex(c, cipher == SSH_AES128 ? EVP_aes_128_gcm() : EVP_aes_256_gcm(), NULL,
                                           b.key, b.iv) == 1 &&
                        EVP_EncryptUpdate(c, NULL, &got, expect, 4) == 1 &&
                        EVP_EncryptUpdate(c, expect + 4, &got, expect + 4, (int)length) == 1 &&
                        EVP_EncryptFinal_ex(c, expect, &got) == 1 &&
                        EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, tag) == 1);
                CHECK(!memcmp(p + 4, expect + 4, length) && !memcmp(p + 4 + length, tag, 16));
                CHECK(a.iv[11] == (uint8_t)(b.iv[11] + 1) || !a.iv[11]);
                EVP_CIPHER_CTX_free(c);
            }
            /* Opened by the other side, then refused with any change. */
            uint8_t copy[400];
            memcpy(copy, p, n);
            ssh_keys_t r = b;
            size_t rest = ssh_packet_rest(&r, p, sizeof p), payload;
            CHECK_EQ(rest, n - 4);
            CHECK(ssh_packet_open(&r, p, rest, &payload) && payload == size && !memcmp(p + 5, q + 5, size));
            CHECK_EQ(r.seq, 6);
            if (!cipher)
                continue;
            for (size_t at = 4; at < n; at += 7) {
                memcpy(p, copy, n);
                p[at] ^= 0x10;
                r = b;
                CHECK(!ssh_packet_open(&r, p, rest, &payload));
            }
            memcpy(p, copy, n);
            r = b;
            r.seq++;
            if (cipher != SSH_CHACHA)
                r.iv[11]++;
            CHECK(!ssh_packet_rest(&r, p, sizeof p) || !ssh_packet_open(&r, p, rest, &payload));
        }
    /* Lengths out of bounds or off the block. */
    ssh_keys_t k = {0};
    CHECK(!ssh_packet_rest(&k, (const uint8_t[]){0, 0, 0, 4}, 4096));
    CHECK(!ssh_packet_rest(&k, (const uint8_t[]){0, 0, 0, 13}, 4096));
    CHECK(ssh_packet_rest(&k, (const uint8_t[]){0, 0, 0, 12}, 4096) == 12);
    CHECK(!ssh_packet_rest(&k, (const uint8_t[]){0, 0, 0x10, 0x04}, 4096));
    CHECK(!ssh_packet_rest(&k, (const uint8_t[]){0x80, 0, 0, 0x04}, 4096));
    k.cipher = SSH_AES128;
    CHECK(!ssh_packet_rest(&k, (const uint8_t[]){0, 0, 0, 24}, 4096));
    CHECK(ssh_packet_rest(&k, (const uint8_t[]){0, 0, 0, 32}, 4096) == 48);
    CHECK(!ssh_packet_rest(&k, (const uint8_t[]){0, 0, 0x0f, 0xf0}, 4096));
}

/* ssh-keygen -lf of a fixed key prints this. */
static void fingerprint(void)
{
    static const char key[] = "AAAAC3NzaC1lZDI1NTE5AAAAIBXDu5quiUQMiyCyf0hypE980rR8mVqgIoPyRm4FBwjz";
    uint8_t blob[64];
    int n = EVP_DecodeBlock(blob, (const unsigned char *)key, (int)strlen(key));
    REQUIRE(n == 51);
    char out[SSH_FINGERPRINT + 1];
    ssh_fingerprint(blob, 51, out);
    CHECK(!strcmp(out, "SHA256:iRINOkjQLt23q0cIDBIVviDVMD3wW+SMu4D1Y9Q72fo"));
    CHECK_EQ(strlen(out), SSH_FINGERPRINT);
    for (int host = SERVER_ED25519; host <= SERVER_RSA; ++host) {
        char want[64];
        server_fingerprint(host, want);
        CHECK_EQ(strlen(want), SSH_FINGERPRINT);
    }
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN); /* the scripted server may write after the client closes */
    server_keys();
    packets();
    fingerprint();
    matrix();
    logins();
    outputs();
    mutations();
    printf("SSH client: 36 algorithm sets, logins, outputs and %s\n", test_failures ? "FAILURES" : "every mutation refused");
    TEST_END();
}
