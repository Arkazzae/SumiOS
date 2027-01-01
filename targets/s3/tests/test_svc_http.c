/* os_http on the real job layer, room, HTTP client and TLS, on host fibers
 * and a virtual clock, against a local server with a certificate made for
 * the run. Every declared host, and one that is not declared, leads to
 * that server, so a request that should not have left is seen. After each
 * case the page an app lends holds no trace of the account.
 *
 * The card is a text here. test_files.c has the account file on a card.
 * Nothing leaves 127.0.0.1. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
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
#include "test.h"
#include "lockstep.h"
#include "tls_chain.h"
#include "svc_posix.h"
#include "../app_account.h"
#include "../svc/access.h"
#include "../svc/net.h"
#include "../svc/room.h"
#include "../svc/rules.h"
#include "../svc/svc.h"
#include "../svc/system.h"
#include "../svc/tasks.h"
#include "../svc/toolkit.h"
#include "board/keyboard.h"
#include "direct.h"
#include "radio/radio.h"
#include "sumios/http.h"
#include "system/services.h"
#include "system/settings.h"
#include "../../../tests/device/svc_qemu/app/asks.h"
#define app_network asker_section
#include "asker_network.h"
#undef app_network

enum { DAY = 86400, REPLIES = 5, REPLY_MAX = 40960, HANG_MS = 60000 };

#define REQUIRE(cond)                                                \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("%s:%d: required %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                      \
        }                                                            \
    } while (0)

/* ---- The server ---- */

enum { SEND, CUT, STALL };

typedef struct {
    char match[96]; /* "GET a.example.test/path" */
    int mode;
    size_t size;
    char bytes[REPLY_MAX];
} reply_t;

typedef struct {
    reply_t replies[REPLIES];
    volatile int connections, refused;
    /* "GET a.example.test/path [Bearer x]" for each request, a line each. */
    char log[4096], request[16384];
    volatile size_t request_size;
} shared_t;

static shared_t *shared;
static pid_t server_pid;
static uint16_t server_port;

static bool read_request(SSL *ssl)
{
    size_t n = 0, need = 0;
    char *r = shared->request;
    while (n < sizeof shared->request - 1) {
        if (SSL_read(ssl, r + n, 1) <= 0)
            return false;
        r[++n] = 0;
        if (!need && n >= 4 && !memcmp(r + n - 4, "\r\n\r\n", 4)) {
            const char *length = strstr(r, "\r\nContent-Length: ");
            need = n + (length ? strtoul(length + 18, NULL, 10) : 0);
        }
        if (need && n >= need)
            break;
    }
    shared->request_size = n;
    return true;
}

static void between(char *to, size_t cap, const char *from, const char *start, char end)
{
    const char *at = strstr(from, start);
    size_t n = 0;
    for (at = at ? at + strlen(start) : ""; *at && *at != end && n + 1 < cap; ++at)
        to[n++] = *at;
    to[n] = 0;
}

static void handle(SSL_CTX *ctx, int fd)
{
    SSL *ssl = SSL_new(ctx);
    SSL_set_fd(ssl, fd);
    lockstep_tls(ssl, fd, true);
    if (SSL_accept(ssl) != 1) {
        shared->refused++;
        SSL_free(ssl);
        return;
    }
    if (read_request(ssl)) {
        char method[16], path[600], host[256], auth[256], key[900];
        snprintf(method, sizeof method, "%.*s", (int)strcspn(shared->request, " "), shared->request);
        between(path, sizeof path, shared->request, " ", ' ');
        between(host, sizeof host, shared->request, "\r\nHost: ", '\r');
        between(auth, sizeof auth, shared->request, "\r\nAuthorization: ", '\r');
        snprintf(key, sizeof key, "%s %s%s", method, host, path);
        size_t at = strlen(shared->log);
        snprintf(shared->log + at, sizeof shared->log - at, "%.300s [%s]\n", key, auth);
        const reply_t *reply = NULL;
        for (int i = 0; i < REPLIES && !reply; ++i)
            if (shared->replies[i].match[0] &&
                !strncmp(key, shared->replies[i].match, strlen(shared->replies[i].match)))
                reply = &shared->replies[i];
        if (reply) {
            if (reply->size)
                SSL_write(ssl, reply->bytes, (int)reply->size);
            char b;
            if (reply->mode == STALL)
                while (SSL_read(ssl, &b, 1) > 0) {}
            else if (reply->mode == SEND && !SSL_shutdown(ssl))
                SSL_shutdown(ssl);
        }
    }
    SSL_free(ssl);
}

static void stop_server(void)
{
    if (server_pid > 0) {
        kill(server_pid, SIGKILL);
        waitpid(server_pid, NULL, 0);
        server_pid = 0;
    }
}

static void start_server(const chain_cert_t *leaf)
{
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(ctx && SSL_CTX_use_certificate(ctx, leaf->cert) == 1 &&
            SSL_CTX_use_PrivateKey(ctx, leaf->key) == 1);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t size = sizeof a;
    REQUIRE(fd >= 0 && !bind(fd, (struct sockaddr *)&a, sizeof a) && !listen(fd, 8) &&
            !getsockname(fd, (struct sockaddr *)&a, &size));
    server_port = ntohs(a.sin_port);
    fflush(stdout);
    pid_t parent = getpid();
    int worker = lockstep_spawn();
    server_pid = fork();
    REQUIRE(server_pid >= 0);
    if (!server_pid) {
        lockstep_become(worker);
        signal(SIGPIPE, SIG_IGN);
        while (getppid() == parent) {
            struct pollfd ready = {fd, POLLIN, 0};
            if (lockstep_poll(&ready, 1, 1000) <= 0)
                continue;
            int c = accept(fd, NULL, NULL);
            if (c < 0)
                continue;
            lockstep_accepted(c);
            struct timeval limit = {HANG_MS / 1000, 0};
            setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
            shared->connections++;
            handle(ctx, c);
            lockstep_closing(c);
            close(c);
        }
        _exit(0);
    }
    atexit(stop_server);
    close(fd);
    SSL_CTX_free(ctx);
}

static void raw(int i, const char *match, int mode, const char *head, const void *body, size_t size)
{
    reply_t *r = &shared->replies[i];
    size_t n = strlen(head);
    REQUIRE(strlen(match) < sizeof r->match && n + size <= sizeof r->bytes);
    strcpy(r->match, match);
    r->mode = mode;
    memcpy(r->bytes, head, n);
    if (size)
        memcpy(r->bytes + n, body, size);
    r->size = n + size;
    if (i + 1 < REPLIES)
        shared->replies[i + 1].match[0] = 0;
}

static void answer(int i, const char *match, const char *status, const char *text)
{
    char head[256];
    snprintf(head, sizeof head, "HTTP/1.1 %s\r\nContent-Type: Application/JSON; charset=utf-8\r\n"
             "Content-Length: %zu\r\n\r\n", status, strlen(text));
    raw(i, match, SEND, head, text, strlen(text));
}

static void redirect(int i, const char *match, const char *status, const char *location)
{
    char head[800];
    snprintf(head, sizeof head, "HTTP/1.1 %s\r\nLocation: %s\r\nContent-Length: 0\r\n\r\n", status,
             location);
    raw(i, match, SEND, head, NULL, 0);
}

/* ---- The board and the card ---- */

static const char section[] =
    "fserver?\0fuser?\0fall?!\0ftoken*\0"
    "Ha.example.test\0Ha.example.test:8443\0hb.example.test\0H{server}\0hwrong.other.test\0"
    "aAuthorization: Bearer {token}\0";
static char digest_text[RULES_DIGEST + 1];
#define TOKEN "s3cret-T0ken"

static const char *caller = "shop";
static const char *declares = section;
static size_t declares_size = sizeof section;
static char file[RULES_ACCOUNT];
static bool missing, unreadable;
static int says; /* What the open app is told of its account. */

void s3_app_account(int what)
{
    says = what;
}

bool s3_app_account_ask(void)
{
    return false;
}

