/* The stream player on host fibers: svc/play.c with the release's
 * player/ parsers feeding the native player (playback.c), its decoder
 * and its output, against a local server that streams the repository's
 * own test MP3s (tests/data/mp3, made from the test sound described in
 * tests/test_mp3.c), plain and over TLS with a CA made for each run.
 *
 * The server paces audio by the client's virtual clock, which it reads
 * from shared memory, and the output takes one block of 256 samples per
 * 256/44,100 s of that clock, as the speaker would. So underruns,
 * stalls and retries run on virtual time and still mean what they would
 * on the device. The clock moves in lockstep with the server
 * (lockstep.h), never with the host's own clock, so a slow or busy host
 * takes longer but sees the same run. Nothing leaves 127.0.0.1.
 *
 * The last cases take the arena (arena.c) from under all of it. */
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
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
#include "tls_chain.h"
#include "lockstep.h"
#include "svc_posix.h"
#include "idle.h"
#include "../app.h"
#include "../arena.h"
#include "arena_block.h"
#include "../card/blocks.h"
#include "../card/files.h"
#include "../fiber.h"
#include "../i2s.h"
#include "../playback.h"
#include "../svc/play.h"
#include "../svc/room.h"
#include "../svc/stack.h"
#include "../svc/svc.h"
#include "../svc/system.h"
#include "../svc/tasks.h"
#include "../svc/vpn.h"
#include "../wifi/system.h"
#include "freertos/task.h"
#include "package.h"
#include "audio/mp3.h"
#include "player/resample.h"
#include "player/ring.h"
#include "direct.h"
#include "radio/radio.h"
#include "system/play.h"

enum {
    DAY = 86400,
    STEP = 1,              /* virtual ms per step of the clock */
    RADIO_PAGE = 60288,    /* lent above Radio's own 5,248 bytes */
    NAMI_PAGE = 25184,     /* lent above Nami, as svc/README.md measures it */
    BLOCK_US = S3_FRAMES * 1000000 / PLAYER_RATE,
    MP3_MAX = 32768,
    LOG = 4096,
};

#define REQUIRE(cond)                                                \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("%s:%d: required %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                      \
        }                                                            \
    } while (0)

/* ---- Server ------------------------------------------------------------ */

typedef struct {
    volatile int connections, rate, burst, metaint, drop_after, piece, garbage, same_title;
    volatile size_t pad; /* bytes of comment in the album picture */
    volatile size_t log_size;
    char log[LOG];
    char request[1024];
    size_t mp3_size;
    uint8_t mp3[MP3_MAX];
} shared_t;

static shared_t *shared;
static pid_t server_pid;
static uint16_t tls_port, plain_port;

typedef struct {
    SSL *ssl;
    int fd;
} peer_t;


/* The socket is not ready: wait on the client, which may move the clock
 * meanwhile. Plaintext TLS already holds is read at once. */
static bool wait_io(peer_t *p, short events)
{
    if ((events & POLLIN) && p->ssl && SSL_pending(p->ssl) > 0)
        return true;
    struct pollfd f = {p->fd, events, 0};
    return lockstep_poll(&f, 1, -1) > 0;
}

/* SSL_accept, SSL_read or SSL_write went as far as the socket let it. */
static bool tls_wait(peer_t *p, int result)
{
    int e = SSL_get_error(p->ssl, result);
    if (e == SSL_ERROR_WANT_READ)
        return wait_io(p, POLLIN);
    if (e == SSL_ERROR_WANT_WRITE)
        return wait_io(p, POLLOUT);
    return false;
}

static bool peer_write(peer_t *p, const void *b, size_t n)
{
    const char *s = b;
    while (n) {
        int w = p->ssl ? SSL_write(p->ssl, s, (int)n) : (int)send(p->fd, s, n, 0);
        if (w > 0 && !p->ssl)
            lockstep_wrote(p->fd, (size_t)w);
        if (w <= 0) {
            if (p->ssl ? tls_wait(p, w) : (errno == EAGAIN || errno == EWOULDBLOCK) && wait_io(p, POLLOUT))
                continue;
            return false;
        }
        s += w;
        n -= (size_t)w;
    }
    return true;
}

/* Bytes read, 0 at the end, -1 for an error. With `wait` false, 0 is
 * also nothing there yet. */
static int peer_read(peer_t *p, void *b, size_t n, bool wait)
{
    for (;;) {
        if (p->ssl) {
            int got = SSL_read(p->ssl, b, (int)n);
            if (got > 0)
                return got;
            int e = SSL_get_error(p->ssl, got);
            if (e == SSL_ERROR_ZERO_RETURN)
                return 0;
            if (!wait && (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE))
                return 0;
            if (tls_wait(p, got))
                continue;
            return -1;
        }
        ssize_t got = recv(p->fd, b, n, 0);
        if (got > 0) {
            lockstep_received(p->fd, (size_t)got);
            return (int)got;
        }
        if (!got)
            return 0;
        if (errno != EAGAIN && errno != EWOULDBLOCK)
            return -1;
        if (!wait)
            return 0;
        if (!wait_io(p, POLLIN))
            return -1;
    }
}

static bool read_head(peer_t *p, char *r, size_t size)
{
    size_t n = 0;
    while (n + 1 < size) {
        int got = peer_read(p, r + n, 1, true);
        if (got <= 0)
            return false;
        n += (size_t)got;
        r[n] = 0;
        if (n >= 4 && !memcmp(r + n - 4, "\r\n\r\n", 4))
            return true;
    }
    return false;
}

static void note(const char *line)
{
    size_t n = strlen(line);
    if (shared->log_size + n + 2 < LOG) {
        memcpy(shared->log + shared->log_size, line, n);
        shared->log[shared->log_size + n] = '\n';
        shared->log_size += n + 1;
        shared->log[shared->log_size] = 0;
    }
}

/* Audio, paced by the client's clock: `burst` bytes at once, then
 * `rate` bytes per virtual second. With a metaint, a block of names
 * follows every metaint bytes: an empty block every other time, else a
 * title that counts the blocks. Chunked framing wraps all of it. */
typedef struct {
    peer_t *peer;
    bool chunked;
    size_t at, sent, since, limit;
    unsigned blocks;
    uint32_t start;
} pace_t;

static bool emit(pace_t *s, const void *b, size_t n)
{
    if (!s->chunked)
        return peer_write(s->peer, b, n);
    char size[24]; /* 16 hex digits of a size_t, CR LF and the terminator */
    int w = snprintf(size, sizeof size, "%zx\r\n", n);
    if (w <= 0 || (size_t)w >= sizeof size)
        return false;
    return peer_write(s->peer, size, strlen(size)) && peer_write(s->peer, b, n) &&
           peer_write(s->peer, "\r\n", 2);
}

