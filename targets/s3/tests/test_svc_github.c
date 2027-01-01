/* GitHub and Docker on the native service layer, on host fibers, against
 * local servers with certificates made for each run. The release
 * direct.c and api.c run unchanged with their calloc, malloc and free on
 * leases in the page an app lends (svc/glue.c). One server speaks enough
 * of the GitHub REST API, the other enough of the Docker Engine API and
 * accepts only clients whose certificate its own CA signed. The keys
 * live in memory and reach the code under test as PEM text written by
 * OpenSSL. Nothing leaves 127.0.0.1. */
#include <netinet/in.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "test.h"
#include "lockstep.h"
#include "tls_chain.h"
#include "svc_posix.h"
#include "../fiber.h"
#include "../svc/glue.h"
#include "../svc/room.h"
#include "../svc/svc.h"
#include "direct.h"
#include "system/play.h"

enum { DAY = 86400, REPLIES = 4, REPLY_MAX = 16384, OUT = 8192 };
/* The page above each app, as app_host.c lends it: 65,536 less the app's
 * own memory on the Cardputer (hub_t 15,208, docker_t 13,864) rounded up
 * to 16. */
enum { GITHUB_PAGE = 65536 - 15216, DOCKER_PAGE = 65536 - 13872 };

#define REQUIRE(cond)                                                \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("%s:%d: required %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                      \
        }                                                            \
    } while (0)

/* snprintf into an array, failing the run if the text did not fit. */
#define FORMAT(buf, ...)                                                   \
    do {                                                                 \
        int n_ = snprintf(buf, sizeof buf, __VA_ARGS__);                 \
        REQUIRE(n_ >= 0 && (size_t)n_ < sizeof buf);                     \
    } while (0)

/* ---- Servers ------------------------------------------------------------- */

typedef enum {
    SEND,  /* the reply, then close_notify */
    CUT,   /* the reply, then a bare TCP close */
    STALL, /* the reply, then nothing until the client goes */
    PAD,   /* the reply, then `pad` spaces, then close_notify */
} serve_mode_t;

/* A reply is chosen by the first one whose text appears in the request
 * line. Every request line is logged, with the client certificate's
 * common name on the Docker side. */
typedef struct {
    char match[96];
    int mode;
    size_t size, pad;
    char bytes[REPLY_MAX];
} reply_t;

typedef struct {
    reply_t replies[REPLIES];
    volatile int connections, refused, closed_cleanly, tls12;
    volatile size_t log_size;
    char token[64]; /* the token GitHub accepts, empty for none needed */
    char request[4096], peer[64], log[4096];
} shared_t;

static shared_t *shared;
static pid_t server_pid;
static uint16_t github_port, docker_port;

/* Only a guard against a hang: in lockstep (lockstep.h) the client's
 * clock moves while the server waits, so no wait the tests rely on is
 * this long. */
enum { HANG_MS = 60000 };

/* Without blocking: when the socket is full, the server waits for the
 * client to read (lockstep.h), as with 2 MiB of padding. */
static void ssl_write(SSL *ssl, const void *b, size_t n)
{
    int fd = SSL_get_fd(ssl), flags = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    const char *s = b;
    while (n) {
        int w = SSL_write(ssl, s, (int)n);
        if (w <= 0) {
            struct pollfd p = {fd, POLLOUT, 0};
            if (SSL_get_error(ssl, w) == SSL_ERROR_WANT_WRITE && lockstep_poll(&p, 1, HANG_MS) == 1)
                continue;
            break;
        }
        s += w;
        n -= (size_t)w;
    }
    fcntl(fd, F_SETFL, flags);
}

/* The head, then a body of Content-Length bytes. */
static bool read_request(SSL *ssl)
{
    size_t n = 0, need = 0;
    char *r = shared->request;
    while (n < sizeof shared->request - 1) {
        int got = SSL_read(ssl, r + n, 1);
        if (got <= 0)
            return false;
        n += (size_t)got;
        r[n] = 0;
        if (!need && n >= 4 && !memcmp(r + n - 4, "\r\n\r\n", 4)) {
            const char *length = strstr(r, "\r\nContent-Length: ");
            need = n + (length ? strtoul(length + 18, NULL, 10) : 0);
        }
        if (need && n >= need)
            break;
    }
    size_t line = strcspn(r, "\r");
    if (shared->log_size + line + 2 < sizeof shared->log) {
        memcpy(shared->log + shared->log_size, r, line);
        shared->log[shared->log_size + line] = '\n';
        shared->log_size += line + 1;
        shared->log[shared->log_size] = 0;
    }
    return true;
}

/* Silence: read and drop what comes until the client leaves. */
static void linger(int fd)
{
    struct pollfd p = {fd, POLLIN, 0};
    char b[256];
    while (lockstep_poll(&p, 1, HANG_MS) == 1) {
        ssize_t got = recv(fd, b, sizeof b, 0);
        if (got <= 0)
            return;
        lockstep_received(fd, (size_t)got);
    }
}

static const char unauthorized[] =
    "HTTP/1.1 401 Unauthorized\r\nContent-Type: application/json\r\nContent-Length: 40\r\n\r\n"
    "{\"message\":\"Bad credentials\",\"status\":1}";

static void handle(SSL_CTX *ctx, int fd, bool docker)
{
    SSL *ssl = SSL_new(ctx);
    SSL_set_fd(ssl, fd);
    /* Every read of the socket waits on the client. */
    lockstep_tls(ssl, fd, true);
    if (shared->tls12)
        SSL_set_max_proto_version(ssl, TLS1_2_VERSION);
    shared->peer[0] = 0;
    if (SSL_accept(ssl) != 1) {
        shared->refused++;
        goto done;
    }
    if (docker) {
        X509 *peer = SSL_get_peer_certificate(ssl);
        if (!peer) {
            shared->refused++;
            goto done;
        }
        const X509_NAME *subject = X509_get_subject_name(peer);
        const X509_NAME_ENTRY *entry =
            X509_NAME_get_entry(subject, X509_NAME_get_index_by_NID(subject, NID_commonName, -1));
        unsigned char *name = NULL;
        if (entry && ASN1_STRING_to_UTF8(&name, X509_NAME_ENTRY_get_data(entry)) >= 0)
            snprintf(shared->peer, sizeof shared->peer, "%s", (const char *)name);
        OPENSSL_free(name);
        X509_free(peer);
    }
    if (!read_request(ssl))
        goto done;
    size_t line = strcspn(shared->request, "\r");
    const reply_t *reply = NULL;
    for (int i = 0; i < REPLIES && !reply; ++i) {
        const reply_t *r = &shared->replies[i];
        char *at = r->match[0] ? strstr(shared->request, r->match) : NULL;
        if (at && (size_t)(at - shared->request) < line)
            reply = r;
    }
    if (!reply)
        goto done;
    /* GitHub answers 401 to a token it does not know, as the API does. */
    char expected[96];
    FORMAT(expected, "\r\nAuthorization: Bearer %s\r\n", shared->token);
    if (!docker && shared->token[0] && !strstr(shared->request, expected))
        ssl_write(ssl, unauthorized, sizeof unauthorized - 1);
    else
        ssl_write(ssl, reply->bytes, reply->size);
    if (reply->mode == PAD) {
        static char spaces[4096];
        memset(spaces, ' ', sizeof spaces);
        for (size_t at = 0; at < reply->pad; at += sizeof spaces)
            ssl_write(ssl, spaces, reply->pad - at < sizeof spaces ? reply->pad - at : sizeof spaces);
    }
    if (reply->mode == STALL) {
        linger(fd);
        goto done;
    }
    if (reply->mode == CUT)
        goto done;
    /* close_notify, then the client's own or its close. */
    if (SSL_shutdown(ssl) == 0 && SSL_shutdown(ssl) == 1)
        shared->closed_cleanly++;
done:
    SSL_free(ssl);
}

