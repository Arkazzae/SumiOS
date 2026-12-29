/* The SSH service on the native layer, on host fibers: the release
 * direct.c runs svc/ssh.c, which runs the client over the room's
 * connection and a lease, against the scripted server on 127.0.0.1. The
 * release's checks, results and answer, the waits, a cancel and the room. */
#include <netinet/in.h>
#include <openssl/rand.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#undef IP_MTU
#include "test.h"
#include "svc_posix.h"
#include "ssh_server.h"
#include "../fiber.h"
#include "../svc/glue.h"
#include "../svc/room.h"
#include "../svc/settings.h"
#include "../svc/svc.h"
#include "../ssh/ed25519.h"
#include "../ssh/key.h"
#include "../ssh/ssh.h"
#include "direct.h"
#include "sumios/system.h"

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: required %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

enum { OUT = 20480, DEAD_PORT = 2222 };

/* ---- Platform hooks ------------------------------------------------------ */

static bool stop_requested;

bool interrupted(void)
{
    return stop_requested;
}

int network_ready(void)
{
    return 0;
}

void svc_random(void *out, size_t size)
{
    REQUIRE(RAND_bytes(out, (int)size) == 1);
}

int64_t svc_utc(void)
{
    return time(NULL);
}

bool os_time(os_time_t *t)
{
    *t = (os_time_t){.year = 2026, .month = 12, .day = 21, .hour = 10};
    return true;
}

static char ini[512];

int profile_load(const char *file, char *out, size_t cap)
{
    if (strcmp(file, "ssh.ini") || strlen(ini) >= cap)
        return -1;
    strcpy(out, ini);
    return (int)strlen(ini);
}

bool profile_store(const char *id, const char *contents)
{
    (void)id;
    (void)contents;
    return false;
}

int music_command(const char *action, const os_track_t *tracks, int count, int first, direct_t *d)
{
    (void)action;
    (void)tracks;
    (void)count;
    (void)first;
    (void)d;
    return OS_CHANGED;
}

/* The key files, one of them, as accounts.c gives it. */
static uint8_t key[SSH_KEY];
static unsigned key_slot, loads;

bool accounts_ssh_load(unsigned slot, const uint8_t public[32], uint8_t out[SSH_KEY])
{
    ++loads;
    if (slot != key_slot || memcmp(public, key + 32, 32))
        return false;
    memcpy(out, key, SSH_KEY);
    return true;
}

/* ---- Fibers ------------------------------------------------------------------ */

static uint32_t real_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static uint32_t virtual_ms, cancel_after;

/* Virtual time runs scale times faster than real time. */
static void drive(s3_fiber_t *f, unsigned scale)
{
    uint32_t start = real_ms(), base = virtual_ms;
    for (;;) {
        virtual_ms = base + (real_ms() - start) * scale;
        s3_fiber_state_t s = s3_fiber_step(f, virtual_ms);
        if (s != S3_FIBER_PARKED && s != S3_FIBER_READY)
            return;
        REQUIRE(real_ms() - start < 30000);
        if (cancel_after && real_ms() - start >= cancel_after) {
            cancel_after = 0;
            stop_requested = true;
            s3_fiber_cancel(f);
        }
        if (s3_fiber_due(f, virtual_ms))
            usleep(500);
    }
}

static uint8_t stack[16384] __attribute__((aligned(16)));
static s3_fiber_t fiber;
static char out[OUT + 1];
static direct_t job;
static char input[1024];
static int listener;
static uint16_t port;

static int run_direct(void *arg)
{
    (void)arg;
    return direct_run(&job);
}

/* As the job layer starts one: input copied, a fresh answer of limit. */
static int request(server_t *srv, const char *action, const char *text, size_t limit, unsigned scale)
{
    /* The release input: the profile's index, then the command. */
    int n = snprintf(input, sizeof input, "0\n%s", text);
    REQUIRE(n > 0 && (size_t)n < sizeof input && limit <= OUT);
    unsigned connections = svc_posix_connections();
    memset(out, 0, sizeof out);
    job = (direct_t){.app = "ssh", .action = action, .input = input, .out = out, .limit = limit};
    if (srv)
        server_accept(srv, listener);
    REQUIRE(s3_fiber_start(&fiber, stack, sizeof stack, run_direct, NULL));
    drive(&fiber, scale);
    stop_requested = false;
    if (srv) {
        /* A server the client never reached: wake its accept. */
        if (svc_posix_connections() == connections) {
            int wake = socket(AF_INET, SOCK_STREAM, 0);
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port)};
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            REQUIRE(wake >= 0 && !connect(wake, (struct sockaddr *)&a, sizeof a));
            close(wake);
        }
        server_wait();
    }
    svc_room_stats_t room = svc_room_stats();
    CHECK(!room.leases && !room.used);
    CHECK_EQ(svc_posix_open_count(), 0);
    return fiber.result;
}