static bool names(pace_t *s)
{
    char block[1 + 16 * 8] = {0};
    size_t n = 1;
    if (s->blocks++ % 2) {
        int len = snprintf(block + 1, sizeof block - 1, "StreamTitle='Quiet Band - Song %u';StreamUrl='';",
                           shared->same_title ? 1 : s->blocks / 2);
        block[0] = (char)((len + 15) / 16);
        n = 1 + 16 * (size_t)block[0];
    }
    return emit(s, block, n);
}

static void stream_audio(peer_t *p, bool chunked, size_t limit)
{
    pace_t s = {.peer = p, .chunked = chunked, .limit = limit, .start = lockstep_now()};
    uint8_t garbage[777];
    for (size_t i = 0; i < sizeof garbage; ++i)
        garbage[i] = (uint8_t)("<html>not a stream</html>"[i % 25]);
    for (;;) {
        size_t n = (size_t)shared->piece;
        if (limit && limit - s.sent < n)
            n = limit - s.sent;
        if (shared->metaint && shared->metaint - s.since < n)
            n = shared->metaint - s.since;
        const uint8_t *from = shared->garbage ? garbage : shared->mp3 + s.at;
        if (!shared->garbage && shared->mp3_size - s.at < n)
            n = shared->mp3_size - s.at;
        uint64_t owed = s.sent + n, burst = (uint64_t)shared->burst, rate = (uint64_t)shared->rate;
        if (rate && owed > burst + rate * (lockstep_now() - s.start) / 1000) {
            /* The next piece is due at `due`: until then the clock may
             * run. Whatever the client sends meanwhile is read, and its
             * close ends the stream. */
            uint32_t due = s.start + (uint32_t)(((owed - burst) * 1000 + rate - 1) / rate);
            lockstep_paced(due - 1);
            while ((int32_t)(lockstep_now() - due) < 0) {
                char drain[256];
                struct pollfd f = {p->fd, POLLIN, 0};
                if (poll(&f, 1, 0) > 0) {
                    lockstep_busy();
                    int got = peer_read(p, drain, sizeof drain, false);
                    if (got < 0 || (!got && (!p->ssl || SSL_get_shutdown(p->ssl) & SSL_RECEIVED_SHUTDOWN)))
                        return;
                    lockstep_paced(due - 1);
                }
                usleep(50);
            }
            lockstep_busy();
            continue;
        }
        if (n && !emit(&s, from, n))
            return;
        s.sent += n;
        s.since += n;
        s.at = shared->garbage ? 0 : (s.at + n) % shared->mp3_size;
        if (limit && s.sent >= limit)
            break;
        if (shared->metaint && s.since == (size_t)shared->metaint) {
            s.since = 0;
            if (!names(&s))
                return;
        }
    }
    if (chunked)
        peer_write(p, "0\r\n\r\n", 5);
}

/* The album picture: the 31 x 29 JPEG of tests/test_album_jpeg.c, red,
 * green, blue and white quarters. */
static const uint8_t picture[] = {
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

#define GROUP "0a1b2c3d-1111-2222-3333-444455556666"

static void album_answer(peer_t *p, const char *line)
{
    char head[512];
    if (strstr(line, " /ws/2/recording?")) {
        const char *body = "{\"created\":\"x\",\"recordings\":[{\"id\":\"r\",\"releases\":[{\"id\":\"e\","
                           "\"release-group\":{\"id\":\"" GROUP "\",\"type\":\"Album\"}}]}]}";
        snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                 "Content-Length: %zu\r\n\r\n", strlen(body));
        if (peer_write(p, head, strlen(head)))
            peer_write(p, body, strlen(body));
    } else if (strstr(line, " /release-group/" GROUP "/front-250 ")) {
        snprintf(head, sizeof head, "HTTP/1.1 307 Temporary Redirect\r\nLocation: https://ia800.us.archive.org"
                 "/0/items/mbid-" GROUP "/mbid-" GROUP "-1_thumb250.jpg\r\nContent-Length: 0\r\n\r\n");
        peer_write(p, head, strlen(head));
    } else {
        /* A comment after the start marker sets the size. */
        size_t pad = shared->pad;
        snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\n"
                 "Content-Length: %zu\r\n\r\n", sizeof picture + (pad ? pad + 4 : 0));
        bool ok = peer_write(p, head, strlen(head)) && peer_write(p, picture, 2);
        if (ok && pad) {
            uint8_t com[4] = {0xff, 0xfe, (uint8_t)((pad + 2) >> 8), (uint8_t)(pad + 2)};
            static uint8_t zero[65536];
            ok = peer_write(p, com, 4) && peer_write(p, zero, pad);
        }
        if (ok)
            peer_write(p, picture + 2, sizeof picture - 2);
    }
}

static void respond(peer_t *p, int connection)
{
    char *r = shared->request;
    if (!read_head(p, r, sizeof shared->request))
        return;
    char line[256];
    size_t n = strcspn(r, "\r");
    int wrote = snprintf(line, sizeof line, "%.*s%s%s", (int)n, r,
                         strstr(r, "\r\nIcy-MetaData: 1\r\n") ? " +icy" : "",
                         strstr(r, "\r\nUser-Agent: SumiOS/1.1.0 ( https://github.com/Arkazzae/SumiOS )\r\n")
                             ? " +agent"
                             : "");
    REQUIRE(wrote > 0 && (size_t)wrote < sizeof line);
    note(line);
    char head[256];
    if (strstr(r, "\r\nHost: musicbrainz.org\r\n") || strstr(r, "\r\nHost: coverartarchive.org\r\n") ||
        strstr(r, "\r\nHost: ia800.us.archive.org\r\n")) {
        album_answer(p, line);
    } else if (strstr(line, " /icy ") || strstr(line, " /drop ")) {
        snprintf(head, sizeof head, "ICY 200 OK\r\nicy-name: Test Radio\r\nicy-metaint: %d\r\n"
                 "Content-Type: audio/mpeg\r\n\r\n", shared->metaint);
        if (peer_write(p, head, strlen(head)))
            stream_audio(p, false, strstr(line, " /drop ") && connection == 1 ? (size_t)shared->drop_after : 0);
    } else if (strstr(line, " /plain ") || strstr(line, " /garbage ")) {
        const char *h = "HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\n\r\n";
        if (peer_write(p, h, strlen(h)))
            stream_audio(p, false, shared->garbage ? 60000 : 0);
    } else if (strstr(line, " /chunked ")) {
        snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\n"
                 "Transfer-Encoding: chunked\r\nicy-metaint: %d\r\n\r\n", shared->metaint);
        if (peer_write(p, head, strlen(head)))
            stream_audio(p, true, 0);
    } else if (strstr(line, " /old ")) {
        const char *h = "HTTP/1.1 302 Found\r\nLocation: /list.m3u\r\nContent-Length: 0\r\n\r\n";
        peer_write(p, h, strlen(h));
    } else if (strstr(line, " /list.m3u ")) {
        const char *body = "#EXTM3U\r\n#EXTINF:-1,Test Radio\r\nhttp://radio.example.test/icy\r\n";
        snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: audio/x-mpegurl\r\n"
                 "Content-Length: %zu\r\n\r\n%s", strlen(body), body);
        peer_write(p, head, strlen(head));
    } else if (strstr(line, " /silent ")) {
        /* Takes the request and never answers: until the client closes. */
        char byte;
        while (peer_read(p, &byte, 1, true) > 0) {}
    } else if (strstr(line, " /rest/stream.view?")) {
        /* A Subsonic track: one copy of the file, with its length. */
        snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\n"
                 "Content-Length: %zu\r\n\r\n", shared->mp3_size);
        if (peer_write(p, head, strlen(head)))
            peer_write(p, shared->mp3, shared->mp3_size);
    } else {
        const char *h = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n";
        peer_write(p, h, strlen(h));
    }
}

