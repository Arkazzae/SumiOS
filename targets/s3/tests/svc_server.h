/* A local OpenSSL server, the platform under the services and a signer, for the
 * tests of what the services fetch from GitHub. Included by one test file each. */
#pragma once
#include <netinet/in.h>
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
/* glibc's <netinet/in.h> defines the IP_MTU socket option, which this test
 * does not use and which would replace the stack's IP_MTU in ip.h. */
#undef IP_MTU
#include "tls_chain.h"
#include "svc_posix.h"
#include "../fiber.h"
#include "../svc/net.h"
#include "../svc/svc.h"
#include "../svc/tasks.h"
#include "../../../sdk/package.h"
#include "board/keyboard.h"
#include "radio/radio.h"
#include "system/settings.h"
#include "update/keys.h"
#include "update/update.h"

#ifndef SVC_TEST_KEY_FILE
#error "the build passes the per-build signing key"
#endif

enum { DAY = 86400 };
#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: required %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

/* ---- Server ------------------------------------------------------------ */

enum { RESOURCES = 64, BODY_MAX = 1024 * 1024 };

typedef struct {
    char path[200];
    int status;
    size_t at, size;
    size_t cut;      /* close after this many body bytes, without close_notify */
    int stall_ms;    /* wait this long before the body */
} resource_t;

typedef struct {
    resource_t r[RESOURCES];
    volatile unsigned count, requests, refs;
    size_t used;
    uint8_t bodies[BODY_MAX];
} shared_t;

static shared_t *shared;
static pid_t server_pid;
static uint16_t server_port;

static void serve_clear(void)
{
    shared->count = 0;
    shared->used = 0;
    shared->requests = shared->refs = 0;
}

static resource_t *serve(const char *path, int status, const void *body, size_t size)
{
    REQUIRE(shared->count < RESOURCES && size <= BODY_MAX - shared->used);
    resource_t *r = &shared->r[shared->count++];
    *r = (resource_t){.status = status, .at = shared->used, .size = size};
    snprintf(r->path, sizeof r->path, "%s", path);
    if (size)
        memcpy(shared->bodies + shared->used, body, size);
    shared->used += size;
    return r;
}

static void out(SSL *ssl, const void *s, size_t n)
{
    const uint8_t *p = s;
    while (n) {
        int w = SSL_write(ssl, p, n > 16384 ? 16384 : (int)n);
        if (w <= 0)
            return;
        p += w;
        n -= (size_t)w;
    }
}

static void handle(SSL_CTX *ctx, int fd)
{
    SSL *ssl = SSL_new(ctx);
    SSL_set_fd(ssl, fd);
    if (SSL_accept(ssl) != 1) {
        SSL_free(ssl);
        return;
    }
    char head[2048];
    size_t n = 0;
    while (n < sizeof head - 1 && (n < 4 || memcmp(head + n - 4, "\r\n\r\n", 4))) {
        if (SSL_read(ssl, head + n, 1) <= 0)
            break;
        head[++n] = 0;
    }
    head[n] = 0;
    shared->requests++;
    char path[200] = "";
    sscanf(head, "GET %199s ", path);
    char *refresh = strstr(path, "?refresh=");
    if (refresh && strlen(refresh + 9) == 8 && strspn(refresh + 9, "0123456789abcdef") == 8) {
        ++shared->refs;
        *refresh = 0;
    }
    const resource_t *found = NULL;
    for (unsigned i = 0; i < shared->count; ++i)
        if (!strcmp(shared->r[i].path, path))
            found = &shared->r[i];
    char line[256];
    if (!found || found->status != 200) {
        int status = found ? found->status : 404;
        snprintf(line, sizeof line, "HTTP/1.1 %d X\r\nContent-Length: 0\r\n\r\n", status);
        out(ssl, line, strlen(line));
    } else {
        snprintf(line, sizeof line, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n", found->size);
        out(ssl, line, strlen(line));
        if (found->stall_ms)
            usleep((useconds_t)found->stall_ms * 1000);
        size_t send = found->cut ? found->cut : found->size;
        out(ssl, shared->bodies + found->at, send);
        if (found->cut) {
            SSL_free(ssl);
            return;
        }
    }
    SSL_shutdown(ssl);
    SSL_free(ssl);
}

static void serve_forever(int listener, SSL_CTX *ctx)
{
    signal(SIGPIPE, SIG_IGN);
    for (;;) {
        int fd = accept(listener, NULL, NULL);
        if (fd < 0)
            continue;
        handle(ctx, fd);
        close(fd);
    }
}

/* A failed REQUIRE must not leave the server holding the output open. */
static void stop_server(void)
{
    if (server_pid > 0) {
        kill(server_pid, SIGTERM);
        waitpid(server_pid, NULL, 0);
        server_pid = 0;
    }
}

static void start_server(const char *cert, const char *key)
{
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(ctx);
    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
    REQUIRE(SSL_CTX_set_ciphersuites(ctx, "TLS_CHACHA20_POLY1305_SHA256"));
    REQUIRE(SSL_CTX_set1_groups_list(ctx, "X25519"));
    REQUIRE(SSL_CTX_use_certificate_file(ctx, cert, SSL_FILETYPE_PEM) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) == 1);
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof a;
    REQUIRE(listener >= 0 && !bind(listener, (struct sockaddr *)&a, sizeof a) && !listen(listener, 8));
    REQUIRE(!getsockname(listener, (struct sockaddr *)&a, &size));
    server_port = ntohs(a.sin_port);
    fflush(stdout);
    server_pid = fork();
    REQUIRE(server_pid >= 0);
    if (!server_pid) {
        serve_forever(listener, ctx);
        _exit(0);
    }
    close(listener);
    SSL_CTX_free(ctx);
    atexit(stop_server);
}

