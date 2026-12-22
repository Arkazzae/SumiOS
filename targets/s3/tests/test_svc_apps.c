/* News, Nami and the chat service on the native service layer, on host
 * fibers, against a local server with a test CA made for each run. The
 * release direct.c, feeds.c and api.c run unchanged with the fixed pool
 * of svc/glue.c behind their calloc, malloc and free. The chat service
 * is svc/chat.c over the release chat_wire.c. Nothing leaves 127.0.0.1. */
#include <netinet/in.h>
#include <openssl/evp.h>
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
#include "test.h"
#include "tls_chain.h"
#include "svc_posix.h"
#include "../fiber.h"
#include "../svc/glue.h"
#include "../svc/room.h"
#include "../svc/svc.h"
#include "../svc/tasks.h"
#include "direct.h"
#include "../../../components/system/src/files.h"
#include "board/keyboard.h"
#include "radio/radio.h"
#include "sumios/chat.h"
#include "system/play.h"
#include "system/services.h"
#include "system/settings.h"

enum { DAY = 86400, REPLIES = 4, REPLY_MAX = 6144, OUT = 18432 };

#define REQUIRE(cond)                                                \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("%s:%d: required %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                      \
        }                                                            \
    } while (0)

/* ---- Server ------------------------------------------------------------ */

typedef enum {
    SEND,  /* the reply, then close_notify */
    CUT,   /* the reply, then a bare TCP close */
    STALL, /* the reply, then nothing until the client goes */
    LATE,  /* nothing for `delay` real ms, then the reply */
    PAD,   /* the reply, then `pad` filler bytes, then close_notify */
} serve_mode_t;

/* A reply is chosen by the first one whose text appears in the request
 * line. The request line of every connection is logged. */
typedef struct {
    char match[64];
    int mode, delay;
    size_t size, pad;
    char bytes[REPLY_MAX];
} reply_t;

typedef struct {
    reply_t replies[REPLIES];
    volatile int connections, closed_cleanly, stalled;
    volatile size_t request_size, log_size;
    char request[8192], log[4096];
} shared_t;

static shared_t *shared;
static pid_t server_pid;
static uint16_t tls_port, plain_port;

typedef struct {
    SSL *ssl;
    int fd;
} peer_t;

static int peer_read(peer_t *p, void *b, int n)
{
    return p->ssl ? SSL_read(p->ssl, b, n) : (int)recv(p->fd, b, (size_t)n, 0);
}

static void peer_write(peer_t *p, const void *b, size_t n)
{
    const char *s = b;
    while (n) {
        int w = p->ssl ? SSL_write(p->ssl, s, (int)n) : (int)send(p->fd, s, n, 0);
        if (w <= 0)
            return;
        s += w;
        n -= (size_t)w;
    }
}