static void handle(SSL_CTX *ctx, int fd, bool tls, int connection)
{
    peer_t p = {NULL, fd};
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    if (tls) {
        p.ssl = SSL_new(ctx);
        SSL_set_fd(p.ssl, fd);
        lockstep_tls(p.ssl, fd, false);
        for (int r; (r = SSL_accept(p.ssl)) != 1;) {
            if (!tls_wait(&p, r)) {
                SSL_free(p.ssl);
                return;
            }
        }
    }
    respond(&p, connection);
    if (p.ssl) {
        SSL_shutdown(p.ssl);
        SSL_free(p.ssl);
    } else {
        shutdown(fd, SHUT_WR);
    }
}

/* One child per connection, so a stream never holds up the next. */
static void serve(int tls, int plain, SSL_CTX *ctx)
{
    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, SIG_IGN);
    for (;;) {
        struct pollfd ready[2] = {{tls, POLLIN, 0}, {plain, POLLIN, 0}};
        if (lockstep_poll(ready, 2, -1) <= 0)
            continue;
        for (int i = 0; i < 2; ++i) {
            if (!(ready[i].revents & POLLIN))
                continue;
            int fd = accept(ready[i].fd, NULL, NULL);
            if (fd < 0)
                continue;
            int connection = __atomic_add_fetch(&shared->connections, 1, __ATOMIC_SEQ_CST);
            lockstep_accepted(fd);
            /* Busy before the worker starts, so the clock waits for it. */
            int worker = lockstep_spawn();
            if (!fork()) {
                lockstep_become(worker);
                handle(ctx, fd, i == 0, connection);
                lockstep_closing(fd);
                close(fd);
                lockstep_exit();
                _exit(0);
            }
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

static void stop_server(void)
{
    if (server_pid > 0) {
        kill(-server_pid, SIGKILL);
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
    REQUIRE(SSL_CTX_use_certificate_chain_file(ctx, cert) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) == 1);
    int tls = listener(&tls_port), plain = listener(&plain_port);
    fflush(stdout);
    int worker = lockstep_spawn();
    server_pid = fork();
    REQUIRE(server_pid >= 0);
    if (!server_pid) {
        setpgid(0, 0);
        lockstep_become(worker);
        serve(tls, plain, ctx);
        _exit(0);
    }
    /* The server and its workers are one group, which goes with the
     * test however it ends. */
    setpgid(server_pid, server_pid);
    atexit(stop_server);
    close(tls);
    close(plain);
    SSL_CTX_free(ctx);
}

static void load(const char *name)
{
    char path[128];
    snprintf(path, sizeof path, "tests/data/mp3/%s.mp3", name);
    FILE *f = fopen(path, "rb");
    REQUIRE(f);
    shared->mp3_size = fread(shared->mp3, 1, sizeof shared->mp3, f);
    REQUIRE(shared->mp3_size > 0 && feof(f));
    fclose(f);
}

/* A server for the next case. */
static void fresh(const char *mp3, int rate, int burst, int metaint, int piece)
{
    load(mp3);
    shared->connections = 0;
    shared->log_size = 0;
    shared->log[0] = 0;
    shared->rate = rate;
    shared->burst = burst;
    shared->metaint = metaint;
    shared->piece = piece;
    shared->drop_after = 0;
    shared->garbage = 0;
    shared->same_title = 0;
    shared->pad = 0;
}

/* ---- Platform hooks ------------------------------------------------------ */

void svc_random(void *out, size_t size)
{
    REQUIRE(RAND_bytes(out, (int)size) == 1);
}

int64_t svc_utc(void)
{
    return time(NULL);
}

static unsigned held;
static uint8_t radio_state = RADIO_ONLINE;
static uint32_t radio_version = 1;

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
    if (f->version == radio_version)
        return false;
    f->version = radio_version;
    f->state = radio_state;
    return true;
}

/* The player's card and app: no files here, and the open app's id. */
static const char *app = "radio";
static unsigned denied;
void s3_app_deny(void) { ++denied; }
const char *s3_app_id(void)
{
    return app;
}
bool s3_stream_open(const char *path, uint32_t *size)
{
    (void)path;
    (void)size;
    return false;
}
bool blocks_lent(void)
{
    return false;
}

void s3_stream_close(void) {}
bool s3_stream_read(uint32_t position, void *data, size_t count)
{
    (void)position;
    (void)data;
    (void)count;
    return false;
}

/* A /music of one file, only for the scan of the refusal case. */
static struct {
    bool there;
    unsigned opened, read;
} music;

os_folder_t *os_folder_open(const char *path)
{
    (void)path;
    ++music.opened;
    music.read = 0;
    return music.there ? (os_folder_t *)&music : NULL;
}
bool os_folder_next(os_folder_t *folder, os_entry_t *entry)
{
    (void)folder;
    if (music.read++)
        return false;
    *entry = (os_entry_t){.name = "a.mp3"};
    return true;
}
void os_folder_close(os_folder_t *folder)
{
    (void)folder;
}
os_error_t os_error(void)
{
    return OS_OK;
}
void s3_files_release(void) {}

/* music_command's output, as direct.c writes it. */
bool put(direct_t *d, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(d->out + d->used, d->limit - d->used + 1, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n > d->limit - d->used)
        return false;
    d->used += (size_t)n;
    return true;
}

/* As direct.c's, it may clip a text in place: music_command does. */
void clip(char *to, size_t cap, const char *src, bool multiline)
{
    (void)multiline;
    size_t n = strnlen(src, cap - 1);
    memmove(to, src, n);
    to[n] = '\0';
}

/* ---- The speaker and the clock ------------------------------------------- */

static uint32_t real_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static struct {
    uint32_t now;
    int64_t played_us; /* virtual time the speaker has asked blocks for */
    uint32_t blocks, samples, hash, underruns, states;
    uint8_t last;
} run;

static void clock_start(void)
{
    run.played_us = (int64_t)run.now * 1000;
}

static void listen_reset(void)
{
    run.blocks = run.samples = run.underruns = run.states = 0;
    run.hash = 2166136261u;
    run.last = s3_play->state;
}

/* One pass of the board's loop: services, the player, then the speaker
 * for the virtual time that passed. */
static void pass(void)
{
    /* The client runs only while the server is quiet, so it never sees
     * half of what the server does: each run is the same. */
    if (!lockstep_quiet()) {
        usleep(20);
        return;
    }
    run.now += STEP;
    lockstep_set_now(run.now);
    svc_tasks_step(run.now);
    s3_play_time((int64_t)run.now * 1000);
    int16_t block[S3_FRAMES];
    for (;;) {
        /* The sound task runs until it has nothing to do before the
         * speaker takes a block, so a pause of the host's own does not
         * look like a slow decoder. */
        for (int i = 0; i < 512 && s3_play_pending() && !s3_play_step(); ++i) {}
        if (run.played_us + BLOCK_US > (int64_t)run.now * 1000)
            break;
        run.played_us += BLOCK_US;
        if (!s3_play_output(block))
            continue;
        ++run.blocks;
        for (unsigned i = 0; i < S3_FRAMES; ++i)
            run.hash = (run.hash ^ (uint16_t)block[i]) * 16777619u;
        run.samples += S3_FRAMES;
    }
    if (s3_play->state != run.last) {
        if (run.last == OS_PLAYING && s3_play->state == OS_STARTING)
            ++run.underruns;
        run.last = s3_play->state;
        ++run.states;
    }
}

/* Virtual ms, or until the condition holds. */
static bool play_for(uint32_t ms, bool (*until)(void))
{
    uint32_t end = run.now + ms, real = real_ms();
    while ((int32_t)(end - run.now) > 0) {
        pass();
        if (until && until())
            return true;
        if (real_ms() - real >= 300000) /* a hang, not a slow host */
            lockstep_report();
        REQUIRE(real_ms() - real < 300000);
    }
    return !until;
}

static bool playing(void)
{
    return s3_play->state == OS_PLAYING;
}

static bool broken(void)
{
    return s3_play->state == OS_BROKEN;
}

static bool settled(void)
{
    return !svc_play_stats().running && !svc_room_stats().leases;
}

/* The decoded samples of the stream as the server sends it, decoded in
 * one piece with the release's rule for streams that start with an Info
 * frame. The player must give exactly these, whatever its pieces were. */
static uint32_t reference(uint32_t samples)
{
    static uint8_t all[MP3_MAX * 40];
    static int16_t pcm[MP3_MAX_SAMPLES];
    static mp3_t m;
    size_t size = 0;
    while (size + shared->mp3_size <= sizeof all) {
        memcpy(all + size, shared->mp3, shared->mp3_size);
        size += shared->mp3_size;
    }
    mp3_init(&m);
    bool decoded = false;
    uint32_t done = 0, h = 2166136261u;
    for (size_t at = 0; done < samples && at < size;) {
        size_t used;
        int n = mp3_decode(&m, all + at, size - at, false, pcm, &used);
        REQUIRE(used);
        at += used;
        for (int i = 0; i < n && done < samples; ++i, ++done)
            h = (h ^ (uint16_t)pcm[i]) * 16777619u;
        if (n > 0)
            decoded = true;
        else if (decoded && m.info.frames)
            mp3_init(&m);
    }
    REQUIRE(done == samples);
    return h;
}

static uint8_t lent_page[65536] __attribute__((aligned(16)));

static void lend(size_t size)
{
    svc_room_lend(lent_page, size);
}

/* Stop, wait for the fiber to leave, then take the page back. */
static void finish(void)
{
    os_stop();
    CHECK(!s3_play_open());
    CHECK(play_for(3000, settled));
    CHECK(svc_room_recall());
    CHECK_EQ(svc_posix_open_count(), 0);
    CHECK_EQ(held, 0);
    CHECK_EQ(svc_room_stats().used, 0);
}

static bool play_one(const char *address, const char *line)
{
    os_track_t t = {.source = address, .title = "Test Radio", .line = line, .colour = 0x2513};
    listen_reset();
    return os_play(&t, 1, 0);
}

/* ---- Cases ------------------------------------------------------------------ */

/* ICY at 128 kbit/s with names every 1,000 bytes, written in pieces of
 * 777 so that blocks of names split across reads. The output is the
 * stream's own samples, the title is parsed, and the 32 KiB ring of the
 * release fits above Radio. */
static void icy(void)
{
    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/icy", "Live"));
    CHECK(play_for(4000, playing));
    CHECK(play_for(6000, NULL));
    CHECK_EQ(s3_play->state, OS_PLAYING);
    CHECK(s3_play->live);
    CHECK(!strncmp(s3_play->says, "Quiet Band - Song ", 18));
    os_playing_t view;
    CHECK(os_playing(&view) && view.live && !strcmp(view.says, s3_play->says) && !view.length);
    CHECK_EQ(run.underruns, 0);
    CHECK(run.samples > 5 * PLAYER_RATE);
    CHECK_EQ(run.hash, reference(run.samples));
    svc_play_stats_t s = svc_play_stats();
    /* 32 KiB would fit, but 16 KiB leaves room for the album picture. */
    CHECK_EQ(s.ring, PLAYER_RING / 2);
    CHECK(s.block > PLAYER_RING / 2 && s.block < PLAYER_RING / 2 + 4096);
    CHECK_EQ(held, 1);
    CHECK_EQ(svc_room_stats().used, 0); /* a plain stream holds no TLS connection */
    CHECK(strstr(shared->log, "GET /icy HTTP/1.1 +icy\n"));
    printf("icy: %u samples checked, ring %u in a lease of %u, title \"%s\"\n", run.samples, s.ring,
           s.block, s3_play->says);
    finish();
}

static bool title_heard(void)
{
    return playing() && s3_play->says[0];
}

static struct {
    os_playing_t view;
    uint16_t pixels[OS_ALBUM_SIZE * OS_ALBUM_SIZE];
    bool ready;
} album;

static bool album_ready(void)
{
    album.ready = os_play_album(&album.view, album.pixels);
    return album.ready;
}

static bool album_idle(void)
{
    os_play_album(&album.view, NULL);
    return svc_task(1)->state == S3_FIBER_DONE || svc_task(1)->state == S3_FIBER_IDLE;
}

/* The album picture for a station's title, as the release fetches it:
 * one search, one redirect to archive.org and the picture, beside the
 * stream, which does not run dry meanwhile. The pixels stay with the
 * stream and go when the app lets them go. A picture too large for what
 * is left of the page is a miss, and the stream plays on. */
static void album_art(void)
{
    fresh("cbr128", 16000, 48000, 1000, 1000);
    shared->same_title = 1;
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/icy", NULL));
    CHECK(play_for(4000, title_heard));
    CHECK(os_playing(&album.view) && !strcmp(album.view.says, "Quiet Band - Song 1"));
    svc_room_stats_t before = svc_room_stats();
    CHECK(play_for(8000, album_ready));
    CHECK(play_for(500, album_idle));
    static const uint16_t corners[4] = {0xf800, 0x07e0, 0x001f, 0xffff};
    enum { side = OS_ALBUM_SIZE };
    CHECK_EQ(album.pixels[0], corners[0]);
    CHECK_EQ(album.pixels[side - 1], corners[1]);
    CHECK_EQ(album.pixels[side * (side - 1)], corners[2]);
    CHECK_EQ(album.pixels[side * side - 1], corners[3]);
    CHECK(strstr(shared->log, "GET /ws/2/recording?query=artist%3A%22Quiet%20Band%22%20AND%20recording%3A%22Song%201%22"));
    CHECK(strstr(shared->log, "GET /release-group/" GROUP "/front-250 HTTP/1.1 +agent\n"));
    CHECK(strstr(shared->log, "-1_thumb250.jpg HTTP/1.1 +agent\n"));
    svc_room_stats_t after = svc_room_stats();
    CHECK_EQ(after.leases, before.leases + 1); /* the pixels, held for the stream */
    CHECK_EQ(after.used, 0);
    CHECK(playing() && !run.underruns);
    size_t left = before.lent - before.borrowed;
    /* Asked again: no new request. */
    size_t log = shared->log_size;
    CHECK(os_play_album(&album.view, NULL));
    CHECK(play_for(300, NULL) && shared->log_size == log);
    /* The app lets go. */
    os_play_album(NULL, NULL);
    CHECK_EQ(svc_room_stats().leases, before.leases);
    CHECK_EQ(svc_play_held(), NULL);
    finish();

    /* A picture of 30 KB, more than is left beside the stream: a miss,
     * and the stream plays on. */
    fresh("cbr128", 16000, 48000, 1000, 1000);
    shared->same_title = 1;
    shared->pad = 30000;
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/icy", NULL));
    CHECK(play_for(4000, title_heard));
    CHECK(os_playing(&album.view));
    album.ready = false;
    /* As in the release, the next search starts 15 s after the last. */
    CHECK(!play_for(20000, album_ready));
    CHECK(play_for(500, album_idle));
    CHECK(strstr(shared->log, "_thumb250.jpg HTTP/1.1 +agent\n"));
    CHECK_EQ(svc_room_stats().leases, 1);
    CHECK(playing() && !run.underruns);
    finish();
    printf("album: picture beside a %u-byte stream lease, %zu bytes free before it started\n",
           (unsigned)(before.borrowed), left);
}

/* A plain stream without names, close-delimited, and a chunked one with
 * names inside odd chunks. */
static void plain_and_chunked(void)
{
    fresh("cbr128", 16000, 48000, 0, 1000);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/plain", NULL));
    CHECK(play_for(4000, playing));
    CHECK(play_for(3000, NULL));
    CHECK(playing() && !s3_play->says[0] && !run.underruns);
    CHECK_EQ(run.hash, reference(run.samples));
    finish();

    fresh("cbr128", 16000, 48000, 333, 500);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/chunked", NULL));
    CHECK(play_for(4000, playing));
    CHECK(play_for(3000, NULL));
    CHECK(playing());
    CHECK(!strncmp(s3_play->says, "Quiet Band - Song ", 18));
    CHECK_EQ(run.underruns, 0);
    CHECK_EQ(run.hash, reference(run.samples));
    finish();
}

/* A redirect to a relative path that names a list, whose first entry is
 * the stream. */
static void moved(void)
{
    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/old", NULL));
    CHECK(play_for(5000, playing));
    CHECK(!strcmp(shared->log, "GET /old HTTP/1.1 +icy\nGET /list.m3u HTTP/1.1 +icy\nGET /icy HTTP/1.1 +icy\n"));
    CHECK(play_for(2000, NULL) && playing());
    finish();

    /* 404 is refused at once. */
    fresh("cbr128", 0, 0, 0, 1000);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/missing", NULL));
    CHECK(play_for(3000, broken));
    CHECK_EQ(s3_play->why, OS_PLAY_REFUSED);
    finish();
}

static bool waiting(void)
{
    return s3_play->state == OS_WAITING;
}

static bool again(void)
{
    return shared->connections == 2 && playing();
}

/* The server drops the stream after 40,000 bytes. The player plays out
 * what it has, waits as the release does, connects again and plays. */
static void drop(void)
{
    fresh("cbr128", 16000, 48000, 1000, 777);
    shared->drop_after = 40000;
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/drop", NULL));
    CHECK(play_for(4000, playing));
    uint32_t start = run.now;
    CHECK(play_for(12000, waiting));
    CHECK(!s3_play_open());
    CHECK(play_for(12000, again));
    CHECK(s3_play_open());
    CHECK_EQ(shared->connections, 2);
    uint32_t back = run.now - start;
    CHECK(play_for(2000, NULL) && playing());
    printf("drop: played out, connected again and playing %u virtual ms after the first start\n", back);
    finish();
}

/* Paused past PLAYER_HOLD_US the stream is closed and the decoder's
 * memory let go; this test is built with S3_IDLE_TEST, so it holds 0xA5
 * when the next connection starts. Then stops while it is still opening. */
static void long_pause(void)
{
    fresh("cbr128", 16000, 48000, 0, 1000);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/plain", NULL));
    CHECK(play_for(4000, playing));
    s3_play_pause(true);
    CHECK(play_for(5000, NULL));
    CHECK(s3_play_open());
    CHECK(play_for(8000, NULL));
    CHECK(!s3_play_open());
    CHECK_EQ(s3_play->state, OS_PAUSED);
    s3_play_pause(false);
    listen_reset();
    CHECK(play_for(6000, playing));
    CHECK(play_for(2000, NULL));
    CHECK(run.samples > PLAYER_RATE);
    CHECK_EQ(run.hash, reference(run.samples));
    CHECK_EQ(shared->connections, 2);
    finish();

    for (unsigned ms = 0; ms < 40; ms = ms * 2 + 1) {
        fresh("cbr128", 16000, 48000, 0, 1000);
        lend(RADIO_PAGE);
        CHECK(play_one("http://radio.example.test/plain", NULL));
        CHECK(s3_play_open());
        CHECK(!ms || !play_for(ms, broken));
        finish();
    }
}

/* A server slower than the stream: the output runs dry, the player
 * gathers again, says so and goes on. */
static void slow(void)
{
    fresh("cbr128", 13000, 16000, 0, 512);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/plain", NULL));
    CHECK(play_for(6000, playing));
    CHECK(play_for(15000, NULL));
    CHECK(run.underruns >= 1);
    CHECK(s3_play->state == OS_PLAYING || s3_play->state == OS_STARTING);
    CHECK_EQ(shared->connections, 1);
    printf("slow: %u underruns at 104 kbit/s for a 128 kbit/s stream, still on one connection\n",
           run.underruns);
    finish();
}

/* Text instead of MP3: not MP3, once 32 KiB of it came without a frame. */
static void garbage(void)
{
    fresh("cbr128", 0, 0, 0, 777);
    shared->garbage = 1;
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/garbage", NULL));
    CHECK(play_for(5000, broken));
    CHECK_EQ(s3_play->why, OS_PLAY_NOT_MP3);
    finish();
}

/* HTTPS through the room's TLS connection, which the stream holds while
 * it plays. */
static void secure(void)
{
    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("https://radio.example.test/icy", NULL));
    CHECK(play_for(6000, playing));
    CHECK(play_for(3000, NULL));
    CHECK(playing() && !run.underruns);
    CHECK(!strncmp(s3_play->says, "Quiet Band - Song ", 18));
    CHECK_EQ(run.hash, reference(run.samples));
    CHECK_EQ(svc_room_stats().used, 1);
    finish();
}