/* Runs until the test ends, or its process is gone after a failure. */
static void serve(int github, int docker, SSL_CTX *hub, SSL_CTX *daemon, pid_t parent)
{
    signal(SIGPIPE, SIG_IGN);
    for (;;) {
        struct pollfd ready[2] = {{github, POLLIN, 0}, {docker, POLLIN, 0}};
        if (getppid() != parent)
            return;
        if (lockstep_poll(ready, 2, 1000) <= 0)
            continue;
        for (int i = 0; i < 2; ++i) {
            if (!(ready[i].revents & POLLIN))
                continue;
            int fd = accept(ready[i].fd, NULL, NULL);
            if (fd < 0)
                continue;
            lockstep_accepted(fd);
            struct timeval limit = {HANG_MS / 1000, 0};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
            shared->connections++;
            handle(i ? daemon : hub, fd, i == 1);
            lockstep_closing(fd);
            close(fd);
        }
    }
}

static int listener(uint16_t *port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof a;
    REQUIRE(fd >= 0 && !bind(fd, (struct sockaddr *)&a, sizeof a) && !listen(fd, 8));
    REQUIRE(!getsockname(fd, (struct sockaddr *)&a, &size));
    *port = ntohs(a.sin_port);
    return fd;
}

static SSL_CTX *context(const chain_cert_t *leaf)
{
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(ctx);
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    REQUIRE(SSL_CTX_use_certificate(ctx, leaf->cert) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey(ctx, leaf->key) == 1);
    return ctx;
}

static void stop_server(void)
{
    if (server_pid > 0) {
        kill(server_pid, SIGKILL);
        waitpid(server_pid, NULL, 0);
        server_pid = 0;
    }
}

/* GitHub's server presents a leaf from the run's CA, trusted next to the
 * roots as the public CA would be. Docker's daemon presents one from its
 * own CA and asks for a client certificate signed by the same CA. */
static void start_servers(const chain_cert_t *hub_leaf, const chain_cert_t *daemon_leaf,
                          const chain_cert_t *daemon_ca)
{
    SSL_CTX *hub = context(hub_leaf), *daemon = context(daemon_leaf);
    X509_STORE *store = SSL_CTX_get_cert_store(daemon);
    REQUIRE(X509_STORE_add_cert(store, daemon_ca->cert) == 1);
    SSL_CTX_set_verify(daemon, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, NULL);
    STACK_OF(X509_NAME) *names = sk_X509_NAME_new_null();
    REQUIRE(names && sk_X509_NAME_push(names, X509_NAME_dup(X509_get_subject_name(daemon_ca->cert))));
    SSL_CTX_set_client_CA_list(daemon, names);
    int github = listener(&github_port), docker = listener(&docker_port);
    fflush(stdout);
    pid_t parent = getpid();
    /* Busy from the fork on, so the clock waits for the server to start. */
    int worker = lockstep_spawn();
    server_pid = fork();
    REQUIRE(server_pid >= 0);
    if (!server_pid) {
        lockstep_become(worker);
        serve(github, docker, hub, daemon, parent);
        _exit(0);
    }
    atexit(stop_server);
    close(github);
    close(docker);
    SSL_CTX_free(hub);
    SSL_CTX_free(daemon);
}

static void reply(int i, const char *match, int mode, const char *head, const void *body, size_t size)
{
    reply_t *r = &shared->replies[i];
    memset(r, 0, sizeof *r);
    FORMAT(r->match, "%s", match);
    r->mode = mode;
    size_t n = strlen(head);
    REQUIRE(n + size <= sizeof r->bytes);
    memcpy(r->bytes, head, n);
    if (size)
        memcpy(r->bytes + n, body, size);
    r->size = n + size;
    if (i + 1 < REPLIES)
        shared->replies[i + 1].match[0] = 0;
}

static void respond_sized(int i, const char *match, const char *status, const void *body, size_t size)
{
    char head[256];
    int n = snprintf(head, sizeof head,
                     "HTTP/1.1 %s\r\nContent-Type: application/json; charset=utf-8\r\n"
                     "Content-Length: %zu\r\n\r\n", status, size);
    REQUIRE(n > 0 && (size_t)n < sizeof head);
    reply(i, match, SEND, head, body, size);
}

static void respond(int i, const char *match, const char *status, const char *body)
{
    respond_sized(i, match, status, body, strlen(body));
}

/* The body in chunks of 61 bytes, as a daemon streams it. */
static void respond_chunked(int i, const char *match, const void *body, size_t size)
{
    static char coded[REPLY_MAX];
    size_t n = 0;
    const uint8_t *p = body;
    for (size_t at = 0; at < size; at += 61) {
        size_t piece = size - at < 61 ? size - at : 61;
        int w = snprintf(coded + n, sizeof coded - n, "%zx\r\n", piece);
        REQUIRE(w > 0 && n + (size_t)w + piece + 2 < sizeof coded);
        n += (size_t)w;
        memcpy(coded + n, p + at, piece);
        n += piece;
        memcpy(coded + n, "\r\n", 2);
        n += 2;
    }
    REQUIRE(n + 5 < sizeof coded);
    memcpy(coded + n, "0\r\n\r\n", 5);
    reply(i, match, SEND,
          "HTTP/1.1 200 OK\r\nContent-Type: application/vnd.docker.multiplexed-stream\r\n"
          "Transfer-Encoding: chunked\r\n\r\n", coded, n + 5);
}

/* The last case's connections are all over (see request), so the counts
 * start clean. */
static void fresh(void)
{
    shared->connections = 0;
    shared->refused = 0;
    shared->log_size = 0;
    shared->log[0] = 0;
    shared->request[0] = 0;
    shared->peer[0] = 0;
}

/* ---- Platform hooks -------------------------------------------------------- */

static bool stop_requested;

bool interrupted(void)
{
    return stop_requested;
}

void svc_random(void *out_bytes, size_t size)
{
    REQUIRE(RAND_bytes(out_bytes, (int)size) == 1);
}

int64_t svc_utc(void)
{
    return time(NULL);
}

static int ready_result;

int network_ready(void)
{
    return ready_result;
}

/* The private files the card would hold. NULL is a missing file. */
enum { GITHUB_INI, DOCKER_INI, DOCK1_CA, DOCK1_CRT, DOCK1_KEY, DOCK2_CA, DOCK2_CRT, DOCK2_KEY, FILES };
static const char *const file_names[FILES] = {"github.ini", "docker.ini", "dock1.ca", "dock1.crt",
                                              "dock1.key", "dock2.ca", "dock2.crt", "dock2.key"};
static const char *files[FILES];
static unsigned loads;