static void profile(const char *pin, const char *password, unsigned to)
{
    int n = snprintf(ini, sizeof ini,
                     "[profile]\nname=Lab\nhost=ssh.example.test\nport=%u\nuser=tester\npassword=%s\npin=%s\n",
                     to, password, pin);
    REQUIRE(n > 0 && (size_t)n < sizeof ini);
}

static void with_key(unsigned slot, const uint8_t public[32])
{
    char tail[SSH_KEY_TAIL + 1];
    ssh_key_tail(public, tail);
    size_t n = strlen(ini);
    snprintf(ini + n, sizeof ini - n, "key=%u %s\n", slot, tail);
}

static server_t plain(void)
{
    static const char text[] = "line one\n\x1b[31mred\x1b[0m\ttab\nend\n";
    return (server_t){.host = SERVER_ED25519, .password = "pass word", .output = text,
                      .output_size = sizeof text - 1};
}

static char pin[64];

static void results(void)
{
    /* The command's output, cleaned by the release's clip. */
    server_t srv = plain();
    profile(pin, "pass word", 22);
    CHECK_EQ(request(&srv, "exec", "uname -a", 8192, 1), (int)strlen(out));
    char expected[64];
    clip(expected, sizeof expected, srv.output, true);
    CHECK(!strcmp(out, expected));
    CHECK(!strcmp(srv.command, "uname -a") && !strcmp(srv.user, "tester") && srv.authenticated);
    CHECK_EQ(srv.window, 8192);
    /* Larger than the answer: cut at the limit, still a result. */
    static char big[30000];
    memset(big, 'q', sizeof big);
    srv = plain();
    srv.output = big;
    srv.output_size = sizeof big;
    CHECK_EQ(request(&srv, "exec", "yes q", 1000, 1), 1000);
    CHECK_EQ(strlen(out), 1000);
    /* A failing command: stdout then stderr, no error. */
    srv = plain();
    srv.output = "a\n";
    srv.output_size = 2;
    srv.errors = "b\n";
    srv.status = 1;
    CHECK_EQ(request(&srv, "exec", "false", 8192, 1), 4);
    CHECK(!strcmp(out, "a\nb\n"));
    /* A wrong pin is denied before any password is sent. */
    srv = plain();
    profile("SHA256:0123456789012345678901234567890123456789012", "pass word", 22);
    CHECK_EQ(request(&srv, "exec", "id", 8192, 1), OS_DENIED);
    CHECK(!srv.logins && !srv.password_seen);
    /* A wrong password. */
    srv = plain();
    profile(pin, "wrong", 22);
    CHECK_EQ(request(&srv, "exec", "id", 8192, 1), OS_DENIED);
    CHECK(srv.password_seen && !srv.authenticated);
    profile(pin, "pass word", 22);
    /* A refused command, a broken signature, a dead port. */
    srv = plain();
    srv.refuse_exec = true;
    CHECK_EQ(request(&srv, "exec", "id", 8192, 1), OS_FAILED_REQUEST);
    srv = plain();
    srv.flip_signature = 3;
    CHECK_EQ(request(&srv, "exec", "id", 8192, 1), OS_FAILED_REQUEST);
    CHECK(!srv.logins);
    profile(pin, "pass word", DEAD_PORT);
    CHECK_EQ(request(NULL, "exec", "id", 8192, 1), OS_FAILED_REQUEST);
    profile(pin, "pass word", 22);
    /* The release's own refusals, before any connection. */
    unsigned before = svc_posix_connections();
    CHECK_EQ(request(NULL, "shell", "id", 8192, 1), OS_DENIED);
    CHECK_EQ(request(NULL, "exec", "", 8192, 1), OS_DENIED);
    CHECK_EQ(request(NULL, "exec", "id\nreboot", 8192, 1), OS_DENIED);
    static char long_command[600];
    memset(long_command, 'x', 513);
    CHECK_EQ(request(NULL, "exec", long_command, 8192, 1), OS_DENIED);
    CHECK_EQ(svc_posix_connections(), before);
}

/* The lent page has no trace of the key after a request. */
static bool traces(void);