/* A stop in the middle, and the page recalled in the middle (the app
 * closes): the fiber leaves within the recall's steps, the player says
 * there is no memory, and nothing is left open or lent. */
static void stop_and_recall(void)
{
    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/icy", NULL));
    CHECK(play_for(4000, playing));
    os_stop();
    CHECK_EQ(s3_play->state, OS_SILENT);
    CHECK(play_for(2000, settled));
    CHECK(svc_room_recall());
    CHECK_EQ(svc_posix_open_count(), 0);

    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("https://radio.example.test/icy", NULL));
    CHECK(play_for(6000, playing));
    CHECK(svc_room_recall());
    CHECK(!svc_room_stats().leases && !svc_room_stats().lent);
    CHECK(play_for(200, broken));
    CHECK_EQ(s3_play->why, OS_PLAY_NO_MEMORY);
    CHECK(!svc_play_stats().running);
    CHECK_EQ(svc_room_stats().used, 0);
    CHECK(play_for(200, NULL));
    CHECK_EQ(svc_posix_open_count(), 0);
    CHECK_EQ(held, 0);
    os_stop();

    /* With nothing lent, there is no memory to play from. */
    CHECK(play_one("http://radio.example.test/icy", NULL));
    CHECK(play_for(1000, broken));
    CHECK_EQ(s3_play->why, OS_PLAY_NO_MEMORY);
    os_stop();
    CHECK(play_for(500, settled));
}