int profile_load(const char *file, char *out, size_t cap)
{
    ++loads;
    for (unsigned i = 0; i < FILES; ++i) {
        if (strcmp(file, file_names[i]))
            continue;
        if (!files[i] || strlen(files[i]) >= cap)
            return -1;
        strcpy(out, files[i]);
        return (int)strlen(files[i]);
    }
    return -1;
}

bool profile_store(const char *id, const char *contents)
{
    (void)id;
    (void)contents;
    return false;
}

/* ftp.c links against the card's transfers. No FTP request is made here. */
transfer_t *file_start(const char *name, bool upload, uint32_t size)
{
    (void)name;
    (void)upload;
    (void)size;
    return NULL;
}
bool file_piece(transfer_t *f, void *bytes, size_t n)
{
    (void)f;
    (void)bytes;
    (void)n;
    return false;
}
bool file_end(transfer_t *f, bool commit)
{
    (void)f;
    (void)commit;
    return false;
}

/* GitHub and Docker play nothing: the real music_command (svc/music.c)
 * finds the player stopped. */
bool play_nami(const os_track_t *tracks, int count, int first)
{
    (void)tracks;
    (void)count;
    (void)first;
    return false;
}

bool play_facts(play_facts_t *out)
{
    *out = (play_facts_t){.version = 1};
    return true;
}

void play_pause(bool pause)
{
    (void)pause;
}

void play_step(int by)
{
    (void)by;
}

void play_stop(void)
{
}

/* ---- Running a job on a fiber --------------------------------------------- */

/* The server process updates its counters after the client is done. */
static bool reaches(volatile int *counter, int value)
{
    for (int k = 0; k < 400 && *counter < value; ++k)
        usleep(5000);
    return *counter >= value;
}

static uint32_t real_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static uint32_t virtual_ms;
static bool cancel_soon;
static uint8_t stack[16384] __attribute__((aligned(16)));
static s3_fiber_t fiber;
static char out[OUT + 1] __attribute__((aligned(4)));
static direct_t job;
static char input[256];

static int run_direct(void *arg)
{
    (void)arg;
    return direct_run(&job);
}

/* As the job layer starts one: the input copied, a fresh output of
 * `limit` bytes. The fiber runs on a virtual clock in lockstep with the
 * servers (lockstep.h): it runs only while they owe it nothing, and the
 * clock moves 1 ms when it waits for time, so a slow or busy host runs
 * the same request, only slower. */
static int request(const char *app, const char *action, const char *text, size_t limit)
{
    FORMAT(input, "%s", text);
    memset(out, 0, sizeof out);
    REQUIRE(limit <= OUT);
    job = (direct_t){.app = app, .action = action, .input = input, .out = out, .limit = limit};
    REQUIRE(s3_fiber_start(&fiber, stack, sizeof stack, run_direct, NULL));
    uint32_t real = real_ms(), from = virtual_ms;
    unsigned steps = 0; /* at this virtual ms */
    for (;;) {
        if (real_ms() - real >= 60000) /* a hang, not a slow host */
            lockstep_report();
        REQUIRE(real_ms() - real < 60000);
        if (!lockstep_quiet()) {
            usleep(20);
            continue;
        }
        lockstep_set_now(virtual_ms);
        s3_fiber_state_t s = s3_fiber_step(&fiber, virtual_ms);
        if (s != S3_FIBER_PARKED && s != S3_FIBER_READY)
            break;
        if (cancel_soon && virtual_ms - from >= 300) {
            /* As the job layer does: the flag, and the fiber's wait ends. */
            cancel_soon = false;
            stop_requested = true;
            s3_fiber_cancel(&fiber);
        }
        if (s3_fiber_due(&fiber, virtual_ms) || ++steps >= 64) {
            ++virtual_ms;
            steps = 0;
        }
    }
    /* The server has read and answered all the client left behind, and
     * counted it, before the test looks. */
    for (real = real_ms(); !lockstep_settled();) {
        if (real_ms() - real >= 60000)
            lockstep_report();
        REQUIRE(real_ms() - real < 60000);
        usleep(20);
    }
    stop_requested = false;
    CHECK_EQ(fiber.state, S3_FIBER_DONE);
    CHECK_EQ(svc_posix_open_count(), 0);
    CHECK_EQ(svc_direct_used(), 0);
    CHECK_EQ(svc_room_stats().leases, 0);
    return fiber.result;
}

/* ---- GitHub ----------------------------------------------------------------- */

static const char github_ini[] = "[profile]\nname=Board\nrepo=sumi-test/board\ntoken=test-token-1\nactions=1\n"
                                 "[profile]\nname=Open\nrepo=sumi-test/open.c\n";

/* Fields the API sends that the app does not read come along, as do a
 * nested object, an array and a null. */
static const char issues[] =
    "[{\"url\":\"https://api.github.com/repos/sumi-test/board/issues/42\",\"id\":1001,\"number\":42,"
    "\"title\":\"Crash on boot\",\"user\":{\"login\":\"anna\",\"id\":7,\"type\":\"User\"},"
    "\"labels\":[{\"name\":\"bug\"}],\"state\":\"open\",\"comments\":2,\"milestone\":null,"
    "\"updated_at\":\"2026-12-21T09:41:00Z\",\"body\":\"Steps\"},"
    "{\"id\":1002,\"number\":7,\"title\":\"Faster \\u00e9cran\",\"user\":{\"login\":\"bo\"},"
    "\"comments\":0,\"pull_request\":{\"url\":\"https://api.github.com/repos/sumi-test/board/pulls/7\","
    "\"merged_at\":null},\"updated_at\":\"2026-12-20T18:05:00Z\",\"body\":null}]";
static const char runs[] =
    "{\"total_count\":1,\"workflow_runs\":[{\"id\":9001,\"name\":\"CI\",\"head_branch\":\"main\","
    "\"status\":\"completed\",\"conclusion\":\"failure\",\"updated_at\":\"2026-12-21T08:05:00Z\","
    "\"actor\":{\"login\":\"robot\"},\"pull_requests\":[]}]}";
static const char list_out[] = "sumi-test/board\ti\tCrash on boot\t#42\t42\t@anna\t09:41\n"
                               "sumi-test/board\tp\tFaster \xc3\xa9" "cran\t#7\t7\t@bo\t18:05\n";
static const char runs_out[] = "sumi-test/board\tx\tCI\tmain\t9001\t@robot\t08:05\n";

static const char issue[] =
    "{\"number\":42,\"title\":\"Crash on boot\",\"user\":{\"login\":\"anna\"},\"comments\":2,"
    "\"body\":\"Steps:\\r\\n1. Boot\\n2. Wait\\u0007\"}";
static const char comments[] =
    "[{\"id\":1,\"user\":{\"login\":\"bo\"},\"body\":\"Seen it too\"},"
    "{\"id\":2,\"user\":{\"login\":\"anna\"},\"body\":\"Fixed in #7\"}]";
static const char files_json[] =
    "[{\"sha\":\"ab\",\"filename\":\"src/boot.c\",\"status\":\"modified\",\"additions\":3,\"deletions\":1,"
    "\"patch\":\"@@ -1,2 +1,4 @@\\n-old\\n+new\"},"
    "{\"filename\":\"logo.png\",\"status\":\"added\",\"additions\":0,\"deletions\":0}]";