static settings_t settings = {.wifi = true};
static unsigned held;
static uint32_t ms = 1000;
static uint32_t clock_from; /* when the time comes, 0 for known, UINT32_MAX for never */

const char *app_network(size_t *room, bool *official);
const char *app_network(size_t *room, bool *official)
{
    *official = false; /* test_hosts.c has the official apps. */
    *room = declares_size;
    return declares;
}

int access_load(const char *id, char *out, size_t cap)
{
    REQUIRE(!strcmp(id, "shop"));
    if (missing || unreadable)
        return missing ? -1 : -2;
    REQUIRE(strlen(file) < cap);
    strcpy(out, file);
    return (int)strlen(file);
}

bool access_store(const char *id, const char *contents)
{
    REQUIRE(!strcmp(id, "shop") && strlen(contents) < sizeof file);
    strcpy(file, contents);
    missing = !*file;
    return true;
}

/* The copy of the section for the Portal: test_files.c has the real one. */
int access_had(const char *id, char *out, size_t cap)
{
    (void)id;
    (void)out;
    (void)cap;
    return -1;
}

bool access_keep(const char *id, const char *copy, size_t size)
{
    (void)copy;
    (void)size;
    REQUIRE(!strcmp(id, "shop"));
    return true;
}

bool access_field(const char *id, const char *digest, const char *field_name, char *out, size_t cap)
{
    size_t n;
    bool secret;
    REQUIRE(!strcmp(id, "shop"));
    const char *v = missing || !rules_agreed(file, digest)
                        ? NULL
                        : rules_value(file, field_name, strlen(field_name), &n, &secret);
    if (!v || secret || n >= cap)
        return false;
    memcpy(out, v, n);
    out[n] = 0;
    return true;
}

/* Toolkit's service, never asked for here. */
int svc_toolkit_start(const char *action, const char *input, size_t length, size_t limit)
{
    (void)action, (void)input, (void)length, (void)limit;
    abort();
}

int svc_toolkit_run(job_t *job)
{
    (void)job;
    abort();
}

const char *app_caller(void)
{
    return caller;
}
void app_hold(void) {}
void app_release(void) {}
const settings_t *settings_current(void)
{
    return &settings;
}
bool svc_net_online(void)
{
    return true;
}
bool svc_wifi_failed(void)
{
    return false;
}
void wifi_hold(void)
{
    ++held;
}
void wifi_release(void)
{
    --held;
}
void keyboard_wake(void) {}
void svc_random(void *bytes, size_t size)
{
    REQUIRE(RAND_bytes(bytes, (int)size) == 1);
}
int64_t svc_utc(void)
{
    return !clock_from || (clock_from != UINT32_MAX && ms >= clock_from) ? time(NULL) : 0;
}
bool direct_app(const char *id)
{
    return id && !strcmp(id, "news");
}
int direct_run(direct_t *d)
{
    memcpy(d->out, "news", 4);
    return 4;
}
void erase_bytes(void *memory, size_t count)
{
    volatile uint8_t *p = memory;
    while (count--)
        *p++ = 0;
}

/* ---- Running ---- */

static _Alignas(16) uint8_t page[65536];
static size_t lent;
static char out[OS_RESPONSE_MAX + 1];
static os_http_meta_t meta;

static uint32_t real_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static void guard(uint32_t from)
{
    if (real_ms() - from >= HANG_MS)
        lockstep_report();
    REQUIRE(real_ms() - from < HANG_MS);
}

/* One turn of the scheduler, once the server owes nothing. */
static void turn(void)
{
    static unsigned steps;
    for (uint32_t from = real_ms(); !lockstep_quiet(); usleep(20))
        guard(from);
    lockstep_set_now(ms);
    svc_tasks_step(ms);
    if (svc_tasks_due(ms) || ++steps >= 64) {
        ++ms;
        steps = 0;
    }
}

static void lend(size_t size)
{
    REQUIRE(svc_room_recall());
    svc_room_lend(page, lent = size);
}

static bool traces(void)
{
    for (size_t i = 0; i + 12 <= sizeof page; ++i)
        if (page[i] == 's' && !memcmp(page + i, TOKEN, 12))
            return true;
    return false;
}

/* Nothing is left of the job: its lease, task, sockets and secrets. */
#define settled()                                                          \
    do {                                                                   \
        for (uint32_t from_ = real_ms(); !lockstep_settled(); usleep(20))  \
            guard(from_);                                                  \
        CHECK_EQ(svc_room_stats().leases, 0);                              \
        CHECK_EQ(svc_room_stats().used, 0);                                \
        CHECK_EQ(svc_tasks_step(ms), 0);                                   \
        CHECK_EQ(svc_posix_open_count(), 0);                               \
        CHECK_EQ(held, 0);                                                 \
        CHECK(!traces());                                                  \
    } while (0)

static int finish_read(void)
{
    int r;
    memset(&meta, 0xee, sizeof meta);
    while ((r = os_http_read(out, sizeof out - 1, &meta)) == OS_PENDING)
        turn();
    if (r >= 0)
        out[r] = 0;
    return r;
}

static void fresh(void)
{
    shared->connections = shared->refused = 0;
    shared->log[0] = shared->request[0] = 0;
    shared->request_size = 0;
}

static int run(const os_http_t *r)
{
    fresh();
    int e = os_http(r);
    return e == OS_PENDING ? finish_read() : e;
}

static int get(const char *url, uint32_t flags)
{
    return run(&(os_http_t){.method = "GET", .url = url, .limit = 1000, .flags = flags});
}

static void type_account(const char *values)
{
    snprintf(file, sizeof file, "agreed %s\n%s", digest_text, values);
    missing = unreadable = false;
}

#define ACCOUNT "server=own.example.test\nuser=ann\ntoken*=" TOKEN "\n"
#define A "https://a.example.test"
#define B "https://b.example.test"

/* ---- Cases ---- */

