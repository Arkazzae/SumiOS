/* The native service seam on host fibers against a local OpenSSL server
 * with a test CA made for each run. Weather runs the release weather.c,
 * forecast.c and city_api.c unchanged. Nothing leaves 127.0.0.1. */
#include <netinet/in.h>
#include <openssl/err.h>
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
#include "test.h"
#include "tls_chain.h"
#include "svc_posix.h"
#include "../fiber.h"
#include "../svc/md5.h"
#include "../svc/room.h"
#include "../svc/svc.h"
#include "../svc/tasks.h"
#include "direct.h"
#include "nvs.h"
#include "board/keyboard.h"
#include "radio/radio.h"
#include "sumios/system.h"
#include "system/services.h"
#include "system/settings.h"
#include "sumios/weather.h"

enum { DAY = 86400 };

#define REQUIRE(cond)                                                \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("%s:%d: required %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                      \
        }                                                            \
    } while (0)

/* ---- Server ---------------------------------------------------------- */

typedef enum {
    OK, CHUNKED, MALFORMED, SLOW, STALL, REDIRECT, REDIRECT_HTTP, REDIRECT_LOOP, BIG_HEAD,
    EARLY, EARLY_RAW, EARLY_CHUNK, UNTIL_CLOSE, UNTIL_RAW, BAD_CHUNK, CHUNK_OVERRUN, NOT_FOUND,
    STATUS, CONTINUE, ECHO, STARTTLS, RELATIVE, HUGE, CHUNK_EXTRA, BROKEN_JSON, DOCKER,
} scenario_t;

typedef struct {
    volatile int scenario, status, connections, closed_cleanly;
    volatile size_t request_size;
    char request[4096];
} shared_t;

static shared_t *shared;
static pid_t server_pid;
static uint16_t server_port;

static const char forecast_json[] =
    "{\"latitude\":52.23,\"longitude\":21.01,\"generationtime_ms\":0.04,\"utc_offset_seconds\":0,"
    "\"timezone\":\"GMT\",\"elevation\":113.0,\"hourly_units\":{\"time\":\"unixtime\","
    "\"temperature_2m\":\"\\u00b0C\",\"precipitation_probability\":\"%\",\"weather_code\":\"wmo code\"},"
    "\"hourly\":{\"time\":[1766300400,1766304000,1766307600,1766311200,1766314800,1766318400],"
    "\"temperature_2m\":[1.4,0.6,-0.5,-1.6,-2.4,-3.0],"
    "\"precipitation_probability\":[10,20,35,0,5,100],"
    "\"weather_code\":[3,61,71,0,2,95]}}";
static const char malformed_json[] =
    "{\"hourly\":{\"time\":[1766300400,1766304000,1766307600,1766311200,1766314800,1766318400],"
    "\"temperature_2m\":[1.4,0.6,-0.5,-1.6,-2.4,300.0],"
    "\"precipitation_probability\":[10,20,35,0,5,100],\"weather_code\":[3,61,71,0,2,95]}}";

static void out(SSL *ssl, const char *s, size_t n)
{
    while (n) {
        int w = SSL_write(ssl, s, (int)n);
        if (w <= 0)
            return;
        s += w;
        n -= (size_t)w;
    }
}

static void say(SSL *ssl, const char *s)
{
    out(ssl, s, strlen(s));
}

static void respond(SSL *ssl, const char *status, const char *body)
{
    char head[256];
    snprintf(head, sizeof head, "HTTP/1.1 %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n\r\n",
             status, strlen(body));
    say(ssl, head);
    say(ssl, body);
}

/* Wait until the client closes or a few seconds pass. */
static void linger(int fd, int ms)
{
    struct pollfd p = {fd, POLLIN, 0};
    char b[256];
    while (poll(&p, 1, ms) == 1 && recv(fd, b, sizeof b, MSG_PEEK) > 0)
        if (recv(fd, b, sizeof b, 0) <= 0)
            break;
}

static bool read_head(SSL *ssl)
{
    size_t n = 0;
    while (n < sizeof shared->request - 1) {
        int r = SSL_read(ssl, shared->request + n, 1);
        if (r <= 0)
            return false;
        n += (size_t)r;
        shared->request[n] = 0;
        shared->request_size = n;
        if (n >= 4 && !memcmp(shared->request + n - 4, "\r\n\r\n", 4))
            return true;
    }
    return false;
}