static const char jobs_json[] =
    "{\"total_count\":2,\"jobs\":[{\"id\":5,\"name\":\"build\",\"status\":\"completed\",\"conclusion\":\"success\"},"
    "{\"id\":6,\"name\":\"test\",\"status\":\"completed\",\"conclusion\":\"failure\","
    "\"steps\":[{\"name\":\"checkout\",\"status\":\"completed\"}]}]}";

/* `count` issues numbered from 1, as one page of the API. */
static size_t issue_page(char *to, size_t cap, int count)
{
    size_t n = 0;
    to[n++] = '[';
    for (int i = 1; i <= count; ++i) {
        int w = snprintf(to + n, cap - n,
                         "%s{\"number\":%d,\"title\":\"Issue %d\",\"user\":{\"login\":\"u%d\"},"
                         "\"updated_at\":\"2026-12-21T10:%02d:00Z\"}", i > 1 ? "," : "", i, i, i, i);
        REQUIRE(w > 0 && (size_t)w < cap - n);
        n += (size_t)w;
    }
    REQUIRE(n + 1 < cap);
    to[n++] = ']';
    to[n] = 0;
    return n;
}

static void github(void)
{
    files[GITHUB_INI] = github_ini;
    strcpy(shared->token, "test-token-1");

    /* The inbox: open issues and pull requests, then the failed runs. */
    fresh();
    respond(0, "/issues?", "200 OK", issues);
    respond(1, "/actions/runs?", "200 OK", runs);
    int n = request("github", "list", "0", 6143);
    CHECK_EQ(n, (int)(strlen(list_out) + strlen(runs_out)));
    CHECK(!strncmp(out, list_out, strlen(list_out)));
    CHECK(!strcmp(out + strlen(list_out), runs_out));
    CHECK(!strcmp(shared->log,
                  "GET /repos/sumi-test/board/issues?state=open&sort=updated&per_page=20 HTTP/1.1\n"
                  "GET /repos/sumi-test/board/actions/runs?status=failure&per_page=5 HTTP/1.1\n"));
    CHECK(strstr(shared->request, "\r\nHost: api.github.com\r\n"));
    CHECK(strstr(shared->request, "\r\nUser-Agent: SumiOS\r\n"));
    CHECK(strstr(shared->request, "\r\nAuthorization: Bearer test-token-1\r\n"));
    CHECK(reaches(&shared->closed_cleanly, 2));

    /* The index wraps over the profiles, as in the release. The second
     * profile has no token and no actions: one request, no field. */
    fresh();
    shared->token[0] = 0;
    respond(0, "/repos/sumi-test/open.c/issues?", "200 OK", "[]");
    CHECK_EQ(request("github", "list", "3", 6143), 0);
    CHECK(!strcmp(shared->log, "GET /repos/sumi-test/open.c/issues?state=open&sort=updated&per_page=20 HTTP/1.1\n"));
    CHECK(!strstr(shared->request, "Authorization"));
    strcpy(shared->token, "test-token-1");

    /* The runs failing keeps the issues. */
    fresh();
    respond(0, "/issues?", "200 OK", issues);
    respond(1, "/actions/runs?", "500 Internal Server Error", "{}");
    CHECK_EQ(request("github", "list", "0", 6143), (int)strlen(list_out));
    CHECK(!strcmp(out, list_out));

    /* A page of 30 shows 25; a small answer keeps the rows that fit. */
    static char page[REPLY_MAX];
    issue_page(page, sizeof page, 30);
    fresh();
    respond(0, "/issues?", "200 OK", page);
    respond(1, "/actions/runs?", "200 OK", "{\"total_count\":0,\"workflow_runs\":[]}");
    n = request("github", "list", "0", 6143);
    CHECK(n > 0);
    int rows = 0;
    for (const char *p = out; (p = strchr(p, '\n')); ++p)
        ++rows;
    CHECK_EQ(rows, 25);
    CHECK(strstr(out, "\tIssue 25\t#25\t25\t@u25\t10:25\n"));
    CHECK(!strstr(out, "Issue 26"));
    fresh();
    respond(0, "/issues?", "200 OK", issues);
    respond(1, "/actions/runs?", "200 OK", runs);
    size_t first = strcspn(list_out, "\n") + 1;
    CHECK_EQ(request("github", "list", "0", first + 10), (int)first);
    CHECK(!strncmp(out, list_out, first) && !out[first]);

    /* An issue with its comments. */
    fresh();
    respond(0, "/issues/42 ", "200 OK", issue);
    respond(1, "/issues/42/comments?", "200 OK", comments);
    n = request("github", "read", "0\ti\t42", 8191);
    static const char thread[] = "Steps:\n1. Boot\n2. Wait \n\n@bo\nSeen it too\n\n@anna\nFixed in #7";
    CHECK_EQ(n, (int)strlen(thread));
    CHECK(!strcmp(out, thread));
    CHECK(!strcmp(shared->log, "GET /repos/sumi-test/board/issues/42 HTTP/1.1\n"
                               "GET /repos/sumi-test/board/issues/42/comments?per_page=10 HTTP/1.1\n"));
    /* No comments: one request. No body: the title. */
    fresh();
    respond(0, "/issues/7 ", "200 OK",
            "{\"number\":7,\"title\":\"Faster screen\",\"comments\":0,\"body\":null}");
    CHECK_EQ(request("github", "read", "0\tp\t7", 8191), 13);
    CHECK(!strcmp(out, "Faster screen"));
    CHECK_EQ(shared->connections, 1);
    /* A body longer than the reader's 4 KiB string, then the answer's limit. */
    static char long_body[6200];
    memcpy(long_body, "{\"comments\":0,\"body\":\"", 22);
    memset(long_body + 22, 'a', 6000);
    strcpy(long_body + 6022, "\"}");
    fresh();
    respond(0, "/issues/9 ", "200 OK", long_body);
    CHECK_EQ(request("github", "read", "0\ti\t9", 8191), 4095);
    fresh();
    respond(0, "/issues/9 ", "200 OK", long_body);
    CHECK_EQ(request("github", "read", "0\ti\t9", 1000), 1000);

    /* A pull request's files. */
    fresh();
    respond(0, "/pulls/7/files?", "200 OK", files_json);
    n = request("github", "diff", "0\tp\t7", 8191);
    static const char patch[] = "src/boot.c\t+3\t\xe2\x88\x92" "1\n@@ -1,2 +1,4 @@\n-old\n+new\n\nlogo.png\nadded";
    CHECK_EQ(n, (int)strlen(patch));
    CHECK(!strcmp(out, patch));
    CHECK(!strcmp(shared->log, "GET /repos/sumi-test/board/pulls/7/files?per_page=10 HTTP/1.1\n"));
    fresh();
    respond(0, "/pulls/7/files?", "200 OK", "[]");
    CHECK_EQ(request("github", "diff", "0\tp\t7", 8191), OS_CHANGED);

    /* A failed run's jobs. */
    fresh();
    respond(0, "/actions/runs/9001/jobs?", "200 OK", jobs_json);
    CHECK_EQ(request("github", "read", "0\tx\t9001", 8191), 29);
    CHECK(!strcmp(out, "build  success\ntest  failure\n"));
    CHECK(!strcmp(shared->log, "GET /repos/sumi-test/board/actions/runs/9001/jobs?per_page=20 HTTP/1.1\n"));

    /* Refused before any connection. */
    fresh();
    CHECK_EQ(request("github", "read", "1\tx\t9001", 8191), OS_DENIED); /* no actions */
    CHECK_EQ(request("github", "diff", "0\ti\t42", 8191), OS_DENIED);
    CHECK_EQ(request("github", "read", "0\tq\t42", 8191), OS_DENIED);
    CHECK_EQ(request("github", "read", "0\ti\t4a", 8191), OS_DENIED);
    CHECK_EQ(request("github", "read", "0\ti\t123456789012345678901", 8191), OS_DENIED);
    CHECK_EQ(request("github", "read", "0\ti", 8191), OS_DENIED);
    CHECK_EQ(request("github", "close", "0\ti\t42", 8191), OS_DENIED);
    CHECK_EQ(request("github", "list", "x", 6143), OS_DENIED);
    CHECK_EQ(shared->connections, 0);

    /* The profiles, with no network. */
    CHECK_EQ(request("github", "hosts", "", 1023), 44);
    CHECK(!strcmp(out, "Board\tsumi-test/board\nOpen\tsumi-test/open.c\n"));

    /* Statuses, as the release maps them. A redirect is not followed. */
    static const struct {
        const char *status;
        int want;
    } statuses[] = {
        {"401 Unauthorized", OS_DENIED}, {"403 Forbidden", OS_DENIED}, {"404 Not Found", OS_CHANGED},
        {"409 Conflict", OS_CHANGED}, {"410 Gone", OS_FAILED_REQUEST}, {"422 Unprocessable", OS_FAILED_REQUEST},
        {"500 Internal Server Error", OS_FAILED_REQUEST}, {"503 Unavailable", OS_FAILED_REQUEST},
    };
    for (size_t i = 0; i < sizeof statuses / sizeof *statuses; ++i) {
        fresh();
        respond(0, "/issues/42 ", statuses[i].status, "{\"message\":\"no\"}");
        CHECK_EQ(request("github", "read", "0\ti\t42", 8191), statuses[i].want);
    }
    fresh();
    reply(0, "/issues/42 ", SEND,
          "HTTP/1.1 301 Moved Permanently\r\nLocation: https://api.github.com/repositories/1/issues/42\r\n"
          "Content-Length: 0\r\n\r\n", NULL, 0);
    CHECK_EQ(request("github", "read", "0\ti\t42", 8191), OS_FAILED_REQUEST);
    CHECK_EQ(shared->connections, 1);

    /* A wrong token is refused by the server; so is a missing one. */
    fresh();
    strcpy(shared->token, "another-token");
    respond(0, "/issues?", "200 OK", issues);
    CHECK_EQ(request("github", "list", "0", 6143), OS_DENIED);
    CHECK_EQ(request("github", "list", "1", 6143), OS_DENIED);
    strcpy(shared->token, "test-token-1");

    /* Broken, cut, HTML and too large answers. */
    fresh();
    respond(0, "/issues/42 ", "200 OK", "{\"number\":42,\"title\":\"Cut");
    CHECK_EQ(request("github", "read", "0\ti\t42", 8191), OS_FAILED_REQUEST);
    respond(0, "/issues/42 ", "200 OK", "<html><body>Unicorn</body></html>");
    CHECK_EQ(request("github", "read", "0\ti\t42", 8191), OS_FAILED_REQUEST);
    reply(0, "/issues/42 ", CUT, "HTTP/1.1 200 OK\r\nContent-Length: 200\r\n\r\n", issue, strlen(issue));
    CHECK_EQ(request("github", "read", "0\ti\t42", 8191), OS_FAILED_REQUEST);
    reply(0, "/issues?", SEND, "HTTP/1.1 200 OK\r\nContent-Length: 3000000\r\n\r\n", "[", 1);
    CHECK_EQ(request("github", "list", "0", 6143), OS_TOO_LARGE);
    /* No length: the client counts until 2 MiB and stops there. */
    fresh();
    reply(0, "/issues?", PAD, "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n", "[", 1);
    shared->replies[0].pad = 2100000;
    CHECK_EQ(request("github", "list", "0", 6143), OS_TOO_LARGE);

    /* A head like the API's with a token, an ETag, a Link and the rate
     * fields (api.github.com sends about 1,500 bytes without a token)
     * fits, and so does a longer one. */
    static char head[3072];
    int h = snprintf(head, sizeof head,
                     "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
                     "Content-Length: %zu\r\nCache-Control: private, max-age=60, s-maxage=60\r\n"
                     "Vary: Accept, Authorization, Cookie, X-GitHub-OTP,Accept-Encoding, Accept, X-Requested-With\r\n"
                     "ETag: W/\"992aaf92b487506974e4305db4a64326866f3ed48b2ba424cef8fbe4e28f72b0\"\r\n"
                     "X-OAuth-Scopes: repo, workflow\r\nX-Accepted-OAuth-Scopes: repo\r\n"
                     "github-authentication-token-expiration: 2027-03-21 09:00:00 UTC\r\n"
                     "X-GitHub-Media-Type: github.v3; format=json\r\n"
                     "x-github-api-version-selected: 2022-11-28\r\n"
                     "Link: <https://api.github.com/repositories/100000001/issues?state=open&sort=updated&per_page=20&page=2>; rel=\"next\", "
                     "<https://api.github.com/repositories/100000001/issues?state=open&sort=updated&per_page=20&page=31>; rel=\"last\"\r\n"
                     "X-RateLimit-Limit: 5000\r\nX-RateLimit-Remaining: 4999\r\nX-RateLimit-Reset: 1797848624\r\n"
                     "X-RateLimit-Used: 1\r\nx-ratelimit-resource: core\r\n"
                     "Access-Control-Expose-Headers: ETag, Link, Location, Retry-After, X-GitHub-OTP, X-RateLimit-Limit, "
                     "X-RateLimit-Remaining, X-RateLimit-Used, X-RateLimit-Resource, X-RateLimit-Reset, X-OAuth-Scopes, "
                     "X-Accepted-OAuth-Scopes, X-Poll-Interval, X-GitHub-Media-Type, X-GitHub-SSO, X-GitHub-Request-Id, "
                     "Deprecation, Sunset\r\nAccess-Control-Allow-Origin: *\r\n"
                     "Strict-Transport-Security: max-age=31536000; includeSubdomains; preload\r\n"
                     "X-Frame-Options: deny\r\nX-Content-Type-Options: nosniff\r\nX-XSS-Protection: 0\r\n"
                     "Referrer-Policy: origin-when-cross-origin, strict-origin-when-cross-origin\r\n"
                     "Content-Security-Policy: default-src 'none'\r\nServer: github.com\r\n"
                     "X-GitHub-Request-Id: FF3C:32B5AD:39F85D:56063C:6B28F020\r\n\r\n", strlen(issues));
    REQUIRE(h > 1500 && h < 2048);
    fresh();
    reply(0, "/issues?", SEND, head, issues, strlen(issues));
    respond(1, "/actions/runs?", "200 OK", runs);
    CHECK_EQ(request("github", "list", "0", 6143), (int)(strlen(list_out) + strlen(runs_out)));
    /* The same head with one more field of 600 bytes. */
    static const char line[] = "HTTP/1.1 200 OK\r\n";
    memmove(head + sizeof line - 1 + 609, head + sizeof line - 1, (size_t)h - (sizeof line - 1) + 1);
    memcpy(head + sizeof line - 1, "X-Pad: ", 7);
    memset(head + sizeof line - 1 + 7, 'p', 600);
    memcpy(head + sizeof line - 1 + 607, "\r\n", 2);
    REQUIRE(strlen(head) == (size_t)h + 609 && strlen(head) > 2048);
    fresh();
    reply(0, "/issues?", SEND, head, issues, strlen(issues));
    respond(1, "/actions/runs?", "200 OK", runs);
    CHECK_EQ(request("github", "list", "0", 6143), (int)(strlen(list_out) + strlen(runs_out)));

    /* A server that stops answering: 8.5 s per wait on virtual time.
     * Cancelled in the stall, it ends at once. */
    fresh();
    reply(0, "/issues?", STALL, "HTTP/1.1 200 OK\r\nContent-Length: 900\r\n\r\n[", NULL, 0);
    uint32_t from = virtual_ms;
    CHECK_EQ(request("github", "list", "0", 6143), OS_FAILED_REQUEST);
    CHECK(virtual_ms - from >= 8500 && virtual_ms - from < 20000);
    cancel_soon = true;
    from = virtual_ms;
    CHECK(request("github", "list", "0", 6143) < 0);
    CHECK(virtual_ms - from < 2000);

    /* Offline, no file, a bad repository name and a token too long. */
    fresh();
    ready_result = OS_OFFLINE;
    CHECK_EQ(request("github", "list", "0", 6143), OS_OFFLINE);
    ready_result = 0;
    files[GITHUB_INI] = NULL;
    CHECK_EQ(request("github", "list", "0", 6143), OS_UNCONFIGURED);
    files[GITHUB_INI] = "[profile]\nname=Bad\nrepo=sumi-test/../x\n";
    CHECK_EQ(request("github", "list", "0", 6143), OS_UNCONFIGURED);
    files[GITHUB_INI] = "[profile]\nname=Bad\nrepo=no-slash\n";
    CHECK_EQ(request("github", "list", "0", 6143), OS_UNCONFIGURED);
    static char long_token[400];
    FORMAT(long_token, "[profile]\nname=Long\nrepo=a/b\ntoken=%0300d\n", 0);
    files[GITHUB_INI] = long_token;
    CHECK_EQ(request("github", "list", "0", 6143), OS_UNCONFIGURED);
    CHECK_EQ(shared->connections, 0);
    files[GITHUB_INI] = github_ini;
}