static void requests(void)
{
    answer(0, "GET a.example.test/list?x=1", "200 OK", "{\"a\":1}");
    CHECK_EQ(get(A "/list?x=1#part", 0), 7);
    CHECK(!strcmp(out, "{\"a\":1}"));
    CHECK_EQ(meta.status, 200);
    CHECK(!strcmp(meta.type, "application/json"));
    CHECK(!strcmp(shared->log, "GET a.example.test/list?x=1 []\n"));
    CHECK(strstr(shared->request, "\r\nUser-Agent: SumiOS\r\n"));
    CHECK(strstr(shared->request, "\r\nAccept-Encoding: identity\r\n"));
    CHECK(!strstr(shared->request, "Content-Length"));
    settled();

    CHECK_EQ(get(A "/list?x=1", OS_HTTP_ACCOUNT), 7);
    CHECK(!strcmp(shared->log, "GET a.example.test/list?x=1 [Bearer " TOKEN "]\n"));
    settled();
    /* The owner's own server. */
    answer(0, "GET own.example.test/", "200 OK", "mine");
    CHECK_EQ(get("https://OWN.example.test", OS_HTTP_ACCOUNT), 4);
    CHECK(!strcmp(shared->log, "GET own.example.test/ [Bearer " TOKEN "]\n"));
    settled();

    /* Methods, header lines and a body of any bytes. */
    static const char *const methods[] = {"POST", "PUT", "PATCH", "DELETE"};
    for (int i = 0; i < 4; ++i) {
        char match[64];
        snprintf(match, sizeof match, "%s a.example.test/x", methods[i]);
        answer(0, match, "201 Created", "done");
        CHECK_EQ(run(&(os_http_t){.method = methods[i], .url = A "/x", .limit = 10, .body = "a\0b\r\n",
                                  .headers = "Content-Type: x/y\r\nUser-Agent: Mine\r\n", .length = 5}), 4);
        CHECK_EQ(meta.status, 201);
        const char *body = strstr(shared->request, "\r\n\r\n");
        CHECK(body && shared->request_size == (size_t)(body - shared->request) + 9 &&
              !memcmp(body + 4, "a\0b\r\n", 5));
        CHECK(strstr(shared->request, "\r\nContent-Length: 5\r\n"));
        CHECK(strstr(shared->request, "\r\nContent-Type: x/y\r\nUser-Agent: Mine\r\n\r\n"));
        CHECK(!strstr(shared->request, "SumiOS"));
        CHECK_EQ(run(&(os_http_t){.method = methods[i], .url = A "/x", .limit = 10}), 4);
        CHECK(!strstr(shared->request, "Content-Length: 0") == (i == 3));
        settled();
    }
    /* HEAD tells the length of a body that does not come. */
    raw(0, "HEAD a.example.test/x", SEND,
        "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 5000\r\n\r\n", NULL, 0);
    CHECK_EQ(run(&(os_http_t){.method = "HEAD", .url = A "/x", .limit = 1}), 0);
    CHECK(meta.status == 200 && !strcmp(meta.type, "image/png"));
    settled();

    /* The largest request, its header lines longer than the client's head. */
    static char lines[4001], body[OS_REQUEST_MAX];
    for (int i = 0; i < 40; ++i)
        snprintf(lines + i * 100, 101, "X-%02d: %092d\r\n", i, 7);
    memset(body, 'b', sizeof body);
    answer(0, "POST a.example.test/x", "200 OK", "ok");
    os_http_t big = {.method = "POST", .url = A "/x", .headers = lines, .body = body,
                     .length = OS_REQUEST_MAX - 4000 - strlen(A "/x"), .limit = 2,
                     .flags = OS_HTTP_ACCOUNT};
    CHECK_EQ(run(&big), 2);
    CHECK(strstr(shared->request, "\r\nX-39: 0"));
    CHECK(strstr(shared->request, "\r\nAuthorization: Bearer " TOKEN "\r\n"));
    CHECK_EQ(shared->request_size, (size_t)(strstr(shared->request, "\r\n\r\n") + 4 - shared->request) +
                                       big.length);
    settled();
    big.length++;
    CHECK_EQ(run(&big), OS_TOO_LARGE);
    CHECK_EQ(shared->connections, 0);

    /* Everything was copied, and the account read once, at the start. */
    char url[] = A "/x", text[] = "one";
    answer(0, "POST a.example.test/x", "200 OK", "ok");
    fresh();
    CHECK_EQ(os_http(&(os_http_t){.method = "POST", .url = url, .body = text, .length = 3, .limit = 9,
                                  .flags = OS_HTTP_ACCOUNT}), OS_PENDING);
    memset(url, 'z', sizeof url - 1);
    memset(text, 'z', 3);
    type_account("token*=another\n");
    CHECK_EQ(finish_read(), 2);
    CHECK(strstr(shared->request, "\r\n\r\none"));
    CHECK(!strcmp(shared->log, "POST a.example.test/x [Bearer " TOKEN "]\n"));
    type_account(ACCOUNT);
    settled();
}

static void answers(void)
{
    static char large[OS_RESPONSE_MAX + 2];
    memset(large, 'x', sizeof large - 1);
    answer(0, "GET a.example.test/", "404 Not Found", "{\"error\":1}");
    CHECK_EQ(get(A, 0), 11);
    CHECK_EQ(meta.status, 404);
    /* 401 is the account's fault only when the account was sent. */
    static const struct { const char *status; uint32_t flags; int says; } said[] = {
        {"401 No", OS_HTTP_ACCOUNT, S3_APP_ACCOUNT_REFUSED}, {"401 No", 0, S3_APP_ACCOUNT_FINE},
        {"403 No", OS_HTTP_ACCOUNT, S3_APP_ACCOUNT_FINE},    {"200 OK", OS_HTTP_ACCOUNT, S3_APP_ACCOUNT_FINE},
    };
    for (unsigned i = 0; i < sizeof said / sizeof *said; ++i) {
        says = -1;
        answer(0, "GET a.example.test/", said[i].status, "x");
        CHECK_EQ(get(A, said[i].flags), 1);
        CHECK_EQ(says, said[i].says);
    }
    answer(0, "GET a.example.test/", "503 Busy", "");
    CHECK_EQ(get(A, 0), 0);
    CHECK_EQ(meta.status, 503);
    raw(0, "GET a.example.test/", SEND, "HTTP/1.1 204 No Content\r\n\r\n", NULL, 0);
    CHECK_EQ(get(A, 0), 0);
    CHECK(meta.status == 204 && !meta.type[0]);
    raw(0, "GET a.example.test/", SEND, "HTTP/1.1 304 Not Modified\r\nContent-Length: 9\r\n\r\n", NULL, 0);
    CHECK_EQ(get(A, 0), 0);
    CHECK_EQ(meta.status, 304);
    /* A type without a parameter, with spaces, and one too long to keep. */
    raw(0, "GET a.example.test/", SEND, "HTTP/1.1 200 OK\r\nContent-Type:  Text/HTML \t; a=b\r\n\r\n", "x", 1);
    CHECK_EQ(get(A, 0), 1);
    CHECK(!strcmp(meta.type, "text/html"));
    char head[200];
    snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: a/%.62s\r\n\r\n", large);
    raw(0, "GET a.example.test/", SEND, head, "x", 1);
    CHECK_EQ(get(A, 0), 1);
    CHECK(!meta.type[0]);
    settled();

    /* As long as wanted, and one byte more, however the length is told. */
    static char coded[REPLY_MAX];
    for (int over = 0; over < 2; ++over)
        for (int kind = 0; kind < 3; ++kind)
            for (int limit = 1; limit <= OS_RESPONSE_MAX; limit += OS_RESPONSE_MAX - 1) {
                size_t n = (size_t)(limit + over);
                if (kind == 0) {
                    snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n", n);
                    raw(0, "GET a.example.test/", SEND, head, large, n);
                } else if (kind == 1) {
                    raw(0, "GET a.example.test/", SEND, "HTTP/1.1 200 OK\r\n\r\n", large, n);
                } else {
                    int at = snprintf(coded, 16, "%zx\r\n", n);
                    memcpy(coded + at, large, n);
                    strcpy(coded + at + n, "\r\n0\r\nA: b\r\n\r\n");
                    raw(0, "GET a.example.test/", SEND, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n",
                        coded, (size_t)at + n + 13);
                }
                int r = run(&(os_http_t){.method = "GET", .url = A, .limit = (size_t)limit});
                CHECK_EQ(r, over ? OS_TOO_LARGE : limit);
                settled();
            }
    /* A stream leases one piece at a time. A partial response is never EOF. */
    os_http_t stream = {.method = "GET", .url = A, .limit = 2048};
    CHECK_EQ(os_http_stream(&stream, 0), OS_TOO_LARGE);
    for (unsigned pass = 0; pass < 3; ++pass) {
        size_t bytes = OS_RESPONSE_MAX + 1;
        snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n", bytes);
        fresh();
        raw(0, "GET a.example.test/", SEND, head, large, bytes);
        CHECK_EQ(os_http_stream(&stream, bytes - (pass == 1)), OS_PENDING);
        if (!pass) {
            for (size_t i = 0; i < bytes; i += stream.limit) {
                int n = finish_read();
                CHECK_EQ(n, i + stream.limit <= bytes ? stream.limit : bytes - i);
                CHECK_EQ(meta.status, 200);
                CHECK(n > 0 && !memcmp(out, large + i, (size_t)n));
            }
            CHECK_EQ(finish_read(), 0);
        } else if (pass == 1)
            CHECK_EQ(finish_read(), OS_TOO_LARGE);
        else {
            CHECK_EQ(finish_read(), 2048);
            os_cancel();
        }
        CHECK_EQ(os_http_read(out, sizeof out, NULL), OS_FAILED_REQUEST);
        settled();
    }
    fresh();
    stream.limit = 3;
    raw(0, "GET a.example.test/", SEND, "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\n", "abc", 3);
    CHECK_EQ(os_http_stream(&stream, 9), OS_PENDING);
    CHECK_EQ(finish_read(), 3);
    CHECK_EQ(finish_read(), OS_FAILED_REQUEST);
    settled();
    fresh();
    /* Too large for the caller, which uses the answer up. */
    answer(0, "GET a.example.test/", "200 OK", "12345");
    CHECK_EQ(os_http(&(os_http_t){.method = "GET", .url = A, .limit = 5}), OS_PENDING);
    int r;
    while ((r = os_http_read(out, 4, NULL)) == OS_PENDING)
        turn();
    CHECK_EQ(r, OS_TOO_LARGE);
    CHECK_EQ(os_http_read(out, 5, NULL), OS_FAILED_REQUEST);
    settled();
    /* Cut short: a length not reached, and a bare close without one. */
    raw(0, "GET a.example.test/", SEND, "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\n", "x", 1);
    CHECK_EQ(get(A, 0), OS_FAILED_REQUEST);
    raw(0, "GET a.example.test/", CUT, "HTTP/1.1 200 OK\r\n\r\n", "x", 1);
    CHECK_EQ(get(A, 0), OS_FAILED_REQUEST);
    settled();
}