/* The smallest ring, 8 KiB, where Nami's page leaves no more: at 128 and
 * at 320 kbit/s, with the server's start-up burst and then exactly the
 * stream's rate in pieces, the output never runs dry. The player's own
 * input (16 KiB for a compact list) holds the rest. */
static void small_ring(const char *mp3, int rate)
{
    fresh(mp3, rate, rate * 2, 0, 1460);
    lend(NAMI_PAGE - SVC_TASK_STACK); /* Nami's job holds the static stack */
    listen_reset();
    os_track_t t = {.source = "http://radio.example.test/plain", .title = "Small"};
    CHECK(os_play_compact(&t, 1, 0));
    CHECK(play_for(4000, playing));
    CHECK(play_for(12000, NULL));
    svc_play_stats_t s = svc_play_stats();
    CHECK_EQ(s.ring, 8192);
    CHECK(playing());
    CHECK_EQ(run.underruns, 0);
    CHECK_EQ(run.hash, reference(run.samples));
    printf("8 KiB ring at %d kbit/s: %u s played, %u underruns, lease %u\n", rate * 8 / 1000,
           run.samples / PLAYER_RATE, run.underruns, s.block);
    finish();
}

/* Nami's paired browser plays a Subsonic album through music_command:
 * the list belongs to "nami", tracks stream over HTTPS with the compact
 * ring, one ends and the next starts, and state, pause, resume, next and
 * stop act on it. Another app's list is not Nami's. */