/* ---- Docker ----------------------------------------------------------------- */

static const char docker_ini[] = "[profile]\nname=Lab\nhost=docker.example.test\ncontrol=1\n"
                                 "[profile]\nname=Edge\nhost=10.0.0.9\nport=2377\n";
static const char *const web_id = "4f9a3c2d1e0b8a7f6e5d4c3b2a1908f7e6d5c4b3a291807f6e5d4c3b2a190807";
static const char *const db_id = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

/* `count` containers as /containers/json lists them, with the release's
 * fields and some it ignores. A short id is skipped. */
static size_t containers(char *to, size_t cap, int count)
{
    size_t n = 0;
    to[n++] = '[';
    for (int i = 0; i < count; ++i) {
        char id[65];
        if (i < 2)
            memcpy(id, i ? db_id : web_id, sizeof id);
        else
            FORMAT(id, "%064x", i);
        int w = snprintf(to + n, cap - n,
                         "%s{\"Id\":\"%s\",\"Names\":[\"/%s%d\",\"/alias\"],\"Image\":\"%s\","
                         "\"ImageID\":\"sha256:00\",\"Command\":\"run\",\"Created\":1797800000,"
                         "\"Ports\":[{\"PrivatePort\":80,\"Type\":\"tcp\"}],\"Labels\":{},"
                         "\"State\":\"%s\",\"Status\":\"Up 2 hours\",\"HostConfig\":{\"NetworkMode\":\"bridge\"}}",
                         i ? "," : "", id, i == 1 ? "db" : "web", i, i == 1 ? "postgres:17" : "nginx:1.27",
                         i == 1 ? "exited" : "running");
        REQUIRE(w > 0 && (size_t)w < cap - n);
        n += (size_t)w;
    }
    int w = snprintf(to + n, cap - n, "%s{\"Id\":\"abc\",\"Names\":[\"/short\"],\"State\":\"running\"}]",
                     count ? "," : "");
    REQUIRE(w > 0 && (size_t)w < cap - n);
    return n + (size_t)w;
}