static void refusals(void)
{
    answer(0, "GET ", "200 OK", "no");
    unsigned before = svc_posix_connections();
#define REFUSED(want, ...)                                                     \
    do {                                                                       \
        CHECK_EQ(os_http(&(os_http_t){__VA_ARGS__}), want);                    \
        CHECK_EQ(os_http_read(out, sizeof out, NULL), OS_FAILED_REQUEST);      \
        CHECK_EQ(svc_posix_connections(), before);                             \
        settled();                                                             \
    } while (0)
#define GET(where) .method = "GET", .url = where, .limit = 9
    CHECK_EQ(os_http(NULL), OS_DENIED);
    REFUSED(OS_DENIED, GET("https://evil.example.test/"));
    REFUSED(OS_DENIED, GET("http://a.example.test/"));
    REFUSED(OS_DENIED, GET("https://a.example.test:444/"));
    REFUSED(OS_DENIED, GET("https://a.example.test@evil.example.test/"));
    REFUSED(OS_DENIED, GET(A "/a b"));
    REFUSED(OS_DENIED, .method = "TRACE", .url = A, .limit = 9);
    REFUSED(OS_DENIED, GET(A), .headers = "Cookie: a\r\n");
    REFUSED(OS_DENIED, GET(A), .headers = "A: b\r\n\r\nGET / HTTP/1.1\r\n");
    REFUSED(OS_DENIED, GET(A), .headers = "Authorization: Bearer mine\r\n");
    REFUSED(OS_DENIED, GET(B), .flags = OS_HTTP_ACCOUNT);
    REFUSED(OS_TOO_LARGE, .method = "GET", .url = A, .limit = OS_RESPONSE_MAX + 1);
    REFUSED(OS_TOO_LARGE, .method = "GET", .url = A);

    /* The account: a field missing, a value that would end the line, no
     * host typed, and then what the owner said. */
    type_account("user=ann\n");
    REFUSED(OS_UNCONFIGURED, GET(A), .flags = OS_HTTP_ACCOUNT);
    REFUSED(OS_DENIED, GET("https://own.example.test/"));
    CHECK_EQ(says, S3_APP_ACCOUNT_MISSING);
    says = -1;
    type_account("token*=a\rX: b\n");
    REFUSED(OS_UNCONFIGURED, GET(A), .flags = OS_HTTP_ACCOUNT);
    type_account(ACCOUNT);
    missing = true;
    REFUSED(OS_DENIED, GET(A));
    type_account(ACCOUNT);
    file[10] ^= 1;
    REFUSED(OS_DENIED, GET(A));
    strcpy(file, ACCOUNT);
    REFUSED(OS_DENIED, GET(A));
    type_account(ACCOUNT);
    unreadable = true;
    REFUSED(OS_FAILED_REQUEST, GET(A));
    unreadable = false;

    /* No section, a broken one, no app. */
    declares = NULL;
    REFUSED(OS_DENIED, GET(A));
    declares = section;
    --declares_size;
    REFUSED(OS_DENIED, GET(A));
    ++declares_size;
    caller = NULL;
    CHECK_EQ(os_http(&(os_http_t){GET(A)}), OS_DENIED);
    CHECK_EQ(os_http_read(out, 9, NULL), OS_DENIED);
    caller = "shop";

    /* A byte too few of the page, then just enough. rules_room counts a
     * stack too, which the first task has of its own. */
    os_http_t r = {GET(A)};
    rules_sizes_t s = {strlen(A), 0};
    size_t need = rules_room(&r, &s) - RULES_STACK;
    answer(0, "GET a.example.test/", "200 OK", "fits");
    lend(1024);
    REFUSED(OS_TOO_LARGE, GET(A));
    lend(need);
    CHECK_EQ(run(&r), 4);
    settled();
    r.limit = OS_RESPONSE_MAX;
    lend(rules_room(&r, &s) - RULES_STACK);
    CHECK_EQ(run(&r), 4);
    settled();
    before = svc_posix_connections();
    REFUSED(OS_TOO_LARGE, .method = "GET", .url = A "/0123456789012345678901234567890123456789"
                          "0123456789012345678901234567890123456789012345678901234567890123456789"
                          "0123456789012345678901234567890123456789012345678901234567890123456789",
            .limit = OS_RESPONSE_MAX);
    lend(sizeof page);

    /* The pool is held for the arena: offline at once, whatever is asked for. */
    CHECK(svc_room_recall());
    svc_tasks_hold(true, NULL);
    REFUSED(OS_OFFLINE, GET(A));
    REFUSED(OS_OFFLINE, .method = "POST", .url = A, .body = "x", .length = 1, .limit = OS_RESPONSE_MAX);
    CHECK_EQ(svc_room_stats().leases, 0);
    svc_tasks_hold(false, NULL);
    lend(sizeof page);
    CHECK_EQ(run(&(os_http_t){GET(A)}), 4);
    settled();
}

static void chain(const char *want, int result)
{
    int r = get(A "/0", OS_HTTP_ACCOUNT);
    CHECK_EQ(r, result);
    if (strcmp(shared->log, want))
        printf("log %swant %s", shared->log, want);
    CHECK(!strcmp(shared->log, want));
    CHECK(!strstr(shared->log, "evil"));
    settled();
}

/* Big sites send heads of 6 to 10 KB, and a content policy alone may take half of that. */
static void heads(void)
{
    static const char start[] = "HTTP/1.1 200 OK\r\nContent-Security-Policy: ";
    static const char end[] = "\r\nContent-Type: Text/HTML; charset=UTF-8\r\nContent-Length: 2\r\n\r\n";
    static char head[REPLY_MAX];
    /* The line ends around where the buffer does, in every way. */
    for (size_t pad = 2048 - sizeof start - 6; pad < 2048 + 30; pad += pad < 2048 ? 3 : 7) {
        size_t n = sizeof start - 1;
        memcpy(head, start, n);
        memset(head + n, 'p', pad);
        strcpy(head + n + pad, end);
        raw(0, "GET a.example.test/0", SEND, head, "ok", 2);
        CHECK_EQ(get(A "/0", 0), 2);
        CHECK(!memcmp(out, "ok", 2) && !strcmp(meta.type, "text/html"));
        settled();
    }
    size_t n = sizeof start - 1;
    memset(head + n, 'p', 4500);
    for (size_t at = n += 4500; at < 9500; at = n)
        n += (size_t)sprintf(head + at, "\r\nX-Field-%zu: %0200d", at, 7);
    strcpy(head + n, end);
    raw(0, "GET a.example.test/0", SEND, head, "ok", 2);
    CHECK_EQ(get(A "/0", 0), 2);
    settled();
    /* What is skipped is still checked. */
    static const char bad[] = {1, 0, '\r', 127};
    for (size_t i = 0; i < sizeof bad; ++i) {
        size_t size = strlen(head);
        if (bad[i]) {
            head[3000] = bad[i];
            raw(0, "GET a.example.test/0", SEND, head, "ok", 2);
            CHECK_EQ(get(A "/0", 0), OS_FAILED_REQUEST);
            settled();
        }
        head[3000] = 'p';
        REQUIRE(strlen(head) == size);
    }
    /* An interim head of that size before the real one. */
    static char two[REPLY_MAX];
    snprintf(two, sizeof two, "HTTP/1.1 103 Early%s%s", strchr(head, '\r'),
             "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n");
    raw(0, "GET a.example.test/0", SEND, two, "ok", 2);
    CHECK_EQ(get(A "/0", 0), 2);
    CHECK(!meta.type[0]);
    settled();
    /* A field that matters is not cut to a wrong value, and the whole has an end. */
    n = (size_t)sprintf(head, "HTTP/1.1 302 Found\r\nLocation: /");
    memset(head + n, 'x', 4000);
    strcpy(head + n + 4000, "\r\nContent-Length: 0\r\n\r\n");
    raw(0, "GET a.example.test/0", SEND, head, NULL, 0);
    CHECK_EQ(get(A "/0", 0), OS_DENIED);
    settled();
    n = sizeof start - 1;
    memcpy(head, start, n);
    memset(head + n, 'p', 33000);
    strcpy(head + n + 33000, end);
    raw(0, "GET a.example.test/0", SEND, head, "ok", 2);
    CHECK_EQ(get(A "/0", 0), OS_FAILED_REQUEST);
    settled();
}