/* The head, then a body of Content-Length bytes. */
static bool read_request(peer_t *p)
{
    size_t n = 0, need = 0;
    char *r = shared->request;
    while (n < sizeof shared->request - 1) {
        int got = peer_read(p, r + n, 1);
        if (got <= 0)
            return false;
        n += (size_t)got;
        r[n] = 0;
        shared->request_size = n;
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

static void linger(int fd, int ms)
{
    struct pollfd p = {fd, POLLIN, 0};
    char b[256];
    while (poll(&p, 1, ms) == 1 && recv(fd, b, sizeof b, 0) > 0) {}
}

static void handle(SSL_CTX *ctx, int fd, bool tls)
{
    peer_t p = {NULL, fd};
    if (tls) {
        p.ssl = SSL_new(ctx);
        SSL_set_fd(p.ssl, fd);
        if (SSL_accept(p.ssl) != 1)
            goto done;
    }
    if (!read_request(&p))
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
    if (reply->mode == LATE)
        usleep((useconds_t)reply->delay * 1000);
    peer_write(&p, reply->bytes, reply->size);
    for (size_t at = 0; reply->mode == PAD && at < reply->pad; at += 512) {
        static const char filler[512] = {0};
        peer_write(&p, filler, reply->pad - at < 512 ? reply->pad - at : 512);
    }
    if (reply->mode == STALL) {
        shared->stalled = 1;
        linger(fd, 10000);
        goto done;
    }
    if (reply->mode == CUT)
        goto done;
    if (p.ssl && SSL_shutdown(p.ssl) == 0) {
        struct timeval limit = {2, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
        if (SSL_shutdown(p.ssl) == 1)
            shared->closed_cleanly++;
    } else if (!p.ssl) {
        shutdown(fd, SHUT_WR);
        linger(fd, 2000);
    }
done:
    if (p.ssl)
        SSL_free(p.ssl);
}

static void serve(int tls, int plain, SSL_CTX *ctx)
{
    signal(SIGPIPE, SIG_IGN);
    for (;;) {
        struct pollfd ready[2] = {{tls, POLLIN, 0}, {plain, POLLIN, 0}};
        if (poll(ready, 2, -1) <= 0)
            continue;
        for (int i = 0; i < 2; ++i) {
            if (!(ready[i].revents & POLLIN))
                continue;
            int fd = accept(ready[i].fd, NULL, NULL);
            if (fd < 0)
                continue;
            shared->connections++;
            handle(ctx, fd, i == 0);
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

static void start_server(const char *cert, const char *key)
{
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(ctx);
    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
    REQUIRE(SSL_CTX_set_ciphersuites(ctx, "TLS_CHACHA20_POLY1305_SHA256"));
    REQUIRE(SSL_CTX_set1_groups_list(ctx, "X25519"));
    REQUIRE(SSL_CTX_use_certificate_chain_file(ctx, cert) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) == 1);
    int tls = listener(&tls_port), plain = listener(&plain_port);
    fflush(stdout);
    server_pid = fork();
    REQUIRE(server_pid >= 0);
    if (!server_pid) {
        serve(tls, plain, ctx);
        _exit(0);
    }
    close(tls);
    close(plain);
    SSL_CTX_free(ctx);
}

/* Replies for the next run. An empty match ends the table. */
static void reply(int i, const char *match, int mode, const char *head, const void *body, size_t size)
{
    reply_t *r = &shared->replies[i];
    memset(r, 0, sizeof *r);
    snprintf(r->match, sizeof r->match, "%s", match);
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

static void respond(int i, const char *match, int mode, const char *status, const char *type,
                    const char *body)
{
    char head[256];
    snprintf(head, sizeof head, "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n\r\n",
             status, type, strlen(body));
    reply(i, match, mode, head, body, strlen(body));
}

/* A body cut short: 50 bytes fewer than its length, then a bare close. */
static void short_reply(int i, const char *match, const char *body)
{
    char head[128];
    snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n", strlen(body) + 50);
    reply(i, match, CUT, head, body, strlen(body));
}

static void fresh(void)
{
    shared->connections = shared->stalled = 0;
    shared->log_size = 0;
    shared->log[0] = 0;
    shared->request[0] = 0;
    shared->request_size = 0;
}

/* ---- Platform hooks ------------------------------------------------------ */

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

static settings_t settings = {.wifi = true};
static unsigned held, wakes;
static uint8_t radio_state = RADIO_ONLINE;

const settings_t *settings_current(void)
{
    return &settings;
}
void app_hold(void) {}
void app_release(void) {}
bool app_is_chat(void)
{
    return true;
}
void keyboard_wake(void)
{
    ++wakes;
}
void wifi_hold(void)
{
    ++held;
}
void wifi_release(void)
{
    --held;
}
bool wifi_facts(wifi_facts_t *f)
{
    f->state = radio_state;
    return true;
}

/* As the job layer: offline without Wi-Fi. */
static int ready_result;
int network_ready(void)
{
    return settings.wifi ? ready_result : OS_OFFLINE;
}

/* The accounts files the card would hold. */
static const char *news_ini, *nami_ini;

int profile_load(const char *file, char *out, size_t cap)
{
    const char *text = !strcmp(file, "news.ini") ? news_ini : !strcmp(file, "nami.ini") ? nami_ini : NULL;
    if (!text || strlen(text) >= cap)
        return -1;
    strcpy(out, text);
    return (int)strlen(text);
}

bool profile_store(const char *id, const char *contents)
{
    (void)id;
    (void)contents;
    return false;
}

/* FTP links against the card's transfers. test_svc_mail.c runs them on
 * the native FAT. Here no FTP request is made. */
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

/* The player is a stand-in under the real music_command (svc/music.c): it
 * keeps what it was asked to play and owns the list afterwards. */
static struct {
    int count, first;
    char title[2][100], source[2][OS_SOURCE_MAX + 1];
    bool nami;
} played;

bool play_nami(const os_track_t *tracks, int count, int first)
{
    played.count = count;
    played.first = first;
    for (int i = 0; i < count && i < 2; ++i) {
        snprintf(played.title[i], sizeof played.title[i], "%s", tracks[i].title);
        snprintf(played.source[i], sizeof played.source[i], "%s", tracks[i].source);
    }
    played.nami = true;
    return true;
}

bool play_facts(play_facts_t *out)
{
    *out = (play_facts_t){.version = 1, .state = OS_PLAYING, .count = played.count, .track = played.first};
    snprintf(out->owner, sizeof out->owner, "%s", played.nami ? "nami" : "");
    int n = snprintf(out->title, sizeof out->title, "%s", played.title[0]);
    CHECK(n >= 0 && (size_t)n < sizeof out->title);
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
    played.nami = false;
}

static const char *chat_config = "url=https://chat.example.test/v1/chat\nmodel=demo-1\nkey=test-key";

bool files_chat(char *out, size_t capacity)
{
    if (!chat_config || strlen(chat_config) >= capacity)
        return false;
    strcpy(out, chat_config);
    return true;
}

/* ---- Running fibers ------------------------------------------------------ */

static uint32_t real_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static uint32_t virtual_ms;
static uint32_t (*cancel_at)(void);

static bool chat_settled(void)
{
    return os_chat_read(NULL, 0) != OS_CHAT_LOADING;
}

/* Step until nothing is alive, or for the service tasks until chat has
 * its answer: the chat worker then keeps it, parked. Virtual time runs
 * `scale` times faster than real time, so long timeouts finish quickly.
 * Before a stall it runs as real time does until the server is there, and
 * then skips nothing when this process had to wait for the CPU. */
static void drive(s3_fiber_t *f, unsigned scale)
{
    enum { STEP = 5 };
    bool stall = shared->replies[0].mode == STALL;
    uint32_t start = real_ms(), last = start;
    for (;;) {
        uint32_t now = real_ms(), step = now - last;
        last = now;
        if (stall && shared->stalled && step > STEP)
            step = STEP;
        virtual_ms += !stall || shared->stalled ? step * scale : step;
        bool alive;
        if (f) {
            s3_fiber_state_t s = s3_fiber_step(f, virtual_ms);
            alive = s == S3_FIBER_PARKED || s == S3_FIBER_READY;
        } else {
            alive = svc_tasks_step(virtual_ms) > 0 && !chat_settled();
        }
        if (!alive)
            return;
        REQUIRE(real_ms() - start < 30000);
        if (cancel_at && real_ms() - start >= cancel_at()) {
            cancel_at = NULL;
            /* As the job layer would: the flag, and the fiber's wait ends. */
            if (f) {
                stop_requested = true;
                s3_fiber_cancel(f);
            } else {
                os_chat_cancel();
            }
        }
        uint32_t due = f ? s3_fiber_due(f, virtual_ms) : svc_tasks_due(virtual_ms);
        if (due)
            usleep(500);
    }
}

static uint32_t soon(void)
{
    return 300;
}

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

/* As jobs.c starts a job: input copied, a fresh output of `limit`. */
static int request(const char *app, const char *action, const char *text, size_t limit, bool portal,
                   unsigned scale)
{
    snprintf(input, sizeof input, "%s", text);
    memset(out, 0, sizeof out);
    job = (direct_t){.app = app, .action = action, .input = input, .out = out, .limit = limit,
                     .portal = portal};
    REQUIRE(s3_fiber_start(&fiber, stack, sizeof stack, run_direct, NULL));
    drive(&fiber, scale);
    stop_requested = false;
    CHECK_EQ(fiber.state, S3_FIBER_DONE);
    CHECK_EQ(svc_posix_open_count(), 0);
    CHECK_EQ(svc_direct_used(), 0);
    return fiber.result;
}

/* ---- News ------------------------------------------------------------------ */

static const char rss[] =
    "<?xml version=\"1.0\"?><rss version=\"2.0\"><channel><title>Tech</title>"
    "<item><title>Chips &amp; boards</title><description><![CDATA[<p>New <b>board</b> out]]>"
    "</description><pubDate>Mon, 21 Dec 2026 09:41:00 GMT</pubDate></item>"
    "<item><title>Second</title><pubDate>Mon, 21 Dec 2026 08:05:00 GMT</pubDate></item>"
    "</channel></rss>";
static const char atom[] =
    "<feed xmlns=\"http://www.w3.org/2005/Atom\"><entry><title>Atom &lt;one&gt;</title>"
    "<summary>Short</summary><content>Longer text</content>"
    "<updated>2026-12-21T07:24:00Z</updated></entry></feed>";

static void news(void)
{
    news_ini = "[profile]\nname=Tech\nurl=https://news.example.test/rss\n"
               "[profile]\nname=Atom\nurl=https://news.example.test:443/atom.xml\n";
    fresh();
    respond(0, "/rss", SEND, "200 OK", "application/rss+xml", rss);
    respond(1, "/atom", SEND, "200 OK", "application/atom+xml", atom);
    int n = request("news", "list", "", 8191, false, 1);
    CHECK_EQ(n, (int)strlen(out));
    /* Atom's content replaces its summary. */
    CHECK(!strcmp(out, "Tech\tChips & boards\t09:41\tNew board out\n"
                       "Tech\tSecond\t08:05\tSecond\n"
                       "Atom\tAtom <one>\t07:24\tLonger text\n"));
    CHECK(!strcmp(shared->log, "GET /rss HTTP/1.1\nGET /atom.xml HTTP/1.1\n"));
    CHECK(strstr(shared->request, "\r\nHost: news.example.test\r\n"));
    CHECK(!strstr(shared->request, "Authorization"));

    /* One feed failing keeps the other. */
    fresh();
    respond(0, "/rss", SEND, "500 Oops", "text/plain", "no");
    respond(1, "/atom", SEND, "200 OK", "application/atom+xml", atom);
    CHECK(request("news", "list", "", 8191, false, 1) > 0);
    CHECK(!strncmp(out, "Atom\t", 5));

    /* Every feed failing is the error. */
    static const struct {
        int mode;
        const char *status, *body;
        int want;
    } failures[] = {
        {SEND, "500 Oops", "no", OS_FAILED_REQUEST},
        {SEND, "401 No", "no", OS_DENIED},
        {SEND, "404 Gone", "no", OS_CHANGED},
        {SEND, "200 OK", "<html><body>not a feed</body></html>", OS_FAILED_REQUEST},
        {SEND, "200 OK", "<rss><channel><item><title>Cut", OS_FAILED_REQUEST},
        {SEND, "200 OK", "<rss><item><description><![CDATA[never closed", OS_FAILED_REQUEST},
        {CUT, "200 OK", "<rss><channel><item><title>A</title></item></channel></rss>", OS_FAILED_REQUEST},
        {SEND, "200 OK", "", OS_FAILED_REQUEST},
    };
    news_ini = "[profile]\nname=Tech\nurl=https://news.example.test/rss\n";
    for (size_t i = 0; i < sizeof failures / sizeof *failures; ++i) {
        fresh();
        if (failures[i].mode == CUT)
            short_reply(0, "/rss", failures[i].body);
        else
            respond(0, "/rss", failures[i].mode, failures[i].status, "text/xml", failures[i].body);
        CHECK_EQ(request("news", "list", "", 8191, false, 1), failures[i].want);
    }
    /* Too much for the reply: the items that fit. */
    fresh();
    respond(0, "/rss", SEND, "200 OK", "application/rss+xml", rss);
    CHECK_EQ(request("news", "list", "", 50, false, 1), (int)strlen("Tech\tChips & boards\t09:41\tNew board out\n"));

    /* A server that stops answering: 8.5 s per wait on virtual time. */
    fresh();
    reply(0, "/rss", STALL, "HTTP/1.1 200 OK\r\nContent-Length: 900\r\n\r\n<rss><item>", NULL, 0);
    uint32_t from = virtual_ms, before = real_ms();
    CHECK_EQ(request("news", "list", "", 8191, false, 100), OS_FAILED_REQUEST);
    CHECK(virtual_ms - from >= 8500 && virtual_ms - from < 20000);
    CHECK(real_ms() - before < 5000);
    /* Cancelled during the stall: it ends at once. */
    fresh();
    cancel_at = soon;
    before = real_ms();
    CHECK(request("news", "list", "", 8191, false, 1) < 0);
    CHECK(real_ms() - before < 2000);

    /* Offline, unconfigured, a broken account file and an unknown action. */
    ready_result = OS_OFFLINE;
    CHECK_EQ(request("news", "list", "", 8191, false, 1), OS_OFFLINE);
    ready_result = 0;
    CHECK_EQ(request("news", "read", "", 8191, false, 1), OS_DENIED);
    news_ini = "[profile]\nname=Plain\nurl=http://news.example.test/rss\n";
    CHECK_EQ(request("news", "list", "", 8191, false, 1), OS_UNCONFIGURED);
    news_ini = NULL;
    CHECK_EQ(request("news", "list", "", 8191, false, 1), OS_UNCONFIGURED);
    CHECK_EQ(svc_direct_failures(), 0);
}

/* ---- Nami ------------------------------------------------------------------ */

/* Synthetic 31x29 JPEG from tests/test_album_jpeg.c: red, green, blue and
 * white quarters. */
static const uint8_t cover_jpeg[] = {
    255, 216, 255, 224, 0, 16, 74, 70, 73, 70, 0, 1, 1, 0, 0, 1,
    0, 1, 0, 0, 255, 219, 0, 67, 0, 3, 2, 2, 3, 2, 2, 3,
    3, 3, 3, 4, 3, 3, 4, 5, 8, 5, 5, 4, 4, 5, 10, 7,
    7, 6, 8, 12, 10, 12, 12, 11, 10, 11, 11, 13, 14, 18, 16, 13,
    14, 17, 14, 11, 11, 16, 22, 16, 17, 19, 20, 21, 21, 21, 12, 15,
    23, 24, 22, 20, 24, 18, 20, 21, 20, 255, 219, 0, 67, 1, 3, 4,
    4, 5, 4, 5, 9, 5, 5, 9, 20, 13, 11, 13, 20, 20, 20, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 255, 192,
    0, 17, 8, 0, 29, 0, 31, 3, 1, 34, 0, 2, 17, 1, 3, 17,
    1, 255, 196, 0, 23, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 8, 9, 10, 255, 196, 0, 20, 16, 1,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    255, 196, 0, 23, 1, 0, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 6, 7, 9, 10, 255, 196, 0, 20, 17, 1, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255,
    221, 0, 4, 0, 2, 255, 218, 0, 12, 3, 1, 0, 2, 17, 3, 17,
    0, 63, 0, 157, 0, 35, 21, 77, 99, 0, 73, 51, 30, 255, 208, 207,
    112, 21, 76, 14, 233, 108, 4, 172, 28, 63, 255, 217,
};

static const char albums_json[] =
    "{\"subsonic-response\":{\"status\":\"ok\",\"version\":\"1.16.1\",\"albumList2\":{\"album\":["
    "{\"id\":\"al-1\",\"name\":\"First Light\",\"artist\":\"Quiet Band\",\"year\":2024},"
    "{\"id\":\"al-2\",\"name\":\"Second\",\"artist\":\"Other\",\"songCount\":3}]}}}";
static const char album_json[] =
    "{\"subsonic-response\":{\"status\":\"ok\",\"album\":{\"id\":\"al-1\",\"name\":\"First Light\","
    "\"artist\":\"Quiet Band\",\"coverArt\":\"cv-1\",\"song\":["
    "{\"id\":\"tr-1\",\"title\":\"Dawn\",\"duration\":201},"
    "{\"id\":\"tr-2\",\"title\":\"Noon \\u00e9t\\u00e9\",\"duration\":185}]}}}";

/* The token is md5(password + salt), as the Subsonic API defines it. */
static bool signed_right(const char *line, const char *password)
{
    const char *t = strstr(line, "&t="), *s = strstr(line, "&s=");
    if (!t || !s || strspn(t + 3, "0123456789abcdef") != 32 || strspn(s + 3, "0123456789abcdef") != 24)
        return false;
    char joined[128], hex[33];
    snprintf(joined, sizeof joined, "%s%.24s", password, s + 3);
    uint8_t d[16];
    unsigned size = 16;
    REQUIRE(EVP_Digest(joined, strlen(joined), d, &size, EVP_md5(), NULL));
    for (int k = 0; k < 16; ++k)
        snprintf(hex + 2 * k, 3, "%02x", d[k]);
    return !memcmp(hex, t + 3, 32);
}

static void nami(void)
{
    nami_ini = "[profile]\nname=Home\nurl=https://music.example.test/\nuser=anna b\npassword=se&same\n";
    fresh();
    respond(0, "getAlbumList2.view", SEND, "200 OK", "application/json", albums_json);
    CHECK(request("nami", "albums", "0\t0", 8191, false, 1) > 0);
    CHECK(!strcmp(out, "al-1\tFirst Light\tQuiet Band\t2024\nal-2\tSecond\tOther\t\n"));
    CHECK(!strncmp(shared->log, "GET /rest/getAlbumList2.view?u=anna%20b&t=", 42));
    CHECK(strstr(shared->log, "&v=1.16.1&c=SumiOS&f=json&type=newest&size=20&offset=0 HTTP/1.1\n"));
    CHECK(signed_right(shared->log, "se&same"));
    CHECK(strstr(shared->request, "\r\nHost: music.example.test\r\n"));
    fresh();
    respond(0, "getAlbumList2.view", SEND, "200 OK", "application/json", albums_json);
    CHECK(request("nami", "albums", "0\t3", 8191, false, 1) > 0);
    CHECK(strstr(shared->log, "&offset=60 HTTP/1.1\n"));

    /* Tracks for the app carry signed stream addresses. */
    fresh();
    respond(0, "getAlbum.view", SEND, "200 OK", "application/json", album_json);
    CHECK(request("nami", "tracks", "0\tal-1", 8191, false, 1) > 0);
    CHECK(strstr(shared->log, "GET /rest/getAlbum.view?u=anna%20b&t="));
    CHECK(strstr(shared->log, "&id=al-1 HTTP/1.1\n"));
    char *second = strchr(out, '\n');
    REQUIRE(second);
    CHECK(!strncmp(out, "Dawn\t201\thttps://music.example.test/rest/stream.view?u=anna%20b&t=", 66));
    CHECK(strstr(out, "&id=tr-1&format=mp3&maxBitRate=192\n"));
    CHECK(signed_right(out, "se&same"));
    CHECK(!strncmp(second + 1, "Noon \xc3\xa9t\xc3\xa9\t185\thttps://", 23));
    /* The paired browser gets ids only. */
    fresh();
    respond(0, "getAlbum.view", SEND, "200 OK", "application/json", album_json);
    CHECK(request("nami", "tracks", "0\tal-1", 8191, true, 1) > 0);
    CHECK(!strcmp(out, "Dawn\t201\ttr-1\nNoon \xc3\xa9t\xc3\xa9\t185\ttr-2\n"));

    /* Play hands the list to the player and returns nothing. */
    fresh();
    memset(&played, 0, sizeof played);
    respond(0, "getAlbum.view", SEND, "200 OK", "application/json", album_json);
    CHECK_EQ(request("nami", "play", "0\tal-1\t0\t1", 8191, true, 1), 0);
    CHECK_EQ(played.count, 2);
    CHECK_EQ(played.first, 1);
    CHECK(!strcmp(played.title[0], "Dawn"));
    CHECK(strstr(played.source[1], "/rest/stream.view?u=anna%20b&t=") && strstr(played.source[1], "&id=tr-2&"));
    CHECK(signed_right(played.source[1], "se&same"));
    CHECK(!out[0]);
    CHECK_EQ(request("nami", "play", "0\tal-1\t0\t1", 8191, false, 1), OS_DENIED);

    /* The cover: the album, then its art, decoded and stretched to 96 by 96. */
    fresh();
    respond(0, "getAlbum.view", SEND, "200 OK", "application/json", album_json);
    char head[128];
    snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n",
             sizeof cover_jpeg);
    reply(1, "getCoverArt.view", SEND, head, cover_jpeg, sizeof cover_jpeg);
    CHECK_EQ(request("nami", "cover", "0\tal-1", OUT, false, 1), OUT);
    CHECK(strstr(shared->log, "GET /rest/getCoverArt.view?u=anna%20b&t="));
    CHECK(strstr(shared->log, "&id=cv-1&size=96 HTTP/1.1\n"));
    const uint16_t *pixels = (const uint16_t *)out;
    CHECK_EQ(pixels[0], 0xf800);
    CHECK_EQ(pixels[95], 0x07e0);
    CHECK_EQ(pixels[95 * 96], 0x001f);
    CHECK_EQ(pixels[95 * 96 + 95], 0xffff);
    /* A cover larger than 16 KiB is refused, and so is a small output. */
    fresh();
    respond(0, "getAlbum.view", SEND, "200 OK", "application/json", album_json);
    reply(1, "getCoverArt.view", PAD, "HTTP/1.1 200 OK\r\nContent-Length: 20000\r\n\r\n", NULL, 0);
    shared->replies[1].pad = 20000;
    CHECK_EQ(request("nami", "cover", "0\tal-1", OUT, false, 1), OS_FAILED_REQUEST);
    fresh();
    respond(0, "getAlbum.view", SEND, "200 OK", "application/json", album_json);
    CHECK_EQ(request("nami", "cover", "0\tal-1", 8191, false, 1), OS_TOO_LARGE);
    CHECK_EQ(shared->connections, 1);

    /* Server errors and malformed answers. */
    static const struct {
        int mode;
        const char *status, *body;
        int want;
    } failures[] = {
        {SEND, "200 OK", "{\"subsonic-response\":{\"status\":\"failed\",\"error\":{\"code\":40}}}", OS_DENIED},
        {SEND, "401 No", "{}", OS_DENIED},
        {SEND, "404 Gone", "{}", OS_CHANGED},
        {SEND, "503 Busy", "{}", OS_FAILED_REQUEST},
        {SEND, "200 OK", "{\"subsonic-response\":{\"status\":\"ok\",\"albumList2\":{\"album\":[{", OS_FAILED_REQUEST},
        {SEND, "200 OK", "<html>proxy error</html>", OS_FAILED_REQUEST},
        {CUT, "200 OK", albums_json, OS_FAILED_REQUEST},
    };
    for (size_t i = 0; i < sizeof failures / sizeof *failures; ++i) {
        fresh();
        if (failures[i].mode == CUT)
            short_reply(0, "getAlbumList2.view", failures[i].body);
        else
            respond(0, "getAlbumList2.view", failures[i].mode, failures[i].status, "application/json",
                    failures[i].body);
        CHECK_EQ(request("nami", "albums", "0\t0", 8191, false, 1), failures[i].want);
    }
    /* A stall times out after 8.5 s of virtual time, a cancel at once. */
    fresh();
    reply(0, "getAlbumList2.view", STALL, "HTTP/1.1 200 OK\r\nContent-Length: 400\r\n\r\n{", NULL, 0);
    uint32_t from = virtual_ms;
    CHECK_EQ(request("nami", "albums", "0\t0", 8191, false, 100), OS_FAILED_REQUEST);
    CHECK(virtual_ms - from >= 8500 && virtual_ms - from < 20000);
    fresh();
    cancel_at = soon;
    uint32_t before = real_ms();
    CHECK(request("nami", "albums", "0\t0", 8191, false, 1) < 0);
    CHECK(real_ms() - before < 2000);

    /* Bad input and accounts. */
    CHECK_EQ(request("nami", "albums", "0\tx", 8191, false, 1), OS_DENIED);
    CHECK_EQ(request("nami", "albums", "4\t0", 8191, false, 1), OS_DENIED);
    CHECK_EQ(request("nami", "rename", "0\tal-1", 8191, false, 1), OS_DENIED);
    nami_ini = "[profile]\nname=Home\nurl=https://music.example.test/?x=1\nuser=a\npassword=b\n";
    CHECK_EQ(request("nami", "albums", "0\t0", 8191, false, 1), OS_UNCONFIGURED);
    CHECK_EQ(svc_direct_failures(), 0);
}

/* ---- Chat ------------------------------------------------------------------ */

static const char stream_body[] =
    ": keep-alive\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":\"Hel\"}}]}\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"lo \\u0142\"}}]}\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
    "data: [DONE]\n\n";

/* A streamed answer comes in chunks, without a length. */
static void chunked(int i, int mode, const char *body, size_t cut)
{
    char bytes[REPLY_MAX];
    size_t n = (size_t)snprintf(bytes, sizeof bytes,
                                "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                "Transfer-Encoding: chunked\r\n\r\n");
    size_t total = cut ? cut : strlen(body);
    for (size_t at = 0; at < total;) {
        size_t k = total - at < 37 ? total - at : 37;
        n += (size_t)snprintf(bytes + n, sizeof bytes - n, "%zx\r\n", k);
        memcpy(bytes + n, body + at, k);
        n += k;
        n += (size_t)snprintf(bytes + n, sizeof bytes - n, "\r\n");
        at += k;
    }
    if (!cut)
        n += (size_t)snprintf(bytes + n, sizeof bytes - n, "0\r\n\r\n");
    bytes[n] = 0;
    reply(i, "/v1/chat", mode, bytes, NULL, 0);
}

static os_chat_state_t chat(unsigned scale, char *answer)
{
    const os_chat_message_t messages[3] = {
        {.text = "Hi \"there\"\n"}, {.text = "Hello.", .assistant = true}, {.text = "Again"}};
    os_chat_state_t s = os_chat_send(messages, 3);
    if (s != OS_CHAT_LOADING)
        return s;
    CHECK_EQ(os_chat_send(messages, 3), OS_CHAT_BUSY);
    drive(NULL, scale);
    CHECK_EQ(held, 0);
    CHECK_EQ(svc_posix_open_count(), 0);
    return os_chat_read(answer, OS_CHAT_REPLY);
}

static void chats(void)
{
    char answer[OS_CHAT_REPLY];
    os_chat_settings_t shown;
    CHECK(os_chat_select(OS_CHAT_CUSTOM));
    CHECK(os_chat_settings(&shown));
    CHECK(!strcmp(shown.url, "https://chat.example.test/v1/chat") && !strcmp(shown.model, "demo-1") &&
          shown.key);

    fresh();
    chunked(0, SEND, stream_body, 0);
    wakes = 0;
    CHECK_EQ(chat(1, answer), OS_CHAT_DONE);
    CHECK(!strcmp(answer, "Hello \xc5\x82"));
    CHECK(wakes >= 2);
    const char *r = shared->request;
    CHECK(!strncmp(r, "POST /v1/chat HTTP/1.1\r\nHost: chat.example.test\r\n", 49));
    CHECK(strstr(r, "\r\nContent-Type: application/json\r\n"));
    CHECK(strstr(r, "\r\nAuthorization: Bearer test-key\r\n"));
    static const char body[] = "{\"model\":\"demo-1\",\"stream\":true,\"messages\":["
                               "{\"role\":\"user\",\"content\":\"Hi \\\"there\\\"\\n\"},"
                               "{\"role\":\"assistant\",\"content\":\"Hello.\"},"
                               "{\"role\":\"user\",\"content\":\"Again\"}]}";
    char length[48];
    snprintf(length, sizeof length, "\r\nContent-Length: %zu\r\n", strlen(body));
    CHECK(strstr(r, length));
    const char *sent = strstr(r, "\r\n\r\n");
    CHECK(sent && !strcmp(sent + 4, body));
    CHECK_EQ(shared->connections, 1);

    /* One JSON object with a length. */
    fresh();
    respond(0, "/v1/chat", SEND, "200 OK", "application/json",
            "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"Plain\"},"
            "\"finish_reason\":\"stop\"}]}");
    CHECK_EQ(chat(1, answer), OS_CHAT_DONE);
    CHECK(!strcmp(answer, "Plain"));
    /* A slow first byte, past 8.5 s, inside the 90 s for the exchange. */
    fresh();
    chunked(0, LATE, stream_body, 0);
    shared->replies[0].delay = 150;
    uint32_t from = virtual_ms;
    CHECK_EQ(chat(100, answer), OS_CHAT_DONE);
    CHECK(virtual_ms - from >= 15000);

    static const struct {
        int mode;
        const char *status, *body;
        os_chat_state_t want;
    } failures[] = {
        {SEND, "401 No", "{\"error\":{\"message\":\"bad key\"}}", OS_CHAT_AUTH},
        {SEND, "403 No", "{}", OS_CHAT_AUTH},
        {SEND, "429 Slow down", "{}", OS_CHAT_LIMIT},
        {SEND, "500 Oops", "{}", OS_CHAT_FAILED},
        {SEND, "302 Elsewhere", "", OS_CHAT_FAILED},
        {SEND, "200 OK", "{\"error\":{\"message\":\"nope\"}}", OS_CHAT_FAILED},
        {SEND, "200 OK", "<html>gateway</html>", OS_CHAT_FAILED},
        {SEND, "200 OK", "data: {\"choices\":[{\"delta\":{\"content\":\"x\"}}]}\n\ndata: [NOPE]\n\n", OS_CHAT_FAILED},
    };
    for (size_t i = 0; i < sizeof failures / sizeof *failures; ++i) {
        fresh();
        respond(0, "/v1/chat", failures[i].mode, failures[i].status, "application/json", failures[i].body);
        CHECK_EQ(chat(1, answer), failures[i].want);
        CHECK_EQ(shared->connections, 1);
    }
    /* Cut mid-answer: what came stays readable, the state says failed. */
    fresh();
    chunked(0, CUT, stream_body, 120);
    CHECK_EQ(chat(1, answer), OS_CHAT_FAILED);
    CHECK(!strcmp(answer, "Hel"));
    /* A length too large for the reader. */
    fresh();
    reply(0, "/v1/chat", SEND, "HTTP/1.1 200 OK\r\nContent-Length: 300000\r\n\r\n", NULL, 0);
    CHECK_EQ(chat(1, answer), OS_CHAT_LIMIT);

    /* A server that never answers: the 90 s deadline, on virtual time. */
    fresh();
    reply(0, "/v1/chat", STALL, "", NULL, 0);
    from = virtual_ms;
    uint32_t before = real_ms();
    CHECK_EQ(chat(200, answer), OS_CHAT_FAILED);
    CHECK(virtual_ms - from >= 90000 && virtual_ms - from < 120000);
    CHECK(real_ms() - before < 5000);
    /* Cancelled while it waits: idle at once, and the slot is free again. */
    fresh();
    reply(0, "/v1/chat", STALL, "", NULL, 0);
    cancel_at = soon;
    before = real_ms();
    CHECK_EQ(chat(1, answer), OS_CHAT_IDLE);
    CHECK(real_ms() - before < 2000);
    CHECK(!answer[0]);
    fresh();
    respond(0, "/v1/chat", SEND, "200 OK", "application/json",
            "{\"choices\":[{\"message\":{\"content\":\"Back\"}}]}");
    CHECK_EQ(chat(1, answer), OS_CHAT_DONE);
    CHECK(!strcmp(answer, "Back"));

    /* Offline, configuration and limits fail before any connection. */
    fresh();
    radio_state = RADIO_FAILED;
    CHECK_EQ(chat(100, answer), OS_CHAT_OFFLINE);
    radio_state = RADIO_ONLINE;
    settings.wifi = false;
    CHECK_EQ(chat(1, answer), OS_CHAT_OFFLINE);
    settings.wifi = true;
    const char *good = chat_config;
    chat_config = "url=https://chat.example.test/other\nmodel=demo-1\nkey=test-key";
    CHECK_EQ(chat(1, answer), OS_CHAT_CONFIG);
    CHECK(os_chat_select(OS_CHAT_CUSTOM));
    chat_config = "url=http://chat.example.test/v1/chat\nmodel=demo-1";
    CHECK_EQ(chat(1, answer), OS_CHAT_CONFIG);
    chat_config = good;
    const os_chat_message_t last_from_assistant[1] = {{.text = "x", .assistant = true}};
    CHECK_EQ(os_chat_send(last_from_assistant, 1), OS_CHAT_LIMIT);
    CHECK_EQ(shared->connections, 0);
    chat_end_app();
    CHECK_EQ(os_chat_read(answer, sizeof answer), OS_CHAT_IDLE);
}

/* The chat service's plain http:// path, for a server on the owner's LAN,
 * at the seam: a POST with a body and fields to a private address. */
static int plain_post(void *arg)
{
    (void)arg;
    static const char *const fields[] = {"Content-Type: application/json", NULL};
    svc_request_t rq = {.post = true, .url = "http://10.0.0.7:8080/v1/chat", .fields = fields,
                        .body = "{\"a\":1}", .body_size = 7, .timeout = 5000};
    svc_http_t h;
    int e = svc_http_open(&h, &rq);
    char b[64] = "";
    int n = e ? e : svc_http_read(&h, b, sizeof b - 1);
    if (n > 0 && svc_http_read(&h, b + n, sizeof b - 1 - (size_t)n) != 0)
        n = -100;
    svc_http_close(&h);
    return n == 5 && !memcmp(b, "plain", 5) ? h.status : n;
}

static void plain(void)
{
    fresh();
    respond(0, "/v1/chat", SEND, "200 OK", "application/json", "plain");
    REQUIRE(s3_fiber_start(&fiber, stack, sizeof stack, plain_post, NULL));
    drive(&fiber, 1);
    CHECK_EQ(fiber.result, 200);
    CHECK(!strncmp(shared->request, "POST /v1/chat HTTP/1.1\r\nHost: 10.0.0.7:8080\r\n", 45));
    CHECK(strstr(shared->request, "\r\nContent-Type: application/json\r\nContent-Length: 7\r\n"));
    CHECK(strstr(shared->request, "\r\n\r\n{\"a\":1}"));
    CHECK_EQ(svc_posix_open_count(), 0);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    REQUIRE(shared != MAP_FAILED);
    int64_t now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS service apps test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
    chain_spec_t service = {
        .name = "news.example.test",
        .san = "DNS:news.example.test,DNS:music.example.test,DNS:chat.example.test",
        .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature,keyEncipherment",
        .purpose = "serverAuth", .from = now - DAY, .until = now + 90 * DAY, .bits = 2048,
    };
    chain_cert_t ca, leaf;
    REQUIRE(chain_make(&ca, &authority, NULL) && chain_make(&leaf, &service, &ca));
    svc_trust_test_ca(ca.der, ca.size);
    char dir[] = "/tmp/sumios-apps-XXXXXX", cert[64], key[64], issuer[64];
    REQUIRE(mkdtemp(dir));
    snprintf(cert, sizeof cert, "%s/leaf.pem", dir);
    snprintf(key, sizeof key, "%s/leaf.key", dir);
    snprintf(issuer, sizeof issuer, "%s/ca.pem", dir);
    REQUIRE(chain_write(&leaf, cert, key) && chain_write(&ca, issuer, NULL));
    /* The leaf, then its issuer, as one chain file. */
    FILE *chain = fopen(cert, "a"), *from = fopen(issuer, "r");
    REQUIRE(chain && from);
    for (int c; (c = fgetc(from)) != EOF;)
        fputc(c, chain);
    fclose(from);
    fclose(chain);
    start_server(cert, key);
    unlink(cert);
    unlink(key);
    unlink(issuer);
    rmdir(dir);
    static const char *const names[] = {"news.example.test", "music.example.test", "chat.example.test"};
    for (size_t i = 0; i < 3; ++i)
        svc_posix_route(names[i], 443, tls_port);
    svc_posix_route("10.0.0.7", 8080, plain_port);

    /* The page above the open app, lent to the room: the direct
     * services' blocks and chat's request and answer are leases on it. */
    static _Alignas(16) uint8_t page[48 * 1024];
    svc_room_lend(page, sizeof page);
    news();
    CHECK_EQ(svc_room_stats().leases, 0);
    nami();
    CHECK_EQ(svc_room_stats().leases, 0);
    chats();
    CHECK_EQ(svc_room_stats().leases, 0);
    CHECK(svc_room_recall());
    plain();
    printf("connections made %u\n", svc_posix_connections());

    kill(server_pid, SIGTERM);
    waitpid(server_pid, NULL, 0);
    chain_free(&ca);
    chain_free(&leaf);
    if (!test_failures)
        puts("News, Nami and chat on fibers pass");
    TEST_END();
}