/* A multiplexed log: each frame an 8-byte header with the stream and the
 * length, as the daemon sends without a terminal. */
static size_t frames(uint8_t *to, const char *const *lines, unsigned count)
{
    size_t n = 0;
    for (unsigned i = 0; i < count; ++i) {
        size_t len = strlen(lines[i]);
        uint8_t head[8] = {(uint8_t)(1 + i % 2), 0, 0, 0, (uint8_t)(len >> 24), (uint8_t)(len >> 16),
                           (uint8_t)(len >> 8), (uint8_t)len};
        memcpy(to + n, head, 8);
        memcpy(to + n + 8, lines[i], len);
        n += 8 + len;
    }
    return n;
}

static char pem[8][8192];

static const char *pem_text(char *to, size_t cap, X509 *cert, EVP_PKEY *key, bool locked)
{
    BIO *b = BIO_new(BIO_s_mem());
    REQUIRE(b);
    if (cert)
        REQUIRE(PEM_write_bio_X509(b, cert));
    else if (locked)
        REQUIRE(PEM_write_bio_PKCS8PrivateKey(b, key, EVP_aes_128_cbc(), "secret", 6, NULL, NULL));
    else
        REQUIRE(PEM_write_bio_PrivateKey(b, key, NULL, NULL, 0, NULL, NULL));
    int n = BIO_read(b, to, (int)cap - 1);
    REQUIRE(n > 0 && (size_t)n < cap - 1);
    to[n] = 0;
    BIO_free(b);
    return to;
}

typedef struct {
    chain_cert_t ca, other_ca, leaf, rsa, big, ec, stranger;
} docker_keys_t;

static docker_keys_t keys;

/* Profile `slot` (0 or 1) gets the daemon's CA and the given client. */
static void identity(unsigned slot, const chain_cert_t *ca, const chain_cert_t *client)
{
    unsigned at = slot ? DOCK2_CA : DOCK1_CA;
    files[at] = pem_text(pem[slot * 3], sizeof pem[0], ca->cert, NULL, false);
    files[at + 1] = pem_text(pem[slot * 3 + 1], sizeof pem[0], client->cert, NULL, false);
    files[at + 2] = pem_text(pem[slot * 3 + 2], sizeof pem[0], NULL, client->key, false);
}