static void web_redirects(void)
{
    static const char web[] = "h*\0";
    declares = web;
    declares_size = sizeof web;
    missing = true;
    char work[RULES_ACCOUNT];
    REQUIRE(access_agree("shop", web, sizeof web, work));
    redirect(0, "GET a.example.test/0", "302 Found", "/read/1");
    CHECK_EQ(get(A "/0", 0), strlen(A "/read/1"));
    CHECK_EQ(meta.status, 302);
    CHECK(!memcmp(out, A "/read/1", strlen(A "/read/1")));
    CHECK(!strcmp(shared->log, "GET a.example.test/0 []\n"));
    CHECK(strstr(shared->request, "\r\nUser-Agent: Mozilla/5.0 (compatible; SumiBrowser; SumiOS)\r\n"));
    CHECK(strstr(shared->request, "\r\nAccept-Encoding: identity\r\n"));
    settled();
    fresh();
    redirect(0, "GET a.example.test/0", "307 Temporary", B "/next");
    os_http_t stream = {.method = "GET", .url = A "/0", .limit = 2048, .flags = OS_HTTP_GZIP};
    CHECK_EQ(os_http_stream(&stream, 2 << 20), OS_PENDING);
    CHECK_EQ(finish_read(), strlen(B "/next"));
    CHECK(strstr(shared->request, "\r\nAccept-Encoding: gzip\r\n"));
    CHECK_EQ(meta.status, 307);
    CHECK(!memcmp(out, B "/next", strlen(B "/next")));
    os_cancel();
    settled();
    redirect(0, "GET a.example.test/0", "301 Moved", "http://b.example.test/");
    CHECK_EQ(get(A "/0", 0), OS_DENIED);
    settled();
    declares = section;
    declares_size = sizeof section;
    type_account(ACCOUNT);
}

/* Cookies and forms, for an app that declares them. */
static void sends(void)
{
    static const char web[] = "h*\0h+\0", reads[] = "h*\0";
    char work[RULES_ACCOUNT];
#define FORM "Content-Type: application/x-www-form-urlencoded\r\n"
    os_http_t form = {.method = "POST", .url = A "/in", .headers = "Cookie: id=7\r\nOrigin: " A "\r\n" FORM,
                      .body = "user=ala&pass=" TOKEN, .length = 14 + sizeof TOKEN - 1, .limit = 2048,
                      .flags = OS_HTTP_COOKIES};
    /* A yes to reading, and then the app declares more: it sends nothing until the owner says yes again. */
    missing = true;
    REQUIRE(access_agree("shop", reads, sizeof reads, work));
    declares = web;
    declares_size = sizeof web;
    CHECK_EQ(os_http_stream(&form, 1 << 20), OS_DENIED);
    CHECK_EQ(get(A "/0", 0), OS_DENIED);
    /* The other way round: what it no longer declares it no longer may. */
    REQUIRE(access_agree("shop", web, sizeof web, work));
    declares = reads;
    declares_size = sizeof reads;
    CHECK_EQ(os_http_stream(&form, 1 << 20), OS_DENIED);
    REQUIRE(access_agree("shop", reads, sizeof reads, work));
    CHECK_EQ(os_http_stream(&form, 1 << 20), OS_DENIED);
    form.method = "GET";
    form.headers = form.body = NULL;
    form.length = 0;
    CHECK_EQ(os_http_stream(&form, 1 << 20), OS_DENIED); /* Nor see cookies. */
    CHECK_EQ(shared->connections, 0);
    declares = web;
    declares_size = sizeof web;
    REQUIRE(access_agree("shop", web, sizeof web, work));

    /* A form, its cookies on a redirect, and where that leads. The request is gone from the page
     * before the app gets anything, and no piece of it is in the answer. */
    form.method = "POST";
    form.headers = "Cookie: id=7\r\nOrigin: " A "\r\n" FORM;
    form.body = "user=ala&pass=" TOKEN;
    form.length = 14 + sizeof TOKEN - 1;
    raw(0, "POST a.example.test/in", SEND, "HTTP/1.1 303 See Other\r\nSet-Cookie:  sid=abc; Path=/; HttpOnly \r\n"
        "Location: /home\r\nset-cookie: b=2\r\nSet-Cookie:\r\nContent-Length: 0\r\n\r\n", NULL, 0);
    fresh();
    CHECK_EQ(os_http_stream(&form, 1 << 20), OS_PENDING);
    CHECK_EQ(finish_read(), 31);
    CHECK_EQ(meta.status, 303);
    CHECK(!memcmp(out, "sid=abc; Path=/; HttpOnly\nb=2\n\n", 31));
    CHECK(!traces());
    CHECK_EQ(finish_read(), strlen(A "/home"));
    CHECK(!memcmp(out, A "/home", strlen(A "/home")));
    CHECK_EQ(finish_read(), 0);
    CHECK(strstr(shared->request, "\r\nCookie: id=7\r\nOrigin: " A "\r\n" FORM "\r\nuser=ala&pass=" TOKEN));
    CHECK(strstr(shared->request, "\r\nContent-Length: 26\r\n"));
    CHECK(strstr(shared->request, "\r\nAccept-Encoding: identity\r\n"));
    CHECK(strstr(shared->request, "\r\nUser-Agent: Mozilla/5.0 (compatible; SumiBrowser; SumiOS)\r\n"));
    settled();

    /* The same for a compressed page: the cookies are text before it, and every byte of it arrives as it
     * was sent, those that look like an end of the cookies too. */
    static unsigned char packed[5000];
    for (size_t i = 0; i < sizeof packed; ++i)
        packed[i] = (unsigned char)(i % 7 ? i * 31 >> 3 : '\n');
    memcpy(packed, "\x1f\x8b\x08\0\n\n", 6);
    form.flags = OS_HTTP_COOKIES | OS_HTTP_GZIP;
    raw(0, "POST a.example.test/in", SEND, "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nSet-Cookie: sid=new\r\n"
        "Content-Type: text/html\r\nContent-Length: 5000\r\n\r\n", packed, sizeof packed);
    fresh();
    CHECK_EQ(os_http_stream(&form, 1 << 20), OS_PENDING);
    CHECK(finish_read() == 9 && !memcmp(out, "sid=new\n\n", 9));
    CHECK(meta.status == 200 && !strcmp(meta.type, "text/html") && !traces());
    size_t got = 0;
    for (int n; (n = finish_read()) != 0; got += (size_t)n) {
        REQUIRE(n > 0 && n <= 2048 && got + (size_t)n <= sizeof packed);
        CHECK(!memcmp(out, packed + got, (size_t)n));
    }
    CHECK_EQ(got, sizeof packed);
    CHECK(strstr(shared->request, "\r\nAccept-Encoding: gzip\r\n"));
    CHECK(strstr(shared->request, "\r\nCookie: id=7\r\nOrigin: " A "\r\n" FORM "\r\nuser=ala&pass=" TOKEN));
    settled();
    redirect(0, "POST a.example.test/in", "303 See Other", "/home");
    fresh();
    CHECK_EQ(os_http_stream(&form, 1 << 20), OS_PENDING);
    CHECK(finish_read() == 1 && out[0] == '\n');
    CHECK(finish_read() == strlen(A "/home") && !memcmp(out, A "/home", strlen(A "/home")));
    CHECK_EQ(finish_read(), 0);
    settled();

    /* Without cookies there is still the empty line, and then the body. */
    os_http_t plain = {.method = "GET", .url = A "/", .limit = 2048, .flags = OS_HTTP_COOKIES};
    answer(0, "GET a.example.test/", "200 OK", "text");
    fresh();
    CHECK_EQ(os_http_stream(&plain, 1 << 20), OS_PENDING);
    CHECK(finish_read() == 1 && out[0] == '\n');
    CHECK(finish_read() == 4 && !memcmp(out, "text", 4));
    CHECK_EQ(finish_read(), 0);
    settled();
    CHECK_EQ(os_http(&plain), OS_DENIED); /* They need a piece of their own. */

    /* Lines longer than the buffer are passed over, and a cookie that does not fit is left out
     * whole. The head is longer than 2 KB in all. */
    static char head[REPLY_MAX];
    size_t n = (size_t)sprintf(head, "HTTP/1.1 200 OK\r\nContent-Security-Policy: %04500d\r\nSet-Cookie: big=%01900d\r\n"
                               "Set-Cookie: last=%0200d\r\nSet-Cookie: tiny=1\r\nSet-Cookie: wide=%03000d\r\n"
                               "Content-Length: 2\r\n\r\nok", 0, 0, 0, 0);
    raw(0, "GET a.example.test/", SEND, head, NULL, 0);
    fresh();
    CHECK_EQ(os_http_stream(&plain, 1 << 20), OS_PENDING);
    CHECK_EQ(finish_read(), 1905 + 7 + 1);
    CHECK(!memcmp(out, "big=0", 5) && !memcmp((char *)out + 1905, "tiny=1\n\n", 8));
    CHECK(finish_read() == 2 && !memcmp(out, "ok", 2));
    CHECK_EQ(finish_read(), 0);
    settled();

    /* What hides where the body ends. */
    static const char *const bad[] = {
        "Content-Length: %03000d\r\n", "Transfer-Encoding: %03000d\r\n", "%03000d: x\r\n", "%03000d\r\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        n = (size_t)sprintf(head, "HTTP/1.1 200 OK\r\n");
        n += (size_t)snprintf(head + n, sizeof head - n, bad[i], 0);
        strcpy(head + n, "\r\nok");
        raw(0, "GET a.example.test/", SEND, head, NULL, 0);
        CHECK_EQ(get(A "/", 0), OS_FAILED_REQUEST);
        settled();
    }
    declares = section;
    declares_size = sizeof section;
    type_account(ACCOUNT);
}