static void nami(void)
{
    fresh("cbr128", 0, 0, 0, 4096);
    lend(NAMI_PAGE - SVC_TASK_STACK);
    app = "home";
    os_track_t list[2] = {
        {.source = "https://music.example.test/rest/stream.view?u=a&id=tr-1", .title = "Dawn",
         .line = "Quiet Band", .colour = 0x2513},
        {.source = "https://music.example.test/rest/stream.view?u=a&id=tr-2", .title = "Noon",
         .line = "Quiet Band", .colour = 0x2513},
    };
    char out[256];
    direct_t d = {.app = "nami", .out = out, .limit = sizeof out - 1};
    listen_reset();
    CHECK_EQ(music_command("play", list, 2, 0, &d), 0);
    CHECK(!strcmp(s3_play->owner, "nami") && !strcmp(s3_play->title, "Dawn"));
    CHECK(play_for(6000, playing));
    CHECK(svc_play_stats().ring <= PLAYER_RING_SMALL);
    d.used = 0;
    CHECK_EQ(music_command("state", NULL, 0, 0, &d), 0);
    CHECK(!strncmp(out, "2\t0\t", 4) && strstr(out, "\tDawn"));
    /* A track is half a second. As in the release, an address that ends
     * counts as a lost stream: the same track is asked for again. */
    CHECK(play_for(6000, NULL));
    CHECK_EQ(s3_play->track, 0);
    CHECK(shared->connections >= 2 && !strstr(shared->log, "id=tr-2 HTTP/1.1"));
    CHECK_EQ(music_command("next", NULL, 0, 0, &d), 0);
    CHECK_EQ(s3_play->track, 1);
    CHECK(play_for(6000, playing));
    CHECK(strstr(shared->log, "id=tr-2 HTTP/1.1"));
    CHECK_EQ(music_command("pause", NULL, 0, 0, &d), 0);
    CHECK_EQ(s3_play->state, OS_PAUSED);
    CHECK_EQ(music_command("resume", NULL, 0, 0, &d), 0);
    CHECK(s3_play->state != OS_PAUSED);
    CHECK_EQ(music_command("prev", NULL, 0, 0, &d), 0);
    CHECK_EQ(s3_play->track, 0);
    play_facts_t facts = {0};
    CHECK(play_facts(&facts) && !play_facts(&facts) && !strcmp(facts.owner, "nami"));
    CHECK_EQ(music_command("stop", NULL, 0, 0, &d), 0);
    CHECK_EQ(s3_play->state, OS_SILENT);
    CHECK(play_for(3000, settled));
    CHECK(svc_room_recall());
    /* Radio's list is not Nami's to control. */
    app = "radio";
    fresh("cbr128", 16000, 48000, 0, 1000);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/plain", NULL));
    CHECK_EQ(music_command("stop", NULL, 0, 0, &d), OS_CHANGED);
    d.used = 0;
    out[0] = 0;
    CHECK_EQ(music_command("state", NULL, 0, 0, &d), 0);
    CHECK(!out[0]);
    finish();
}