static void docker(void)
{
    files[DOCKER_INI] = docker_ini;
    identity(0, &keys.ca, &keys.rsa);
    identity(1, &keys.ca, &keys.ec);
    static char list[REPLY_MAX];

    /* The containers, over mutual TLS with an RSA-3072 client key. */
    fresh();
    respond_sized(0, "/containers/json?", "200 OK", list, containers(list, sizeof list, 2));
    int n = request("docker", "list", "0\n", 6143);
    char want[512];
    int w = snprintf(want, sizeof want, "%s\tweb0\trunning\tnginx:1.27\n%s\tdb1\texited\tpostgres:17\n",
                     web_id, db_id);
    REQUIRE(w > 0 && (size_t)w < sizeof want);
    CHECK_EQ(n, w);
    CHECK(!strcmp(out, want));
    CHECK(!strcmp(shared->log, "GET /containers/json?all=1&limit=28 HTTP/1.1\n"));
    CHECK(strstr(shared->request, "\r\nHost: docker.example.test:2376\r\n"));
    CHECK(!strstr(shared->request, "Authorization"));
    CHECK(!strcmp(shared->peer, "sumi docker rsa"));

    /* The second profile: its own dock2 files with a P-256 key, a dotted
     * address the daemon's certificate names, another port, TLS 1.2. */
    fresh();
    shared->tls12 = 1;
    loads = 0;
    CHECK_EQ(request("docker", "list", "1\n", 6143), w);
    CHECK(strstr(shared->request, "\r\nHost: 10.0.0.9:2377\r\n"));
    CHECK(!strcmp(shared->peer, "sumi docker ec"));
    CHECK_EQ(loads, 4);
    shared->tls12 = 0;

    /* 30 containers show 28. A small answer keeps the rows that fit. */
    fresh();
    respond_sized(0, "/containers/json?", "200 OK", list, containers(list, sizeof list, 30));
    n = request("docker", "list", "0\n", 6143);
    int rows = 0;
    for (const char *p = out; (p = strchr(p, '\n')); ++p)
        ++rows;
    CHECK_EQ(rows, 28);
    CHECK_EQ(n, (int)strlen(out));
    fresh();
    respond_sized(0, "/containers/json?", "200 OK", list, containers(list, sizeof list, 2));
    size_t row = strcspn(want, "\n") + 1;
    CHECK_EQ(request("docker", "list", "0\n", row + 50), (int)row);
    CHECK(!strncmp(out, want, row) && !out[row]);
    /* A row that does not fit is left out, and a shorter one after it kept. */
    CHECK_EQ(request("docker", "list", "0\n", row - 1), (int)(strlen(want) - row));
    CHECK(!strcmp(out, want + row));

    /* Logs: multiplexed frames, chunked, stripped to text. */
    static const char *const lines[] = {"server up\n", "warn: \x1b[33mslow\x1b[0m\n", "done\r\n"};
    uint8_t log[512];
    size_t size = frames(log, lines, 3);
    fresh();
    respond_chunked(0, "/logs?", log, size);
    char path[160], target[80];
    FORMAT(target, "0\n%s", web_id);
    n = request("docker", "logs", target, 6143);
    CHECK(!strcmp(out, "server up\nwarn:  [33mslow [0m\ndone\n"));
    CHECK_EQ(n, (int)strlen(out));
    FORMAT(path, "GET /containers/%s/logs?stdout=1&stderr=1&tail=60 HTTP/1.1\n", web_id);
    CHECK(!strcmp(shared->log, path));
    /* A terminal's raw stream, then more than the answer holds. */
    fresh();
    respond(0, "/logs?", "200 OK", "plain tty line\nsecond\n");
    CHECK_EQ(request("docker", "logs", target, 6143), 22);
    CHECK(!strcmp(out, "plain tty line\nsecond\n"));
    static char big[12000];
    memset(big, 'x', sizeof big);
    for (size_t i = 79; i < sizeof big; i += 80)
        big[i] = '\n';
    fresh();
    reply(0, "/logs?", SEND, "HTTP/1.1 200 OK\r\nContent-Length: 12000\r\n\r\n", big, sizeof big);
    CHECK_EQ(request("docker", "logs", target, 6143), 6143);

    /* Start, stop and restart: an empty POST, 204 or 304 as the daemon
     * answers, 404 for a container gone, 409 for one in the way. */
    static const struct {
        const char *action, *status;
        int want;
    } controls[] = {
        {"start", "204 No Content", 0}, {"stop", "204 No Content", 0}, {"restart", "204 No Content", 0},
        {"start", "304 Not Modified", OS_FAILED_REQUEST}, {"stop", "404 Not Found", OS_CHANGED},
        {"restart", "409 Conflict", OS_CHANGED}, {"start", "500 Internal Server Error", OS_FAILED_REQUEST},
        {"stop", "401 Unauthorized", OS_DENIED}, {"stop", "403 Forbidden", OS_DENIED},
    };
    for (size_t i = 0; i < sizeof controls / sizeof *controls; ++i) {
        fresh();
        char match[96];
        FORMAT(match, "/%s HTTP", controls[i].action);
        /* 204 and 304 carry no body and no length. */
        bool empty = !strncmp(controls[i].status, "204", 3) || !strncmp(controls[i].status, "304", 3);
        char head[128];
        FORMAT(head, "HTTP/1.1 %s\r\n%s\r\n", controls[i].status,
                 empty ? "" : "Content-Length: 0\r\n");
        reply(0, match, SEND, head, NULL, 0);
        CHECK_EQ(request("docker", controls[i].action, target, 6143), controls[i].want);
        FORMAT(path, "POST /containers/%s/%s HTTP/1.1\n", web_id, controls[i].action);
        CHECK(!strcmp(shared->log, path));
        CHECK(strstr(shared->request, "\r\nContent-Length: 0\r\n\r\n"));
    }
    /* Refused before any connection: control off, an id that is not 64
     * hex digits, an unknown action, a profile that does not exist. */
    fresh();
    char other[80];
    FORMAT(other, "1\n%s", web_id);
    CHECK_EQ(request("docker", "stop", other, 6143), OS_DENIED);
    CHECK_EQ(request("docker", "logs", "0\nabc", 6143), OS_DENIED);
    FORMAT(other, "0\n%.63sG", web_id);
    CHECK_EQ(request("docker", "logs", other, 6143), OS_DENIED);
    CHECK_EQ(request("docker", "kill", target, 6143), OS_DENIED);
    CHECK_EQ(request("docker", "list", "2\n", 6143), OS_DENIED);
    CHECK_EQ(shared->connections, 0);
    CHECK_EQ(request("docker", "hosts", "", 1023), 38);
    CHECK(!strcmp(out, "Lab\tdocker.example.test\nEdge\t10.0.0.9\n"));

    /* Statuses on the list, and broken answers. */
    fresh();
    respond(0, "/containers/json?", "500 Internal Server Error", "{\"message\":\"no\"}");
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
    respond(0, "/containers/json?", "404 Not Found", "{\"message\":\"page not found\"}");
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_CHANGED);
    respond(0, "/containers/json?", "200 OK", "[{\"Id\":");
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
    reply(0, "/containers/json?", SEND, "HTTP/1.1 200 OK\r\nContent-Length: 2200000\r\n\r\n", "[", 1);
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_TOO_LARGE);

    /* Certificates. Each file is needed: one missing is unconfigured and
     * nothing connects. A locked key or text that is not PEM fails before
     * any connection. */
    for (unsigned i = DOCK1_CA; i <= DOCK1_KEY; ++i) {
        fresh();
        const char *keep = files[i];
        files[i] = NULL;
        CHECK_EQ(request("docker", "list", "0\n", 6143), OS_UNCONFIGURED);
        files[i] = "not a certificate";
        CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
        files[i] = keep;
        CHECK_EQ(shared->connections, 0);
    }
    fresh();
    files[DOCK1_KEY] = pem_text(pem[6], sizeof pem[6], NULL, keys.rsa.key, true);
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
    CHECK_EQ(shared->connections, 0);
    /* The key of another certificate: the daemon refuses the proof. */
    files[DOCK1_KEY] = pem_text(pem[6], sizeof pem[6], NULL, keys.ec.key, false);
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
    files[DOCK1_KEY] = pem_text(pem[2], sizeof pem[2], NULL, keys.rsa.key, false);
    /* An RSA-4096 key's PEM (about 3,270 bytes) does not fit the
     * release's 3,072-byte file buffer: unconfigured, as in the release. */
    fresh();
    identity(0, &keys.ca, &keys.big);
    CHECK(strlen(files[DOCK1_KEY]) >= 3072);
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_UNCONFIGURED);
    CHECK_EQ(shared->connections, 0);
    identity(0, &keys.ca, &keys.rsa);
    /* A daemon whose CA is not the one on the card. */
    fresh();
    files[DOCK1_CA] = pem_text(pem[6], sizeof pem[6], keys.other_ca.cert, NULL, false);
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
    CHECK_EQ(shared->connections, 1);
    files[DOCK1_CA] = pem_text(pem[0], sizeof pem[0], keys.ca.cert, NULL, false);
    /* A client certificate the daemon's CA did not sign. */
    fresh();
    identity(0, &keys.ca, &keys.stranger);
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
    CHECK_EQ(shared->refused, 1);
    CHECK(!shared->log[0]);
    identity(0, &keys.ca, &keys.rsa);
    /* A name the daemon's certificate does not carry. */
    fresh();
    files[DOCKER_INI] = "[profile]\nname=Lab\nhost=other.example.test\n";
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
    CHECK_EQ(shared->connections, 1);
    CHECK(!shared->log[0]);
    /* The public roots and the run's CA do not vouch for a daemon. */
    files[DOCKER_INI] = "[profile]\nname=Lab\nhost=api.github.com\nport=443\n";
    respond(0, "/containers/json?", "200 OK", "[]");
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
    CHECK(!shared->log[0]);
    files[DOCKER_INI] = docker_ini;

    /* Cancelled while the daemon stalls. Offline. No file. */
    fresh();
    reply(0, "/containers/json?", STALL, "HTTP/1.1 200 OK\r\nContent-Length: 900\r\n\r\n[", NULL, 0);
    cancel_soon = true;
    uint32_t from = virtual_ms;
    CHECK(request("docker", "list", "0\n", 6143) < 0);
    CHECK(virtual_ms - from < 2000);
    ready_result = OS_OFFLINE;
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_OFFLINE);
    ready_result = 0;
    files[DOCKER_INI] = NULL;
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_UNCONFIGURED);
    files[DOCKER_INI] = "[profile]\nname=Lab\nhost=bad host\n";
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_UNCONFIGURED);
    files[DOCKER_INI] = docker_ini;
}