static void chunks(SSL *ssl, const char *body)
{
    say(ssl, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
    size_t n = strlen(body), at = 0, step = 7;
    while (at < n) {
        size_t k = n - at < step ? n - at : step;
        char line[64];
        snprintf(line, sizeof line, at ? "%zX\r\n" : "%zx ; name=\"v\"\r\n", k);
        say(ssl, line);
        out(ssl, body + at, k);
        say(ssl, "\r\n");
        at += k;
        step = step * 3 % 61 + 1;
    }
    say(ssl, "0\r\nX-Check: 1\r\n\r\n");
}

static void echo(SSL *ssl)
{
    char b[1024];
    int r;
    while ((r = SSL_read(ssl, b, sizeof b)) > 0)
        out(ssl, b, (size_t)r);
    if (SSL_get_error(ssl, r) == SSL_ERROR_ZERO_RETURN)
        shared->closed_cleanly++;
}

static void handle(SSL_CTX *ctx, int fd)
{
    int s = shared->scenario;
    if (s == STARTTLS) {
        char b[64] = {0};
        send(fd, "220 ready\r\n", 11, 0);
        ssize_t n = recv(fd, b, sizeof b - 1, 0);
        if (n != 10 || memcmp(b, "AUTH TLS\r\n", 10))
            return;
        send(fd, "234 go\r\n", 8, 0);
    }
    SSL *ssl = SSL_new(ctx);
    SSL_set_fd(ssl, fd);
    /* Docker's daemon only talks to clients its CA has signed. */
    if (s == DOCKER)
        SSL_set_verify(ssl, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, NULL);
    if (SSL_accept(ssl) != 1) {
        SSL_free(ssl);
        return;
    }
    bool notify = true;
    if (s == ECHO || s == STARTTLS) {
        echo(ssl);
        goto done;
    }
    if (!read_head(ssl))
        goto done;
    bool mirror = strstr(shared->request, "\r\nHost: mirror.example.test\r\n") != NULL;
    switch (s) {
    case OK:
        respond(ssl, "200 OK", forecast_json);
        break;
    case CHUNKED:
        chunks(ssl, forecast_json);
        break;
    case MALFORMED:
        respond(ssl, "200 OK", malformed_json);
        break;
    case BROKEN_JSON:
        respond(ssl, "200 OK", "{\"hourly\":{\"time\":[1766300400,,]}");
        break;
    case SLOW: {
        char head[128];
        snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n", strlen(forecast_json));
        say(ssl, head);
        for (size_t at = 0, n = strlen(forecast_json); at < n; at += 40) {
            usleep(25000);
            out(ssl, forecast_json + at, n - at < 40 ? n - at : 40);
        }
        break;
    }
    case STALL:
        say(ssl, "HTTP/1.1 200 OK\r\nContent-Length: 600\r\n\r\n{\"hourly\":");
        linger(fd, 10000);
        notify = false;
        break;
    case REDIRECT:
        if (mirror)
            respond(ssl, "200 OK", forecast_json);
        else
            say(ssl, "HTTP/1.1 302 Found\r\nLocation: https://mirror.example.test/v1/forecast?moved=1\r\n"
                     "Content-Length: 0\r\n\r\n");
        break;
    case RELATIVE:
        if (strstr(shared->request, "GET /v1/next HTTP/1.1"))
            respond(ssl, "200 OK", forecast_json);
        else
            say(ssl, "HTTP/1.1 307 Temporary\r\nLocation: next\r\nContent-Length: 0\r\n\r\n");
        break;
    case REDIRECT_HTTP:
        say(ssl, "HTTP/1.1 301 Moved\r\nLocation: http://mirror.example.test/\r\nContent-Length: 0\r\n\r\n");
        break;
    case REDIRECT_LOOP:
        say(ssl, "HTTP/1.1 308 Again\r\nLocation: /again\r\nContent-Length: 0\r\n\r\n");
        break;
    case BIG_HEAD: {
        static char pad[2100];
        memset(pad, 'x', sizeof pad - 1);
        say(ssl, "HTTP/1.1 200 OK\r\n");
        for (int i = 0; i <= SVC_HEADS_MAX / (int)sizeof pad; ++i) { /* A single long line is fine. */
            say(ssl, "X-Pad: ");
            say(ssl, pad);
            say(ssl, "\r\n");
        }
        say(ssl, "Content-Length: 2\r\n\r\n{}");
        break;
    }
    case EARLY:
    case EARLY_RAW:
        say(ssl, "HTTP/1.1 200 OK\r\nContent-Length: 5000\r\n\r\n");
        out(ssl, forecast_json, 100);
        notify = s == EARLY;
        break;
    case EARLY_CHUNK:
        say(ssl, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n40\r\n{\"hourly\":");
        break;
    case UNTIL_CLOSE:
    case UNTIL_RAW:
        say(ssl, "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n");
        say(ssl, forecast_json);
        notify = s == UNTIL_CLOSE;
        break;
    case BAD_CHUNK:
        say(ssl, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n{}\r\n0\r\n\r\n");
        break;
    case CHUNK_OVERRUN:
        /* Five bytes declared, seven sent before the line end. */
        say(ssl, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\n{\"a\":1}\r\n0\r\n\r\n");
        break;
    case CHUNK_EXTRA: {
        /* 2^64 + 5: without the overflow check it reads as 5 and passes. */
        say(ssl, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                 "10000000000000005\r\nhello\r\n0\r\n\r\n");
        break;
    }
    case NOT_FOUND:
        respond(ssl, "404 Not Found", "{}");
        break;
    case STATUS: {
        char line[64];
        snprintf(line, sizeof line, "%d Something", shared->status);
        respond(ssl, line, shared->status == 204 ? "" : "hello");
        break;
    }
    case CONTINUE:
        say(ssl, "HTTP/1.1 100 Continue\r\n\r\n");
        respond(ssl, "200 OK", forecast_json);
        break;
    case HUGE:
        say(ssl, "HTTP/1.1 200 OK\r\nContent-Length: 2097153\r\n\r\n");
        break;
    case DOCKER: {
        X509 *peer = SSL_get1_peer_certificate(ssl);
        respond(ssl, peer ? "200 OK" : "403 Forbidden", "[\"docker\"]");
        X509_free(peer);
        break;
    }
    }
done:
    if (notify && SSL_shutdown(ssl) == 0) {
        struct timeval limit = {2, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
        if (SSL_shutdown(ssl) == 1)
            shared->closed_cleanly++;
    }
    SSL_free(ssl);
}

static void serve(int listener, SSL_CTX *ctx)
{
    signal(SIGPIPE, SIG_IGN);
    for (;;) {
        int fd = accept(listener, NULL, NULL);
        if (fd < 0)
            continue;
        shared->connections++;
        handle(ctx, fd);
        close(fd);
    }
}

static void start_server(const char *cert, const char *key, const char *ca)
{
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(ctx);
    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
    REQUIRE(SSL_CTX_set_ciphersuites(ctx, "TLS_CHACHA20_POLY1305_SHA256"));
    REQUIRE(SSL_CTX_set1_groups_list(ctx, "X25519"));
    REQUIRE(SSL_CTX_use_certificate_file(ctx, cert, SSL_FILETYPE_PEM) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) == 1);
    X509 *issuer = NULL;
    FILE *f = fopen(ca, "r");
    REQUIRE(f && (issuer = PEM_read_X509(f, NULL, NULL, NULL)));
    fclose(f);
    REQUIRE(SSL_CTX_add1_chain_cert(ctx, issuer) == 1);
    X509_free(issuer);
    REQUIRE(SSL_CTX_load_verify_locations(ctx, ca, NULL) == 1);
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
        serve(listener, ctx);
        _exit(0);
    }
    close(listener);
    SSL_CTX_free(ctx);
}

/* ---- Platform hooks for the seam and the weather service -------------- */

static bool stop_requested;
static uint32_t virtual_ms;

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

const char *get_field(const profile_t *p, const char *name)
{
    for (unsigned i = 0; p && i < p->count; ++i)
        if (!strcmp(p->key[i], name))
            return p->value[i];
    return "";
}

/* The rest of ftp.c links against these. Only read_line and command run. */
void erase_bytes(void *memory, size_t count)
{
    memset(memory, 0, count);
}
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
int number(const char *s, int max)
{
    (void)s;
    (void)max;
    return -1;
}
bool put(direct_t *d, const char *fmt, ...)
{
    (void)d;
    (void)fmt;
    return false;
}

const char *os_language(void)
{
    return "en";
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

/* A one-entry NVS in RAM. */
static uint8_t stored[256];
static size_t stored_size;
static unsigned commits;

esp_err_t nvs_open_from_partition(const char *partition, const char *space, nvs_open_mode_t mode,
                                  nvs_handle_t *handle)
{
    (void)mode;
    *handle = 1;
    return strcmp(partition, "settings") || strcmp(space, "weather") ? ESP_FAIL : ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *value, size_t *size)
{
    (void)handle;
    if (strcmp(key, "forecast1") || !stored_size || *size < stored_size)
        return ESP_FAIL;
    memcpy(value, stored, stored_size);
    *size = stored_size;
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *value, size_t size)
{
    (void)handle;
    if (strcmp(key, "forecast1") || size > sizeof stored)
        return ESP_FAIL;
    memcpy(stored, value, size);
    stored_size = size;
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t handle)
{
    (void)handle;
    ++commits;
    return ESP_OK;
}
void nvs_close(nvs_handle_t handle)
{
    (void)handle;
}

void weather_start(void);

/* ---- Running fibers ---------------------------------------------------- */

static uint32_t real_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static unsigned loops;

/* The server process updates its counters after the client is done. */
static bool reaches(volatile int *counter, int value)
{
    for (int i = 0; i < 400 && *counter < value; ++i)
        usleep(5000);
    return *counter >= value;
}

/* Step until nothing is alive. Virtual time runs `scale` times faster
 * than real time, so long timeouts finish quickly. */
static void drive(s3_fiber_t *f, unsigned scale)
{
    uint32_t start = real_ms(), base = virtual_ms;
    loops = 0;
    for (;;) {
        virtual_ms = base + (real_ms() - start) * scale;
        bool alive = false;
        if (f) {
            s3_fiber_state_t s = s3_fiber_step(f, virtual_ms);
            alive = s == S3_FIBER_PARKED || s == S3_FIBER_READY;
        } else {
            alive = svc_tasks_step(virtual_ms) > 0;
        }
        if (!alive)
            return;
        ++loops;
        REQUIRE(real_ms() - start < 30000);
        uint32_t due = f ? s3_fiber_due(f, virtual_ms) : svc_tasks_due(virtual_ms);
        if (due)
            usleep(500);
    }
}

static uint8_t stack[16384] __attribute__((aligned(16)));
static s3_fiber_t fiber;

static int on_fiber(int (*fn)(void *), void *arg, unsigned scale)
{
    REQUIRE(s3_fiber_start(&fiber, stack, sizeof stack, fn, arg));
    drive(&fiber, scale);
    CHECK_EQ(fiber.state, S3_FIBER_DONE);
    CHECK_EQ(svc_posix_open_count(), 0);
    return fiber.result;
}

/* ---- download() --------------------------------------------------------- */

typedef struct {
    uint8_t data[8192];
    size_t size;
    size_t stop_after;
} collect_t;

static bool collect(void *context, const uint8_t *bytes, size_t size)
{
    collect_t *c = context;
    if (c->size + size > sizeof c->data)
        return false;
    memcpy(c->data + c->size, bytes, size);
    c->size += size;
    return !c->stop_after || c->size < c->stop_after;
}

static collect_t got;
static const char *download_url = "https://api.open-meteo.com/v1/forecast?x=1";
static uint32_t download_limit = 8192, download_seconds = 15;

static int run_download(void *arg)
{
    (void)arg;
    memset(&got, 0, sizeof got.data);
    got.size = 0;
    return download(download_url, download_limit, download_seconds, collect, &got);
}

static download_result_t fetch_case(scenario_t s, unsigned scale)
{
    shared->scenario = s;
    shared->connections = 0;
    return (download_result_t)on_fiber(run_download, NULL, scale);
}

static void downloads(void)
{
    size_t n = strlen(forecast_json);
    shared->closed_cleanly = 0;
    CHECK_EQ(fetch_case(OK, 1), DOWNLOAD_DONE);
    CHECK(got.size == n && !memcmp(got.data, forecast_json, n));
    CHECK(strstr(shared->request, "GET /v1/forecast?x=1 HTTP/1.1\r\n") == shared->request);
    CHECK(strstr(shared->request, "\r\nHost: api.open-meteo.com\r\n"));
    CHECK(strstr(shared->request, "\r\nUser-Agent: SumiOS\r\n"));
    CHECK(strstr(shared->request, "\r\nAccept-Encoding: identity\r\n"));
    CHECK(strstr(shared->request, "\r\nConnection: close\r\n"));
    CHECK(reaches(&shared->closed_cleanly, 1));

    CHECK_EQ(fetch_case(CHUNKED, 1), DOWNLOAD_DONE);
    CHECK(got.size == n && !memcmp(got.data, forecast_json, n));
    CHECK_EQ(fetch_case(CONTINUE, 1), DOWNLOAD_DONE);
    CHECK_EQ(got.size, n);
    CHECK_EQ(fetch_case(UNTIL_CLOSE, 1), DOWNLOAD_DONE);
    CHECK(got.size == n && !memcmp(got.data, forecast_json, n));
    /* Without close_notify the end could be a cut. */
    CHECK_EQ(fetch_case(UNTIL_RAW, 1), DOWNLOAD_FAILED);

    CHECK_EQ(fetch_case(REDIRECT, 1), DOWNLOAD_DONE);
    CHECK_EQ(shared->connections, 2);
    CHECK(strstr(shared->request, "GET /v1/forecast?moved=1 HTTP/1.1\r\nHost: mirror.example.test\r\n"));
    CHECK_EQ(got.size, n);
    CHECK_EQ(fetch_case(RELATIVE, 1), DOWNLOAD_DONE);
    CHECK_EQ(shared->connections, 2);
    CHECK_EQ(fetch_case(REDIRECT_HTTP, 1), DOWNLOAD_FAILED);
    CHECK_EQ(shared->connections, 1);
    CHECK_EQ(fetch_case(REDIRECT_LOOP, 1), DOWNLOAD_FAILED);
    CHECK_EQ(shared->connections, 6);

    CHECK_EQ(fetch_case(NOT_FOUND, 1), DOWNLOAD_NOT_FOUND);
    CHECK_EQ(fetch_case(BIG_HEAD, 1), DOWNLOAD_FAILED);
    CHECK_EQ(fetch_case(EARLY, 1), DOWNLOAD_FAILED);
    CHECK_EQ(fetch_case(EARLY_RAW, 1), DOWNLOAD_FAILED);
    CHECK_EQ(fetch_case(EARLY_CHUNK, 1), DOWNLOAD_FAILED);
    CHECK_EQ(fetch_case(BAD_CHUNK, 1), DOWNLOAD_FAILED);
    CHECK_EQ(fetch_case(CHUNK_OVERRUN, 1), DOWNLOAD_FAILED);
    CHECK_EQ(got.size, 5);
    CHECK_EQ(fetch_case(CHUNK_EXTRA, 1), DOWNLOAD_FAILED);
    CHECK_EQ(fetch_case(HUGE, 1), DOWNLOAD_TOO_LARGE);
    download_limit = 100;
    CHECK_EQ(fetch_case(CHUNKED, 1), DOWNLOAD_TOO_LARGE);
    download_limit = 8192;
    got.stop_after = 20;
    CHECK_EQ(fetch_case(OK, 1), DOWNLOAD_STOPPED);
    got.stop_after = 0;

    /* A slow server within the deadline: many parks, no blocking. */
    CHECK_EQ(fetch_case(SLOW, 1), DOWNLOAD_DONE);
    CHECK_EQ(got.size, n);
    CHECK(loops > 20);
    /* A server that stops sending: 15 s of virtual time, a fraction of real time. */
    uint32_t before = real_ms(), from = virtual_ms;
    CHECK_EQ(fetch_case(STALL, 100), DOWNLOAD_TIMEOUT);
    CHECK(virtual_ms - from >= 15000 && virtual_ms - from < 30000);
    CHECK(real_ms() - before < 5000);

    /* Unknown name, wrong scheme, no trust. */
    download_url = "https://unknown.example.test/";
    CHECK_EQ(fetch_case(OK, 1), DOWNLOAD_FAILED);
    download_url = "http://api.open-meteo.com/";
    CHECK_EQ(fetch_case(OK, 1), DOWNLOAD_FAILED);
    download_url = "https://api.open-meteo.com/v1/forecast?x=1";
}

/* ---- fetch_url and stream_* --------------------------------------------- */

static char *keys[2] = {"token", "url"}, *values[2] = {"secret-token", ""};
/* The Docker app's files: the daemon's CA, the client certificate and its key. */
static char docker_files[3][4096];
static bool docker_missing;
static chain_cert_t ca, docker_client, other_ca;

int profile_load(const char *file, char *data, size_t cap)
{
    static const char *const names[3] = {"dock1.ca", "dock1.crt", "dock1.key"};
    for (unsigned i = 0; i < 3; ++i) {
        size_t n = strlen(docker_files[i]);
        if (strcmp(file, names[i]))
            continue;
        if ((docker_missing && i == 2) || n >= cap)
            return -1;
        memcpy(data, docker_files[i], n + 1);
        return (int)n;
    }
    return -1;
}

static void pem_text(char *out, size_t room, X509 *cert, EVP_PKEY *key, bool locked)
{
    BIO *b = BIO_new(BIO_s_mem());
    REQUIRE(b);
    if (cert)
        REQUIRE(PEM_write_bio_X509(b, cert));
    else if (locked)
        REQUIRE(PEM_write_bio_PKCS8PrivateKey(b, key, EVP_aes_128_cbc(), "secret", 6, NULL, NULL));
    else
        REQUIRE(PEM_write_bio_PrivateKey(b, key, NULL, NULL, 0, NULL, NULL));
    int n = BIO_read(b, out, (int)room - 1);
    REQUIRE(n > 0);
    out[n] = 0;
    BIO_free(b);
}

static profile_t profile = {.count = 1};
static direct_t request = {.app = "github", .profile = &profile};
static size_t fetched;

static bool count_bytes(void *ctx, const uint8_t *bytes, size_t size)
{
    (void)ctx;
    (void)bytes;
    fetched += size;
    return true;
}

static int run_fetch(void *arg)
{
    fetched = 0;
    return fetch_url(&request, "https://api.github.com/repos/x/y", arg != NULL, count_bytes, NULL);
}

static int fetch_status(int status, bool post)
{
    shared->scenario = STATUS;
    shared->status = status;
    shared->connections = 0;
    return on_fiber(run_fetch, post ? &request : NULL, 1);
}

static void fetches(void)
{
    profile.key[0] = keys[0];
    profile.value[0] = values[0];
    CHECK_EQ(fetch_status(200, false), 0);
    CHECK_EQ(fetched, 5);
    CHECK(strstr(shared->request, "GET /repos/x/y HTTP/1.1\r\nHost: api.github.com\r\n"));
    CHECK(strstr(shared->request, "\r\nAuthorization: Bearer secret-token\r\n"));
    CHECK_EQ(fetch_status(201, true), 0);
    CHECK(strstr(shared->request, "POST /repos/x/y HTTP/1.1\r\n"));
    CHECK(strstr(shared->request, "\r\nContent-Length: 0\r\n"));
    CHECK_EQ(fetch_status(204, true), 0);
    CHECK_EQ(fetch_status(401, false), OS_DENIED);
    CHECK_EQ(fetch_status(403, false), OS_DENIED);
    CHECK_EQ(fetch_status(404, false), OS_CHANGED);
    CHECK_EQ(fetch_status(409, false), OS_CHANGED);
    CHECK_EQ(fetch_status(500, false), OS_FAILED_REQUEST);
    /* No redirects on authenticated requests. */
    CHECK_EQ(fetch_status(302, false), OS_FAILED_REQUEST);
    CHECK_EQ(shared->connections, 1);
    shared->scenario = HUGE;
    CHECK_EQ(on_fiber(run_fetch, NULL, 1), OS_TOO_LARGE);
    request.app = "docker";
    fetched = 0;
    shared->scenario = DOCKER;
    /* Docker's PEM files are a lease on the page the open app lends. */
    shared->connections = 0;
    CHECK_EQ(on_fiber(run_fetch, NULL, 1), OS_FAILED_REQUEST);
    CHECK_EQ(shared->connections, 0);
    static _Alignas(16) uint8_t page[3 * 3072 + 16];
    svc_room_lend(page, sizeof page);
    CHECK_EQ(on_fiber(run_fetch, NULL, 1), 0);
    CHECK_EQ(fetched, 10);
    CHECK(!strstr(shared->request, "Authorization"));
    docker_missing = true;
    CHECK_EQ(on_fiber(run_fetch, NULL, 1), OS_UNCONFIGURED);
    docker_missing = false;
    /* An encrypted key cannot be used. */
    pem_text(docker_files[2], sizeof docker_files[2], NULL, docker_client.key, true);
    shared->connections = 0;
    CHECK_EQ(on_fiber(run_fetch, NULL, 1), OS_FAILED_REQUEST);
    CHECK_EQ(shared->connections, 0);
    pem_text(docker_files[2], sizeof docker_files[2], NULL, docker_client.key, false);
    /* Only the daemon's CA is trusted, not the built-in roots or the test CA. */
    pem_text(docker_files[0], sizeof docker_files[0], other_ca.cert, NULL, false);
    CHECK_EQ(on_fiber(run_fetch, NULL, 1), OS_FAILED_REQUEST);
    pem_text(docker_files[0], sizeof docker_files[0], ca.cert, NULL, false);
    CHECK_EQ(on_fiber(run_fetch, NULL, 1), 0);
    CHECK_EQ(svc_room_stats().leases, 0);
    CHECK(svc_room_recall());
    request.app = "github";
    stop_requested = true;
    CHECK_EQ(on_fiber(run_fetch, NULL, 1), OS_DENIED);
    stop_requested = false;
    /* Outside a fiber nothing can wait. */
    CHECK_EQ(run_fetch(NULL), OS_FAILED_REQUEST);
    CHECK_EQ(svc_posix_open_count(), 0);
}

static int run_stream(void *arg)
{
    bool upgrade = arg != NULL;
    stream_t *c = stream_open("ftp.example.test", 21, !upgrade);
    if (!c)
        return 1;
    char b[600];
    if (upgrade) {
        if (read_line(c, b, sizeof b) <= 0 || strcmp(b, "220 ready") || !command(c, "AUTH TLS") ||
            read_line(c, b, sizeof b) <= 0 || strcmp(b, "234 go") || !stream_secure(c))
            return 2;
    }
    /* Larger than one TLS record from this side. */
    static char text[1500];
    for (size_t i = 0; i < sizeof text; ++i)
        text[i] = (char)('a' + i % 26);
    if (!stream_write(c, text, sizeof text))
        return 3;
    size_t have = 0;
    while (have < sizeof text) {
        int n = stream_read(c, b, sizeof b);
        if (n <= 0 || memcmp(b, text + have, (size_t)n))
            return 4;
        have += (size_t)n;
    }
    stream_close(c);
    return 0;
}

/* read_line and command come from the release ftp.c, linked here. */
static void streams(void)
{
    shared->scenario = ECHO;
    shared->closed_cleanly = 0;
    CHECK_EQ(on_fiber(run_stream, NULL, 1), 0);
    shared->scenario = STARTTLS;
    CHECK_EQ(on_fiber(run_stream, &shared, 1), 0);
    CHECK(reaches(&shared->closed_cleanly, 2));
}

/* ---- Weather ------------------------------------------------------------- */

static os_weather_state_t weather_case(scenario_t s, unsigned scale, os_forecast_t *f)
{
    shared->scenario = s;
    const os_place_t warsaw = {"Warsaw", 52229, 21012};
    CHECK(os_weather_request(&warsaw));
    CHECK_EQ(os_weather_read(f), OS_WEATHER_LOADING);
    CHECK(!os_weather_request(&warsaw));
    drive(NULL, scale);
    CHECK_EQ(held, 0);
    CHECK_EQ(svc_posix_open_count(), 0);
    return os_weather_read(f);
}

static void weather(void)
{
    os_forecast_t f;
    weather_start();
    CHECK_EQ(os_weather_read(&f), OS_WEATHER_IDLE);
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_IDLE);
    CHECK_EQ(f.first, 0);
    CHECK_EQ(weather_case(OK, 1, &f), OS_WEATHER_IDLE);
    CHECK(strstr(shared->request, "GET /v1/forecast?latitude=52.229&longitude=21.012"
                                  "&hourly=temperature_2m,precipitation_probability,weather_code"
                                  "&timeformat=unixtime&forecast_hours=6 HTTP/1.1\r\n"));
    CHECK_EQ(f.first, 1766300400);
    CHECK(!strcmp(f.place.name, "Warsaw"));
    static const int8_t temperature[6] = {1, 1, -1, -2, -2, -3};
    static const uint8_t rain[6] = {10, 20, 35, 0, 5, 100}, code[6] = {3, 61, 71, 0, 2, 95};
    for (int i = 0; i < 6; ++i) {
        CHECK_EQ(f.hours[i].temperature, temperature[i]);
        CHECK_EQ(f.hours[i].rain, rain[i]);
        CHECK_EQ(f.hours[i].code, code[i]);
    }
    CHECK_EQ(commits, 1);
    CHECK(weather_changed());
    CHECK(wakes > 0);

    /* Every failure keeps the last forecast. */
    static const scenario_t failures[] = {MALFORMED, BROKEN_JSON, BIG_HEAD, EARLY, EARLY_CHUNK, CHUNK_OVERRUN,
                                          NOT_FOUND, REDIRECT_HTTP};
    for (size_t i = 0; i < sizeof failures / sizeof *failures; ++i) {
        CHECK_EQ(weather_case(failures[i], 1, &f), OS_WEATHER_FAILED);
        CHECK_EQ(f.first, 1766300400);
    }
    CHECK_EQ(commits, 1);
    CHECK_EQ(weather_case(STALL, 100, &f), OS_WEATHER_FAILED);
    CHECK_EQ(weather_case(SLOW, 1, &f), OS_WEATHER_IDLE);
    CHECK_EQ(weather_case(CHUNKED, 1, &f), OS_WEATHER_IDLE);
    CHECK_EQ(weather_case(REDIRECT, 1, &f), OS_WEATHER_IDLE);
    CHECK_EQ(commits, 4);

    /* The saved forecast comes back on the next start. */
    memset(&f, 0, sizeof f);
    weather_start();
    CHECK_EQ(os_weather_read(&f), OS_WEATHER_IDLE);
    CHECK_EQ(f.first, 1766300400);

    radio_state = RADIO_FAILED;
    CHECK_EQ(weather_case(OK, 100, &f), OS_WEATHER_OFFLINE);
    radio_state = RADIO_ONLINE;
    settings.wifi = false;
    const os_place_t warsaw = {"Warsaw", 52229, 21012};
    CHECK(os_weather_request(&warsaw));
    CHECK_EQ(os_weather_read(&f), OS_WEATHER_OFFLINE);
    settings.wifi = true;
    /* The city list the place picker uses is the release one. */
    CHECK(os_city_name(0) && *os_city_name(0));
}

/* ---- Pieces ---------------------------------------------------------------- */

static void md5_vectors(void)
{
    /* RFC 1321, appendix A.5. */
    static const char *const in[7] = {
        "", "a", "abc", "message digest", "abcdefghijklmnopqrstuvwxyz",
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789",
        "12345678901234567890123456789012345678901234567890123456789012345678901234567890"};
    static const char *const want[7] = {
        "d41d8cd98f00b204e9800998ecf8427e", "0cc175b9c0f1b6a831c399e269772661",
        "900150983cd24fb0d6963f7d28e17f72", "f96b697d7cb7938d525a2f31aaf161d0",
        "c3fcd3d76192e4007dfb496cca67e13b", "d174ab98d277d9f5a5611c2c9f419d9f",
        "57edf4a22be3c955ac49da2e2107b67a"};
    for (int i = 0; i < 7; ++i) {
        uint8_t d[16];
        char hex[33];
        svc_md5_t m;
        svc_md5_begin(&m);
        /* Feed in uneven pieces to cross block edges. */
        for (size_t at = 0, n = strlen(in[i]); at < n; at += 3)
            svc_md5_add(&m, in[i] + at, n - at < 3 ? n - at : 3);
        svc_md5_end(&m, d);
        for (int k = 0; k < 16; ++k)
            snprintf(hex + 2 * k, 3, "%02x", d[k]);
        CHECK(!strcmp(hex, want[i]));
    }
    char salt[25], token[33], joined[64], hex[33];
    CHECK(subsonic_token("sesame", salt, token));
    CHECK_EQ(strlen(salt), 24);
    snprintf(joined, sizeof joined, "sesame%s", salt);
    uint8_t d[16];
    unsigned size = 16;
    REQUIRE(EVP_Digest(joined, strlen(joined), d, &size, EVP_md5(), NULL));
    for (int k = 0; k < 16; ++k)
        snprintf(hex + 2 * k, 3, "%02x", d[k]);
    CHECK(!strcmp(hex, token));
}

static void urls(void)
{
    bool tls = false;
    char host[SVC_HOST_MAX + 1] = "";
    uint16_t port = 0;
    const char *path = NULL;
    CHECK(svc_url_split("HTTPS://Api.Example.TEST:8443/a?b#c", &tls, host, &port, &path));
    CHECK(tls && port == 8443 && !strcmp(host, "api.example.test") && !strcmp(path, "/a?b#c"));
    CHECK(svc_url_split("http://x.test", &tls, host, &port, &path));
    CHECK(!tls && port == 80 && !*path);
    static const char *const bad[] = {"ftp://x.test/", "https://user@x.test/", "https://[::1]/",
                                      "https://x.test:0/", "https://x.test:65536/", "https://.x/",
                                      "https:///a", "https://x.test:/", "https://x test/", "x.test"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i)
        CHECK(!svc_url_split(bad[i], &tls, host, &port, &path));
}

static int hold_all(void *arg)
{
    (void)arg;
    svc_conn_t *held_conns[SVC_CONNECTIONS];
    for (int i = 0; i < SVC_CONNECTIONS; ++i)
        held_conns[i] = svc_conn_take();
    int r = download(download_url, 100, 5, collect, &got);
    for (int i = 0; i < SVC_CONNECTIONS; ++i)
        svc_conn_give(held_conns[i]);
    return r;
}

static int cancelled_download(void *arg)
{
    (void)arg;
    return download(download_url, 8192, 15, collect, &got);
}

static void limits(void)
{
    CHECK_EQ(on_fiber(hold_all, NULL, 1), DOWNLOAD_NO_MEMORY);
    /* Cancel during a stall: the wait ends at once. */
    shared->scenario = STALL;
    REQUIRE(s3_fiber_start(&fiber, stack, sizeof stack, cancelled_download, NULL));
    uint32_t start = real_ms();
    while (shared->request_size == 0 || !strstr(shared->request, "\r\n\r\n") || real_ms() - start < 200) {
        s3_fiber_step(&fiber, virtual_ms);
        usleep(1000);
        if (real_ms() - start > 5000)
            break;
    }
    s3_fiber_cancel(&fiber);
    s3_fiber_step(&fiber, virtual_ms);
    CHECK_EQ(fiber.state, S3_FIBER_DONE);
    CHECK_EQ(fiber.result, DOWNLOAD_FAILED);
    CHECK_EQ(svc_posix_open_count(), 0);
    /* The built-in roots alone do not know the test CA. */
    svc_trust_test_ca(NULL, 0);
    CHECK_EQ(fetch_case(OK, 1), DOWNLOAD_FAILED);
}

/* A download with one count for each look at the counter: one as a turn
 * begins and one before each further budget. The most in one turn, and the
 * turns that worked. stop > 0 cancels after that many of them. */
typedef struct {
    uint32_t most;
    unsigned turns, after;
    int result;
} turns_t;

static turns_t turns_of(uint32_t limit, unsigned stop)
{
    turns_t t = {0};
    shared->scenario = OK;
    memset(&got, 0, sizeof got);
    svc_posix_turn = limit;
    svc_posix_tick = 1;
    svc_posix_count = UINT32_MAX - 7; /* it wraps on the way */
    REQUIRE(s3_fiber_start(&fiber, stack, sizeof stack, run_download, NULL));
    uint32_t start = real_ms();
    for (;;) {
        uint32_t before = svc_posix_count;
        s3_fiber_state_t s = s3_fiber_step(&fiber, ++virtual_ms);
        uint32_t used = svc_posix_count - before;
        t.turns += used > 0;
        t.after += fiber.cancelled;
        if (used > t.most)
            t.most = used;
        if (s != S3_FIBER_PARKED && s != S3_FIBER_READY)
            break;
        REQUIRE(real_ms() - start < 30000);
        if (stop && t.turns == stop)
            s3_fiber_cancel(&fiber);
        if (!used)
            usleep(500);
    }
    CHECK_EQ(fiber.state, S3_FIBER_DONE);
    CHECK_EQ(svc_posix_open_count(), 0);
    t.result = fiber.result;
    svc_posix_turn = svc_posix_tick = 0;
    return t;
}

/* A handshake takes as many budgets a turn as svc_turn allows, by a counter
 * that runs within the turn, and then lets the others in. */
static void turns(void)
{
    turns_t one = turns_of(0, 0), four = turns_of(4, 0), ten = turns_of(10, 0);
    CHECK_EQ(one.result, DOWNLOAD_DONE);
    CHECK_EQ(four.result, DOWNLOAD_DONE);
    CHECK_EQ(ten.result, DOWNLOAD_DONE);
    CHECK_EQ(one.most, 2);
    CHECK_EQ(four.most, 5);
    CHECK_EQ(ten.most, 11);
    CHECK(one.turns > 20);
    CHECK(four.turns * 2 < one.turns && four.turns * 5 > one.turns);
    CHECK(ten.turns < four.turns);
    /* A cancel in the middle ends it in the next turn, without more work. */
    turns_t cut = turns_of(4, 3);
    CHECK(cut.result != DOWNLOAD_DONE);
    CHECK_EQ(cut.turns, 3);
    CHECK_EQ(cut.after, 1);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    REQUIRE(shared != MAP_FAILED);
    int64_t now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS service test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth,clientAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
    chain_spec_t service = {
        .name = "api.open-meteo.com",
        .san = "DNS:api.open-meteo.com,DNS:mirror.example.test,DNS:api.github.com,DNS:ftp.example.test",
        .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature,keyEncipherment",
        .purpose = "serverAuth", .from = now - DAY, .until = now + 90 * DAY, .bits = 2048,
    };
    chain_cert_t leaf;
    REQUIRE(chain_make(&ca, &authority, NULL) && chain_make(&leaf, &service, &ca));
    svc_trust_test_ca(ca.der, ca.size);
    /* Docker: a client certificate from the same CA, and a CA that signed nothing here. */
    chain_spec_t client = {
        .name = "docker client", .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature",
        .purpose = "clientAuth", .from = now - DAY, .until = now + 90 * DAY,
    };
    authority.name = "Another daemon CA";
    REQUIRE(chain_make(&docker_client, &client, &ca) && chain_make(&other_ca, &authority, NULL));
    pem_text(docker_files[0], sizeof docker_files[0], ca.cert, NULL, false);
    pem_text(docker_files[1], sizeof docker_files[1], docker_client.cert, NULL, false);
    pem_text(docker_files[2], sizeof docker_files[2], NULL, docker_client.key, false);

    char dir[] = "/tmp/sumios-svc-XXXXXX", cert[64], key[64], issuer[64];
    REQUIRE(mkdtemp(dir));
    snprintf(cert, sizeof cert, "%s/leaf.pem", dir);
    snprintf(key, sizeof key, "%s/leaf.key", dir);
    snprintf(issuer, sizeof issuer, "%s/ca.pem", dir);
    REQUIRE(chain_write(&leaf, cert, key) && chain_write(&ca, issuer, NULL));
    start_server(cert, key, issuer);
    unlink(cert);
    unlink(key);
    unlink(issuer);
    rmdir(dir);
    static const char *const names[] = {"api.open-meteo.com", "mirror.example.test", "api.github.com"};
    for (size_t i = 0; i < 3; ++i)
        svc_posix_route(names[i], 443, server_port);
    svc_posix_route("ftp.example.test", 21, server_port);

    md5_vectors();
    urls();
    downloads();
    fetches();
    streams();
    weather();
    turns();
    limits();
    printf("connections made %u\n", svc_posix_connections());

    kill(server_pid, SIGTERM);
    waitpid(server_pid, NULL, 0);
    chain_free(&ca);
    chain_free(&leaf);
    chain_free(&docker_client);
    chain_free(&other_ca);
    if (!test_failures)
        puts("services on fibers pass");
    TEST_END();
}