static bool no_tasks(void)
{
    return !svc_tasks_step(run.now) && !svc_room_stats().leases;
}

/* s3_play_refuse, as a take of the arena uses it (arena.c): while set no
 * list and no scan starts and nothing paused or finished goes on, what
 * plays is left as it is, and after the stop the stream's fiber lets
 * everything go by the pool's own steps. */
static void refusal(void)
{
    static const os_track_t other = {.source = "http://radio.example.test/plain", .title = "Other"};

    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/icy", "Live"));
    CHECK(play_for(4000, playing));
    s3_play_refuse(true);
    music.there = true;
    CHECK(!os_play(&other, 1, 0));
    CHECK(!os_play_compact(&other, 1, 0));
    CHECK_EQ(denied, 2); /* The open app may say why, the browser hears it itself. */
    CHECK(!s3_play_list(&other, 1, 0, true, "nami") && denied == 2);
    s3_play_scan();
    CHECK(!s3_play_scanning());
    CHECK_EQ(music.opened, 0);
    os_step(1);
    CHECK(s3_play_open() && playing());
    CHECK(!strcmp(s3_play->title, "Test Radio") && !strcmp(s3_play->owner, "radio"));
    CHECK(play_for(3000, NULL));
    CHECK(playing() && !run.underruns);
    CHECK_EQ(run.hash, reference(run.samples));
    CHECK_EQ(shared->connections, 1);

    s3_play_stop();
    CHECK(!s3_play_open() && !s3_play_pending());
    CHECK(play_for(3000, no_tasks));
    CHECK(svc_room_recall());
    svc_room_stats_t room = svc_room_stats();
    CHECK_EQ(room.used, 0);
    CHECK_EQ(room.waiting, 0);
    CHECK_EQ(room.leases, 0);
    CHECK_EQ(room.lent, 0);
    CHECK_EQ(svc_posix_open_count(), 0);
    CHECK_EQ(held, 0);
    /* The page is the arena's now: any use of it stops the test. */
    s3_idle(lent_page, sizeof lent_page);
    CHECK(!play_one("http://radio.example.test/icy", NULL));
    s3_play_pause(false);
    s3_play_move(1);
    s3_play_seek(3);
    CHECK(play_for(3000, NULL));
    CHECK(!s3_play_open() && !s3_play_pending() && !s3_play->count);
    CHECK_EQ(shared->connections, 1);
    s3_busy(lent_page, sizeof lent_page);

    /* Refusal lifted: the same music again, sample for sample. */
    s3_play_refuse(false);
    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/icy", "Live"));
    CHECK(play_for(4000, playing));
    CHECK(play_for(3000, NULL));
    CHECK(playing() && !run.underruns);
    CHECK(run.samples > 2 * PLAYER_RATE);
    CHECK_EQ(run.hash, reference(run.samples));

    /* What plays can still be paused. Paused, its connection still open, it
     * does not go on. */
    s3_play_refuse(true);
    s3_play_pause(true);
    CHECK_EQ(s3_play->state, OS_PAUSED);
    s3_play_pause(false);
    os_pause(false);
    CHECK_EQ(s3_play->state, OS_PAUSED);
    s3_play_refuse(false);
    s3_play_pause(false);
    CHECK(play_for(4000, playing));
    finish();

    /* A list that broke does not start again, and takes no other track. */
    fresh("cbr128", 0, 0, 0, 1000);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/missing", NULL));
    CHECK(play_for(3000, broken));
    s3_play_refuse(true);
    s3_play_pause(false);
    s3_play_move(1);
    CHECK(play_for(2000, NULL));
    CHECK(broken() && !s3_play_open() && !s3_play_pending());
    CHECK_EQ(shared->connections, 1);
    s3_play_refuse(false);
    s3_play_pause(false);
    CHECK(play_for(3000, broken));
    CHECK_EQ(shared->connections, 2);
    finish();

    /* A lost stream that waits to connect again: the stop ends that. */
    fresh("cbr128", 16000, 48000, 1000, 777);
    shared->drop_after = 40000;
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/drop", NULL));
    CHECK(play_for(15000, waiting));
    s3_play_refuse(true);
    s3_play_stop();
    CHECK(play_for(10000, NULL));
    CHECK(!s3_play_open() && !s3_play_pending());
    CHECK_EQ(shared->connections, 1);
    s3_play_refuse(false);
    finish();

    /* A scan that was reading the card when the refusal came makes no list. */
    music.there = true;
    s3_play_scan();
    CHECK(s3_play_scanning());
    s3_play_refuse(true);
    for (int i = 0; i < 4; ++i)
        s3_play_step();
    CHECK(!s3_play_scanning() && !s3_play->count && !s3_play_open());
    s3_play_refuse(false);
    s3_play_scan();
    for (int i = 0; i < 4; ++i)
        s3_play_step();
    CHECK(!s3_play_scanning() && s3_play->count == 1);
    CHECK_EQ(s3_play->state, OS_PAUSED); /* a file, never started: no sound */
    s3_play_stop();
    music.there = false;
}

/* ---- The arena ------------------------------------------------------------- */

/* The player, the stream, its task, the room and the pool's hold are the
 * real ones. There is no tunnel, the page does what app_host.c does, and
 * Wi-Fi and the heap have nothing to let go. */
void svc_vpn_pause(void) {}

void svc_vpn_resume(void)
{
    svc_tasks_hold(false, NULL);
}

uint8_t *s3_app_buffer(unsigned size)
{
    REQUIRE(size <= sizeof lent_page);
    return svc_room_recall() ? lent_page : NULL;
}