/* With nothing lent, neither app has room for its blocks: both fail at
 * once, before any connection. */
static void unlent(void)
{
    fresh();
    respond(0, "/issues?", "200 OK", issues);
    unsigned misses = svc_direct_failures();
    CHECK_EQ(request("github", "list", "0", 6143), OS_FAILED_REQUEST);
    CHECK_EQ(request("docker", "list", "0\n", 6143), OS_FAILED_REQUEST);
    CHECK_EQ(svc_direct_failures() - misses, 2);
    CHECK_EQ(shared->connections, 0);
}

static chain_spec_t client_spec(const char *name, int bits, int64_t now)
{
    return (chain_spec_t){.name = name, .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature",
                          .purpose = "clientAuth", .from = now - DAY, .until = now + 90 * DAY, .bits = bits};
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    REQUIRE(shared != MAP_FAILED);
    lockstep_init();
    int64_t now = time(NULL);
    /* GitHub: a leaf for api.github.com from a CA trusted next to the roots. */
    chain_spec_t public_ca = {
        .name = "SumiOS GitHub test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY,
    };
    chain_spec_t hub_spec = {
        .name = "*.github.com", .san = "DNS:*.github.com,DNS:github.com", .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature", .purpose = "serverAuth", .from = now - DAY, .until = now + 90 * DAY,
    };
    chain_cert_t hub_ca, hub_leaf;
    REQUIRE(chain_make(&hub_ca, &public_ca, NULL) && chain_make(&hub_leaf, &hub_spec, &hub_ca));
    svc_trust_test_ca(hub_ca.der, hub_ca.size);
    /* Docker: the daemon's own CA, as dockerd's --tlscacert, its server
     * certificate with a name and an address, and clients with RSA-3072,
     * RSA-4096 and P-256 keys. */
    chain_spec_t daemon_ca = {
        .name = "SumiOS Docker test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth,clientAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
    chain_spec_t daemon_spec = {
        .name = "docker.example.test", .san = "DNS:docker.example.test,IP:10.0.0.9", .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature,keyEncipherment", .purpose = "serverAuth",
        .from = now - DAY, .until = now + 90 * DAY, .bits = 2048,
    };
    chain_spec_t rsa = client_spec("sumi docker rsa", 3072, now), big = client_spec("sumi docker big", 4096, now),
                 ec = client_spec("sumi docker ec", 0, now), stranger = client_spec("stranger", 0, now);
    REQUIRE(chain_make(&keys.ca, &daemon_ca, NULL) && chain_make(&keys.leaf, &daemon_spec, &keys.ca) &&
            chain_make(&keys.rsa, &rsa, &keys.ca) && chain_make(&keys.big, &big, &keys.ca) &&
            chain_make(&keys.ec, &ec, &keys.ca));
    daemon_ca.name = "Another daemon CA";
    REQUIRE(chain_make(&keys.other_ca, &daemon_ca, NULL) && chain_make(&keys.stranger, &stranger, &keys.other_ca));
    start_servers(&hub_leaf, &keys.leaf, &keys.ca);
    svc_posix_route("api.github.com", 443, github_port);
    svc_posix_route("docker.example.test", 2376, docker_port);
    svc_posix_route("10.0.0.9", 2377, docker_port);
    svc_posix_route("other.example.test", 2376, docker_port);

    unlent();
    static _Alignas(16) uint8_t page[65536];
    svc_room_lend(page, GITHUB_PAGE);
    github();
    CHECK(svc_room_recall());
    svc_room_lend(page, DOCKER_PAGE);
    docker();
    CHECK(svc_room_recall());
    CHECK_EQ(svc_direct_failures(), 2);
    printf("connections made %u\n", svc_posix_connections());

    stop_server();
    chain_free(&hub_ca);
    chain_free(&hub_leaf);
    chain_cert_t *all[] = {&keys.ca, &keys.other_ca, &keys.leaf, &keys.rsa, &keys.big, &keys.ec, &keys.stranger};
    for (size_t i = 0; i < sizeof all / sizeof *all; ++i)
        chain_free(all[i]);
    if (!test_failures)
        puts("GitHub and Docker on fibers pass");
    TEST_END();
}