static void keys(void)
{
    REQUIRE(RAND_bytes(key, 32) == 1);
    ed_public(key, key + 32);
    key_slot = 3;
    /* With a password as well, which stays here. */
    for (int password = 0; password < 2; ++password) {
        server_t srv = plain();
        srv.user_key = key + 32;
        profile(pin, password ? "pass word" : "", 22);
        with_key(3, key + 32);
        CHECK(request(&srv, "exec", "id", 8192, 1) > 0);
        CHECK(srv.authenticated && !srv.password_seen);
        CHECK(!traces());
    }
    /* The server does not know the key: refused, with no password after it. */
    uint8_t other[32];
    REQUIRE(RAND_bytes(other, 32) == 1);
    server_t srv = plain();
    srv.user_key = other;
    CHECK_EQ(request(&srv, "exec", "id", 8192, 1), OS_DENIED);
    CHECK(srv.logins && !srv.password_seen && !srv.authenticated && !traces());
    /* A changed host sees neither. */
    srv = plain();
    srv.user_key = key + 32;
    profile("SHA256:0123456789012345678901234567890123456789012", "pass word", 22);
    with_key(3, key + 32);
    CHECK_EQ(request(&srv, "exec", "id", 8192, 1), OS_DENIED);
    CHECK(!srv.logins && !srv.password_seen);
    /* No file, or the one of another key: refused before any connection. */
    unsigned before = svc_posix_connections();
    profile(pin, "pass word", 22);
    with_key(4, key + 32);
    CHECK_EQ(request(NULL, "exec", "id", 8192, 1), OS_DENIED);
    profile(pin, "pass word", 22);
    with_key(3, other);
    CHECK_EQ(request(NULL, "exec", "id", 8192, 1), OS_DENIED);
    /* Neither a password nor a key, and a name that is none. */
    unsigned asked = loads;
    profile(pin, "", 22);
    CHECK_EQ(request(NULL, "exec", "id", 8192, 1), OS_UNCONFIGURED);
    profile(pin, "pass word", 22);
    strcat(ini, "key=3 short\n");
    CHECK(request(NULL, "exec", "id", 8192, 1) < 0);
    CHECK_EQ(svc_posix_connections(), before);
    CHECK_EQ(loads, asked);
    profile(pin, "pass word", 22);
}

static void waits(void)
{
    /* 20 s of silence before the output, on virtual time: the release
     * keeps polling while the command runs, so this is not a timeout. */
    server_t srv = plain();
    srv.pause_ms = 1000;
    CHECK(request(&srv, "exec", "sleep 20; date", 8192, 20) > 0);
    CHECK(srv.close_seen);
    /* A cancel while the output stalls: what came is kept, the request fails. */
    srv = plain();
    static char big[4000];
    memset(big, 'w', sizeof big);
    srv.output = big;
    srv.output_size = sizeof big;
    srv.stall = true;
    cancel_after = 300;
    uint32_t started = real_ms();
    CHECK_EQ(request(&srv, "exec", "tail -f log", 8192, 1), OS_FAILED_REQUEST);
    CHECK(real_ms() - started < 2000);
    CHECK_EQ(strlen(out), 2000);
}

/* The client's state is a lease: with no page lent the request fails at
 * once, before any connection. */
enum { LENT = 65536 - 11648 };
static _Alignas(16) uint8_t page[LENT];

static bool traces(void)
{
    for (size_t i = 0; i + 16 <= sizeof page; ++i)
        if (!memcmp(page + i, key, 16))
            return true;
    return false;
}

static void room(void)
{
    CHECK(sizeof(ssh_t) + SSH_KEY + 4896 + 16 <= LENT);
    printf("ssh_t and the key take %zu bytes of the lent page\n", sizeof(ssh_t) + SSH_KEY);
    REQUIRE(svc_room_recall());
    unsigned before = svc_posix_connections();
    CHECK_EQ(request(NULL, "exec", "id", 8192, 1), OS_FAILED_REQUEST);
    CHECK_EQ(svc_posix_connections(), before);
    svc_room_lend(page, sizeof page);
    server_t srv = plain();
    CHECK(request(&srv, "exec", "id", 8192, 1) > 0);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    server_keys();
    server_fingerprint(SERVER_ED25519, pin);
    listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof a;
    REQUIRE(listener >= 0 && !bind(listener, (struct sockaddr *)&a, sizeof a) && !listen(listener, 4));
    REQUIRE(!getsockname(listener, (struct sockaddr *)&a, &size));
    port = ntohs(a.sin_port);
    int dead = socket(AF_INET, SOCK_STREAM, 0);
    a.sin_port = 0;
    REQUIRE(dead >= 0 && !bind(dead, (struct sockaddr *)&a, sizeof a) && !getsockname(dead, (struct sockaddr *)&a, &size));
    close(dead);
    svc_posix_route("ssh.example.test", 22, port);
    svc_posix_route("ssh.example.test", DEAD_PORT, ntohs(a.sin_port));
    svc_room_lend(page, sizeof page);
    results();
    keys();
    waits();
    room();
    if (!test_failures)
        puts("SSH on fibers passes");
    TEST_END();
}