/* The transport is the host's sockets (svc_posix.c), not svc/stack.c: a
 * socket closes with its connection, so there is nothing to drop, and one
 * still open counts as a busy handle. */
void svc_stack_drop(void) {}

unsigned svc_stack_busy(void)
{
    return svc_posix_open_count();
}

unsigned svc_heap_used(void)
{
    return 0;
}

bool s3_wifi_close(unsigned who)
{
    (void)who;
    return true;
}

void s3_wifi_open(unsigned who)
{
    (void)who;
}

static void nothing(void *arg)
{
    (void)arg;
    vTaskDelete(NULL);
}

/* The bytes of ram_arena from `from` to before `to` are all `value`. */
static bool all(size_t from, size_t to, uint8_t value)
{
    while (from < to)
        if (ram_arena[from++] != value)
            return false;
    return true;
}

/* A take, one call a turn until it answers, a while with the arena taken,
 * and the give. */
static void take_and_give(void)
{
    memset(ram_arena, 0x5a, sizeof ram_arena);
    uint32_t since = run.now;
    s3_arena_t got;
    while ((got = s3_arena_take(run.now, 64)) == S3_ARENA_WAIT && run.now - since < 2 * S3_ARENA_WAIT_MS)
        pass();
    CHECK_EQ(got, S3_ARENA_READY);
    CHECK(run.now - since < S3_ARENA_WAIT_MS);

    CHECK(!s3_play_open() && !s3_play_pending() && !s3_play->count);
    svc_room_stats_t room = svc_room_stats();
    CHECK_EQ(room.used, 0);
    CHECK_EQ(room.waiting, 0);
    CHECK_EQ(room.leases, 0);
    CHECK_EQ(room.lent, 0);
    CHECK_EQ(svc_tasks_step(run.now), 0);
    CHECK_EQ(svc_posix_open_count(), 0);
    CHECK_EQ(held, 0);
    CHECK(all(0, ARENA_BYTES, 0));
    CHECK(all(ARENA_BYTES, sizeof ram_arena, 0x5a));

    /* Its owners' memory is the arena's now: a write to the page stops the
     * test here or at the check below, and the player's decoder and the
     * room's connection are poisoned by their own files. */
    s3_idle(lent_page, sizeof lent_page);
    unsigned connections = svc_posix_connections();
    int served = shared->connections;
    CHECK(!play_one("http://radio.example.test/icy", NULL));
    CHECK(!os_play_compact(&(os_track_t){.source = "/music/a.mp3", .title = "A"}, 1, 0));
    os_playing_t playing_now = {0};
    CHECK(!os_playing(&playing_now) && !os_play_album(&playing_now, album.pixels));
    s3_play_pause(false);
    s3_play_move(1);
    CHECK(xTaskCreatePinnedToCore(nothing, "no", SVC_TASK_ASK, NULL, 1, NULL, 0) == pdFAIL);
    CHECK(play_for(3000, NULL));
    CHECK_EQ(svc_posix_connections(), connections);
    CHECK_EQ(shared->connections, served);
    CHECK(all(0, ARENA_BYTES, 0));
    s3_busy(lent_page, sizeof lent_page);
    s3_arena_give();
    size_t size;
    CHECK(!s3_arena(&size) && !s3_arena_state());
}

/* The same stream again, sample for sample. */
static void plays_again(void)
{
    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/icy", "Live"));
    CHECK(play_for(4000, playing));
    CHECK(play_for(3000, NULL));
    CHECK(playing() && !run.underruns);
    CHECK(run.samples > 2 * PLAYER_RATE);
    CHECK_EQ(run.hash, reference(run.samples));
    finish();
}

static bool connecting(void)
{
    return svc_room_stats().used == 1;
}

static void arena(void)
{
    /* While a stream plays. */
    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("http://radio.example.test/icy", "Live"));
    CHECK(play_for(4000, playing));
    CHECK(play_for(2000, NULL) && playing());
    CHECK_EQ(run.hash, reference(run.samples));
    take_and_give();
    plays_again();

    /* While it is still connecting, over TLS, with the room's connection. */
    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("https://radio.example.test/icy", NULL));
    CHECK(play_for(3000, connecting));
    CHECK(s3_play->state == OS_STARTING);
    take_and_give();
    plays_again();

    /* While the server does not answer. */
    fresh("cbr128", 16000, 48000, 1000, 777);
    lend(RADIO_PAGE);
    CHECK(play_one("https://radio.example.test/silent", NULL));
    CHECK(play_for(2000, NULL));
    CHECK(s3_play->state == OS_STARTING && connecting() && svc_posix_open_count() == 1);
    CHECK(strstr(shared->log, "GET /silent "));
    take_and_give();
    plays_again();
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    lockstep_init();
    REQUIRE(shared != MAP_FAILED);
    int64_t now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS stream test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
    chain_spec_t service = {
        .name = "radio.example.test", .san = "DNS:radio.example.test,DNS:music.example.test,DNS:musicbrainz.org,"
               "DNS:coverartarchive.org,DNS:ia800.us.archive.org",
        .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature,keyEncipherment",
        .purpose = "serverAuth", .from = now - DAY, .until = now + 90 * DAY, .bits = 2048,
    };
    chain_cert_t ca, leaf;
    REQUIRE(chain_make(&ca, &authority, NULL) && chain_make(&leaf, &service, &ca));
    svc_trust_test_ca(ca.der, ca.size);
    char dir[] = "/tmp/sumios-play-XXXXXX", cert[64], key[64], issuer[64];
    REQUIRE(mkdtemp(dir));
    snprintf(cert, sizeof cert, "%s/leaf.pem", dir);
    snprintf(key, sizeof key, "%s/leaf.key", dir);
    snprintf(issuer, sizeof issuer, "%s/ca.pem", dir);
    REQUIRE(chain_write(&leaf, cert, key) && chain_write(&ca, issuer, NULL));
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
    svc_posix_route("radio.example.test", 80, plain_port);
    svc_posix_route("radio.example.test", 443, tls_port);
    svc_posix_route("music.example.test", 443, tls_port);
    svc_posix_route("musicbrainz.org", 443, tls_port);
    svc_posix_route("coverartarchive.org", 443, tls_port);
    svc_posix_route("ia800.us.archive.org", 443, tls_port);

    svc_play_start();
    clock_start();
    icy();
    album_art();
    plain_and_chunked();
    moved();
    drop();
    long_pause();
    slow();
    garbage();
    secure();
    stop_and_recall();
    small_ring("cbr128", 16000);
    small_ring("s320", 40000);
    nami();
    refusal();
    arena();

    stop_server();
    chain_free(&ca);
    chain_free(&leaf);
    if (!test_failures)
        puts("Stream player on fibers passes");
    TEST_END();
}