static void redirects(void)
{
#define WITH " [Bearer " TOKEN "]\n"
    /* On one host the header stays, for three hops and no fourth. */
    redirect(0, "GET a.example.test/0", "301 Moved", "/dir/1");
    redirect(1, "GET a.example.test/dir/1", "302 Found", "2");
    redirect(2, "GET a.example.test/dir/2", "307 Temporary", "//A.example.test/3");
    answer(3, "GET a.example.test/3", "200 OK", "end");
    chain("GET a.example.test/0" WITH "GET a.example.test/dir/1" WITH "GET a.example.test/dir/2" WITH
          "GET a.example.test/3" WITH, 3);
    redirect(3, "GET a.example.test/3", "308 Permanent", "/4");
    answer(4, "GET a.example.test/4", "200 OK", "end");
    chain("GET a.example.test/0" WITH "GET a.example.test/dir/1" WITH "GET a.example.test/dir/2" WITH
          "GET a.example.test/3" WITH, OS_DENIED);
    /* Away and back: the header does not return with it. */
    redirect(0, "GET a.example.test/0", "302 Found", B "/1");
    redirect(1, "GET b.example.test/1", "302 Found", A "/2");
    answer(2, "GET a.example.test/2", "200 OK", "back");
    chain("GET a.example.test/0" WITH "GET b.example.test/1 []\nGET a.example.test/2 []\n", 4);
    /* Nor does it go to another host that has it for a first request, or
     * to another port. */
    redirect(0, "GET a.example.test/0", "302 Found", "https://own.example.test/1");
    answer(1, "GET own.example.test/1", "200 OK", "own");
    chain("GET a.example.test/0" WITH "GET own.example.test/1 []\n", 3);
    redirect(0, "GET a.example.test/0", "302 Found", A ":8443/1");
    answer(1, "GET a.example.test:8443/1", "200 OK", "port");
    chain("GET a.example.test/0" WITH "GET a.example.test:8443/1 []\n", 4);
    /* Where no request may go. The evil host would answer. */
    static const char *const never[] = {"https://evil.example.test/", "http://a.example.test/",
                                        "https://a.example.test@evil.example.test/", "//evil.example.test/",
                                        "https://a.example.test:9443/", "ftp://a.example.test/", ""};
    for (size_t i = 0; i < sizeof never / sizeof *never; ++i) {
        redirect(0, "GET a.example.test/0", "302 Found", never[i]);
        answer(1, "GET evil.example.test/", "200 OK", "evil");
        chain("GET a.example.test/0" WITH, OS_DENIED);
        CHECK_EQ(shared->connections, 1);
    }
    static char far[SVC_URL_MAX + 40];
    memset(far, 'x', sizeof far - 1);
    memcpy(far, A "/", strlen(A "/"));
    redirect(0, "GET a.example.test/0", "302 Found", far);
    chain("GET a.example.test/0" WITH, OS_DENIED);

    /* The type is that of the last answer, also when it has none. */
    raw(0, "GET a.example.test/0", SEND, "HTTP/1.1 302 Found\r\nLocation: /1\r\nContent-Type: text/html\r\n"
        "Content-Length: 0\r\n\r\n", NULL, 0);
    raw(1, "GET a.example.test/1", SEND, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok", NULL, 0);
    chain("GET a.example.test/0" WITH "GET a.example.test/1" WITH, 2);
    CHECK(!meta.type[0]);

    /* What becomes of the method and the body. */
    static const struct {
        const char *status, *method, *then;
        bool body;
    } turns[] = {
        {"301 Moved", "POST", "GET", false},  {"302 Found", "POST", "GET", false},
        {"303 Other", "POST", "GET", false},  {"307 Temporary", "POST", "POST", true},
        {"308 Permanent", "PUT", "PUT", true}, {"302 Found", "PUT", "PUT", true},
        {"303 Other", "DELETE", "GET", false},
    };
    for (size_t i = 0; i < sizeof turns / sizeof *turns; ++i) {
        char first[64], second[64];
        snprintf(first, sizeof first, "%s a.example.test/0", turns[i].method);
        snprintf(second, sizeof second, "%s a.example.test/1", turns[i].then);
        redirect(0, first, turns[i].status, "/1");
        answer(1, second, "200 OK", "ok");
        CHECK_EQ(run(&(os_http_t){.method = turns[i].method, .url = A "/0", .body = "body", .length = 4,
                                  .limit = 9}), 2);
        CHECK(!strstr(shared->request, "\r\n\r\nbody") == !turns[i].body);
        settled();
    }
    redirect(0, "HEAD a.example.test/0", "303 Other", "/1");
    raw(1, "HEAD a.example.test/1", SEND, "HTTP/1.1 200 OK\r\nContent-Length: 7\r\n\r\n", NULL, 0);
    CHECK_EQ(run(&(os_http_t){.method = "HEAD", .url = A "/0", .limit = 9}), 0);
    settled();
}

static void failures(void)
{
    /* A name the certificate does not have. */
    CHECK_EQ(get("https://wrong.other.test/", 0), OS_FAILED_REQUEST);
    CHECK(shared->connections == 1 && !shared->log[0]);
    settled();
    /* No Wi-Fi, by choice. */
    settings.wifi = false;
    CHECK_EQ(get(A, OS_HTTP_ACCOUNT), OS_OFFLINE);
    CHECK_EQ(shared->connections, 0);
    settings.wifi = true;
    settled();
    /* The first join after a cold start: the request waits for the time
     * before it connects, for ten seconds at most, and ends when told to. */
    answer(0, "GET a.example.test/", "200 OK", "late");
    clock_from = ms + 4000;
    CHECK_EQ(get(A, 0), 4);
    CHECK(ms >= clock_from && ms - clock_from < 1000);
    settled();
    clock_from = UINT32_MAX;
    uint32_t cold = ms;
    CHECK_EQ(get(A, 0), OS_FAILED_REQUEST);
    CHECK(ms - cold >= 10000 && ms - cold < 10500);
    CHECK_EQ(shared->connections, 0);
    settled();
    CHECK_EQ(os_http(&(os_http_t){GET(A)}), OS_PENDING);
    for (uint32_t from = ms; ms - from < 2000;)
        turn();
    os_cancel();
    settled();
    clock_from = 0;
    /* 60 s for all of it, wherever the server falls silent. */
    for (int i = 0; i < 3; ++i) {
        if (i < 2)
            raw(0, "GET a.example.test/", STALL,
                i ? "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\n" : "", "x", (size_t)i);
        else {
            redirect(0, "GET a.example.test/", "302 Found", B);
            raw(1, "GET b.example.test/", STALL, "HTTP/1.1 200", NULL, 0);
        }
        uint32_t from = ms;
        CHECK_EQ(get(A, OS_HTTP_ACCOUNT), OS_FAILED_REQUEST);
        CHECK(ms - from >= 60000 && ms - from < 61000);
        settled();
    }
    /* Also when each answer alone takes less: 40 s for the first. */
    redirect(0, "GET a.example.test/", "302 Found", B);
    raw(1, "GET b.example.test/", STALL, "HTTP/1.1 200", NULL, 0);
    fresh();
    uint32_t begun = ms;
    CHECK_EQ(os_http(&(os_http_t){GET(A)}), OS_PENDING);
    while (!shared->connections)
        turn();
    ms += 40000;
    CHECK_EQ(finish_read(), OS_FAILED_REQUEST);
    CHECK_EQ(shared->connections, 2);
    CHECK(ms - begun >= 60000 && ms - begun < 61000);
    settled();
    /* A length over the limit is refused at once, not after the body. */
    raw(0, "GET a.example.test/", STALL, "HTTP/1.1 200 OK\r\nContent-Length: 1001\r\n\r\n", "x", 1);
    uint32_t asked = ms;
    CHECK_EQ(get(A, 0), OS_TOO_LARGE);
    CHECK(ms - asked < 1000);
    settled();
    /* While the body comes, the account is gone from the page. */
    raw(0, "GET a.example.test/", STALL, "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\n", "x", 1);
    fresh();
    CHECK_EQ(os_http(&(os_http_t){GET(A), .flags = OS_HTTP_ACCOUNT}), OS_PENDING);
    CHECK(traces());
    for (uint32_t from = ms; ms - from < 2000;)
        turn();
    CHECK(strstr(shared->log, TOKEN));
    CHECK(!traces());
    CHECK_EQ(os_http_read(out, 9, &meta), OS_PENDING);
    os_cancel();
    settled();
}

/* The app's one job: os_request and os_http take turns, and neither
 * reads the other's answer. */
static void one_job(void)
{
    answer(0, "GET a.example.test/", "200 OK", "http");
    os_http_t r = {GET(A)};
    CHECK_EQ(os_http(&r), OS_PENDING);
    CHECK_EQ(os_http(&r), OS_IN_USE);
    caller = "news";
    CHECK_EQ(os_request("list", NULL, 0, 9), OS_IN_USE);
    for (int i = 0; i < 400; ++i) {
        CHECK_EQ(os_response(out, 9), OS_FAILED_REQUEST);
        turn();
    }
    caller = "shop";
    CHECK_EQ(finish_read(), 4);
    settled();
    caller = "news";
    CHECK_EQ(os_request("list", NULL, 0, 9), OS_PENDING);
    CHECK_EQ(os_http(&r), OS_IN_USE);
    for (int i = 0; i < 9; ++i) {
        meta.status = 7;
        CHECK_EQ(os_http_read(out, 9, &meta), OS_FAILED_REQUEST);
        CHECK_EQ(meta.status, 7);
        turn();
    }
    CHECK_EQ(os_response(out, 9), 4);
    CHECK(!memcmp(out, "news", 4));
    caller = "shop";
    settled();
}

static unsigned chain_start(void)
{
    fresh();
    redirect(0, "GET a.example.test/0", "302 Found", "/1");
    redirect(1, "GET a.example.test/1", "302 Found", B "/2");
    answer(2, "GET b.example.test/2", "200 OK", "end");
    CHECK_EQ(os_http(&(os_http_t){GET(A "/0"), .flags = OS_HTTP_ACCOUNT}), OS_PENDING);
    return 0;
}

/* Cancel, exit and recall at stages all along a request with redirects. */
static void stops(void)
{
    chain_start();
    unsigned turns = 0;
    while (os_http_read(out, 9, &meta) == OS_PENDING) {
        turn();
        ++turns;
    }
    settled();
    enum { CUTS = 90 };
    unsigned sent = 0, early = 0;
    for (unsigned i = 0; i < CUTS; ++i) {
        chain_start();
        /* The first and the last cuts turn by turn, the others in between. */
        unsigned at = i < 30 ? i / 3 : i < 60 ? 10 + (i - 30) * (turns - 20) / 30 : turns - 10 + (i - 60) / 3;
        for (unsigned k = 0; k < at; ++k)
            turn();
        if (i % 3 == 0) {
            os_cancel();
        } else if (i % 3 == 1) {
            connect_end_app();
        } else {
            CHECK(svc_room_recall());
            CHECK(!traces());
            svc_room_lend(page, lent);
        }
        CHECK_EQ(os_http_read(out, 9, &meta), OS_FAILED_REQUEST);
        settled();
        early += !shared->connections;
        sent += strstr(shared->log, "/2") != NULL;
    }
    /* From before the first connection to after the last request. */
    CHECK(early >= 3 && sent >= 3);
    printf("%u turns, %u stops before a connection, %u after the last request\n", turns, early, sent);
}

static bool field_is(const char *name, const char *want)
{
    char value[32] = "left";
    bool got = os_account(name, value, sizeof value);
    return want ? got && !strcmp(value, want) : !got && !value[0];
}

static void account(void)
{
    type_account(ACCOUNT "all=1\n");
    CHECK(field_is("server", "own.example.test"));
    CHECK(field_is("user", "ann"));
    CHECK(field_is("all", "1"));
    CHECK(field_is("token", NULL));
    CHECK(field_is("nothing", NULL));
    CHECK(field_is("", NULL));
    CHECK(field_is(NULL, NULL));
    /* A value saved as a secret by another version of the app stays one. */
    type_account("user*=hidden\n");
    CHECK(field_is("user", NULL));
    /* So does one saved in the open that this version declares a secret. */
    type_account("token=plain\n");
    CHECK(field_is("token", NULL));
    type_account("user=\n");
    CHECK(field_is("user", NULL));
    type_account("user=0123456789012345678901234567890\n");
    CHECK(field_is("user", "0123456789012345678901234567890"));
    type_account("user=01234567890123456789012345678901\n");
    CHECK(field_is("user", NULL));
    CHECK(!os_account("user", NULL, 9) && !os_account("user", out, 0));
    type_account(ACCOUNT);
    declares = NULL;
    CHECK(field_is("user", NULL));
    declares = section;
    caller = NULL;
    CHECK(field_is("user", NULL));
    caller = "shop";
    file[9] ^= 1;
    CHECK(field_is("user", NULL));

    /* The owner's word: none, given, kept with the values, and void for
     * another section. */
    char *work = malloc(RULES_ACCOUNT);
    strcpy(file, ACCOUNT);
    CHECK(field_is("user", NULL));
    CHECK(access_agree("shop", section, sizeof section, work));
    CHECK(!strncmp(file, "agreed ", 7) && strlen(file) == 72 + strlen(ACCOUNT));
    CHECK(!strcmp(file + 72, ACCOUNT));
    CHECK(!strncmp(file + 7, digest_text, RULES_DIGEST));
    for (size_t i = 0; i < RULES_ACCOUNT; ++i)
        CHECK(!work[i]);
    CHECK(field_is("user", "ann"));
    static const char other[] = "fuser\0ha.example.test\0hevil.example.test\0";
    declares = other;
    declares_size = sizeof other;
    CHECK(field_is("user", NULL));
    CHECK_EQ(os_http(&(os_http_t){GET(A)}), OS_DENIED);
    CHECK(access_agree("shop", other, sizeof other, work));
    CHECK(!strcmp(file + 72, ACCOUNT));
    CHECK(field_is("user", "ann"));
    declares = section;
    declares_size = sizeof section;
    CHECK(field_is("user", NULL));
    /* A first agreement, and nothing for a broken section or file. */
    missing = true;
    CHECK(access_agree("shop", section, sizeof section, work));
    CHECK_EQ(strlen(file), 72);
    CHECK(!access_agree("shop", section, sizeof section - 1, work));
    CHECK(!access_agree("shop", NULL, 0, work));
    unreadable = true;
    CHECK(!access_agree("shop", section, sizeof section, work));
    unreadable = false;
    memset(file, 'x', sizeof file - 1);
    file[sizeof file - 1] = 0;
    CHECK(!access_agree("shop", section, sizeof section, work));
    CHECK(access_remove("shop") && missing);
    free(work);
    settled();
}

/* The calls of the QEMU test's probe, in its order, with the section of
 * its app's package and the same answers. */
#define SERVER "app.example.test:8443"
static int asker(unsigned which)
{
    int e = os_http(&asks[which]);
    return e == OS_PENDING ? finish_read() : e;
}

static void qemu_app(void)
{
    char *work = malloc(RULES_ACCOUNT), user[16];
    declares = asker_section;
    declares_size = sizeof asker_section;
    missing = false;
    strcpy(file, "server=" SERVER "\nuser=anna\ntoken*=" TOKEN "\n");
    fresh();
    /* Refused twice with no turn between, and the job is gone at once. */
    CHECK_EQ(os_http(&asks[ASK_ME]), OS_DENIED);
    CHECK(!os_account("user", user, sizeof user));
    CHECK(access_agree("shop", asker_section, sizeof asker_section, work));
    CHECK_EQ(os_http(&asks[ASK_OTHER]), OS_DENIED);
    CHECK(!os_account("token", user, sizeof user));
    CHECK(os_account("user", user, sizeof user) && !strcmp(user, "anna"));
    CHECK_EQ(svc_task(0)->state, S3_FIBER_DONE);
    CHECK_EQ(shared->connections, 0);
    settled();

    answer(0, "GET " SERVER "/me", "200 OK", "{}");
    answer(1, "PUT " SERVER "/items/1", "201 Created", "saved");
    redirect(2, "GET " SERVER "/move", "302 Found", "https://cdn.example.test:8443/file");
    answer(3, "GET cdn.example.test:8443/file", "200 OK", "the file");
    answer(4, "GET " SERVER "/missing", "404 Not Found", "none");
    CHECK_EQ(asker(ASK_ME), 2);
    CHECK_EQ(svc_task(0)->state, S3_FIBER_DONE);
    CHECK_EQ(asker(ASK_ADD), 5);
    CHECK(meta.status == 201 && strstr(shared->request, "\r\n\r\ntwo\nlines"));
    CHECK_EQ(asker(ASK_MOVE), 8);
    CHECK_EQ(asker(ASK_MISSING), 4);
    CHECK_EQ(meta.status, 404);
#define SENT " [Bearer " TOKEN "]\n"
    CHECK(!strcmp(shared->log, "GET " SERVER "/me" SENT "PUT " SERVER "/items/1" SENT "GET " SERVER "/move" SENT
                  "GET cdn.example.test:8443/file []\nGET " SERVER "/missing []\n"));
    settled();

    /* Dropped before its first turn, then asked again at once and dropped
     * with half of the answer there. */
    raw(0, "GET " SERVER "/slow", STALL, "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n", "half", 4);
    fresh();
    CHECK_EQ(os_http(&asks[ASK_SLOW]), OS_PENDING);
    os_cancel();
    CHECK_EQ(os_http_read(out, 512, NULL), OS_FAILED_REQUEST);
    CHECK_EQ(svc_task(0)->state, S3_FIBER_DONE);
    CHECK_EQ(shared->connections, 0);
    CHECK_EQ(os_http(&asks[ASK_SLOW]), OS_PENDING);
    for (uint32_t from = ms; ms - from < 5000;)
        turn();
    CHECK_EQ(os_http_read(out, 512, NULL), OS_PENDING);
    os_cancel();
    CHECK_EQ(os_http_read(out, 512, NULL), OS_FAILED_REQUEST);
    CHECK(!strcmp(shared->log, "GET " SERVER "/slow" SENT));
    settled();
    missing = true;
    CHECK_EQ(os_http(&asks[ASK_ME]), OS_DENIED);
    settled();
    free(work);
    declares = section;
    declares_size = sizeof section;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    REQUIRE(shared != MAP_FAILED);
    lockstep_init();
    int64_t now = time(NULL);
    chain_spec_t ca_spec = {
        .name = "SumiOS app test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY,
    };
    chain_spec_t leaf_spec = {
        .name = "*.example.test", .san = "DNS:*.example.test", .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature", .purpose = "serverAuth", .from = now - DAY,
        .until = now + 90 * DAY,
    };
    chain_cert_t ca, leaf;
    REQUIRE(chain_make(&ca, &ca_spec, NULL) && chain_make(&leaf, &leaf_spec, &ca));
    svc_trust_test_ca(ca.der, ca.size);
    start_server(&leaf);
    static const char *const hosts[] = {"a.example.test", "b.example.test", "own.example.test",
                                        "evil.example.test", "wrong.other.test"};
    for (size_t i = 0; i < sizeof hosts / sizeof *hosts; ++i)
        svc_posix_route(hosts[i], 443, server_port);
    svc_posix_route("a.example.test", 8443, server_port);
    svc_posix_route("a.example.test", 9443, server_port);
    svc_posix_route("app.example.test", 8443, server_port);
    svc_posix_route("cdn.example.test", 8443, server_port);
    svc_posix_route("news.example.test", 443, server_port);

    svc_room_lend(page, lent = sizeof page);
    CHECK_EQ(rules_section(section, sizeof section), sizeof section);
    char *work = malloc(RULES_ACCOUNT);
    missing = true;
    REQUIRE(access_agree("shop", section, sizeof section, work));
    free(work);
    memcpy(digest_text, file + 7, RULES_DIGEST);
    type_account(ACCOUNT);
    account();
    type_account(ACCOUNT);
    requests();
    answers();
    refusals();
    redirects();
    heads();
    web_redirects();
    sends();
    failures();
    one_job();
    stops();
    qemu_app();
    CHECK(svc_room_recall());

    stop_server();
    chain_free(&ca);
    chain_free(&leaf);
    if (!test_failures)
        puts("requests of apps on fibers pass");
    TEST_END();
}