/* ---- Platform hooks ------------------------------------------------------ */

static bool link_online = true, clock_set = true;
static int64_t clock_offset;
static unsigned holds, wakes;
static settings_t settings = {.wifi = true};

void svc_random(void *bytes, size_t size)
{
    REQUIRE(RAND_bytes(bytes, (int)size) == 1);
}

int64_t svc_utc(void)
{
    return clock_set ? time(NULL) + clock_offset : 0;
}

bool svc_net_online(void)
{
    return link_online;
}

bool svc_net_clock_set(void)
{
    return clock_set;
}

void wifi_hold(void)
{
    ++holds;
}

void wifi_release(void)
{
    REQUIRE(holds);
    --holds;
}

const settings_t *settings_current(void)
{
    return &settings;
}

void keyboard_wake(void)
{
    ++wakes;
}

/* ---- Running the tasks -------------------------------------------------- */

static uint32_t virtual_ms;

static uint32_t real_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

/* Step the pool until no task is alive. poke runs between steps. */
static void drive(void (*poke)(void))
{
    uint32_t start = real_ms(), base = virtual_ms;
    for (;;) {
        virtual_ms = base + (real_ms() - start) * 10;
        if (poke)
            poke();
        if (!svc_tasks_step(virtual_ms))
            break;
        REQUIRE(real_ms() - start < 60000);
        if (svc_tasks_due(virtual_ms))
            usleep(300);
    }
    CHECK_EQ(svc_posix_open_count(), 0);
    CHECK_EQ(holds, 0);
}

/* ---- Signing with the per-build key ------------------------------------- */

static EVP_PKEY *signer;
static int key_index;

static void sha256(const void *data, size_t n, uint8_t out[32])
{
    unsigned size = 32;
    REQUIRE(EVP_Digest(data, n, out, &size, EVP_sha256(), NULL) == 1);
}

static void sign(const uint8_t digest[32], uint8_t rs[64])
{
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(signer, NULL);
    uint8_t der[80];
    size_t n = sizeof der;
    REQUIRE(ctx && EVP_PKEY_sign_init(ctx) == 1 && EVP_PKEY_sign(ctx, der, &n, digest, 32) == 1);
    EVP_PKEY_CTX_free(ctx);
    const uint8_t *p = der;
    ECDSA_SIG *s = d2i_ECDSA_SIG(NULL, &p, (long)n);
    REQUIRE(s);
    REQUIRE(BN_bn2binpad(ECDSA_SIG_get0_r(s), rs, 32) == 32);
    REQUIRE(BN_bn2binpad(ECDSA_SIG_get0_s(s), rs + 32, 32) == 32);
    ECDSA_SIG_free(s);
}

static void hex(char *out, const uint8_t *bytes, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        snprintf(out + 2 * i, 3, "%02x", bytes[i]);
}

/* ---- Start and end ------------------------------------------------------- */

static chain_cert_t server_ca, server_leaf;

static void begin_server(void)
{
    signal(SIGPIPE, SIG_IGN);
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    REQUIRE(shared != MAP_FAILED);
    FILE *k = fopen(SVC_TEST_KEY_FILE, "r");
    REQUIRE(k && (signer = PEM_read_PrivateKey(k, NULL, NULL, NULL)));
    fclose(k);
    key_index = (int)(sizeof KEYS / sizeof *KEYS) - 1;
    REQUIRE(key_index >= 2);

    int64_t now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS store test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY,
    };
    chain_spec_t service = {
        .name = "raw.githubusercontent.com",
        .san = "DNS:raw.githubusercontent.com,DNS:api.github.com,DNS:updates.example.test,DNS:mirror.example.test",
        .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature",
        .purpose = "serverAuth", .from = now - DAY, .until = now + 90 * DAY,
    };
    REQUIRE(chain_make(&server_ca, &authority, NULL) && chain_make(&server_leaf, &service, &server_ca));
    svc_trust_test_ca(server_ca.der, server_ca.size);
    /* The server's files go next to the signing key, in the build folder. */
    char dir[200], cert[sizeof dir + 32], key[sizeof dir + 32];
    snprintf(dir, sizeof dir, "%s", SVC_TEST_KEY_FILE);
    char *slash = strrchr(dir, '/');
    REQUIRE(slash);
    *slash = 0;
    snprintf(cert, sizeof cert, "%s/leaf-%d.pem", dir, (int)getpid());
    snprintf(key, sizeof key, "%s/leaf-%d.key", dir, (int)getpid());
    REQUIRE(chain_write(&server_leaf, cert, key));
    start_server(cert, key);
    unlink(cert);
    unlink(key);
    static const char *const hosts[] = {"raw.githubusercontent.com", "updates.example.test",
                                        "mirror.example.test", "api.github.com"};
    for (size_t i = 0; i < sizeof hosts / sizeof *hosts; ++i)
        svc_posix_route(hosts[i], 443, server_port);
}

static void end_server(void)
{
    stop_server();
    EVP_PKEY_free(signer);
    chain_free(&server_ca);
    chain_free(&server_leaf);
}
