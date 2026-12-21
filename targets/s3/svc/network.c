/* The release seam (components/system/src/direct/network.c) on fibers.
 * Same signatures and results, so the direct services compile unchanged. */
#include "direct.h"
#include "md5.h"
#include "room.h"
#include "svc.h"
#include "../vault.h"

enum { BODY_MAX = 2097152 };

uint32_t transfer_nonce(void)
{
    uint32_t n;
    svc_random(&n, sizeof n);
    return n;
}

static void hex(char *dest, const uint8_t *raw, size_t n)
{
    const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        *dest++ = digits[raw[i] >> 4];
        *dest++ = digits[raw[i] & 15];
    }
    *dest = 0;
}

/* Subsonic: token = md5(password + salt), salt = 24 hex digits. */
bool subsonic_token(const char *password, char salt[25], char token[33])
{
    uint8_t bytes[16];
    svc_random(bytes, 12);
    hex(salt, bytes, 12);
    svc_md5_t m;
    svc_md5_begin(&m);
    svc_md5_add(&m, password, strlen(password));
    svc_md5_add(&m, salt, 24);
    svc_md5_end(&m, bytes);
    hex(token, bytes, 16);
    vault_wipe(&m, sizeof m);
    vault_wipe(bytes, sizeof bytes);
    return true;
}

/* Docker's CA, client certificate and key, as the app stores them in
 * PEM, decoded in place to DER, in a lease on the page the open app lends
 * (room.h) for the length of the request. */
typedef struct {
    uint8_t pem[3][3072];
} docker_t;

static int docker_identity(const direct_t *d, docker_t *docker, svc_identity_t *id)
{
    static const char *const kinds[3] = {"ca", "crt", "key"};
    int der[3];
    for (unsigned i = 0; i < 3; ++i) {
        char file[24];
        snprintf(file, sizeof file, "dock%d.%s", d->index + 1, kinds[i]);
        int n = profile_load(file, (char *)docker->pem[i], sizeof docker->pem[i]);
        if (n < 0)
            return OS_UNCONFIGURED;
        /* An encrypted key, or PEM that does not decode, fails like a refused handshake. */
        size_t size = (size_t)n < sizeof docker->pem[i] ? (size_t)n : sizeof docker->pem[i];
        der[i] = tls_pem(docker->pem[i], size, i < 2 ? "CERTIFICATE" : NULL);
        if (der[i] <= 0)
            return OS_FAILED_REQUEST;
    }
    *id = (svc_identity_t){.ca = docker->pem[0], .ca_size = (size_t)der[0],
                           .cert = docker->pem[1], .cert_size = (size_t)der[1],
                           .key = docker->pem[2], .key_size = (size_t)der[2]};
    return 0;
}

/* No redirects, so a request carrying a token never leaves its host.
 * Parse while reading instead of storing a whole reply. */
int fetch_url(direct_t *d, const char *url, bool post, sink_t *sink, void *ctx)
{
    if (interrupted() || strncmp(url, "https://", 8))
        return OS_DENIED;
    svc_identity_t identity, *mutual = NULL;
    docker_t *docker = NULL;
    if (eq(d->app, "docker")) {
        /* Only the server's own CA is trusted, and this side shows its certificate. */
        docker = svc_room_borrow(sizeof *docker);
        if (!docker)
            return OS_FAILED_REQUEST;
        int e = docker_identity(d, docker, &identity);
        if (e) {
            vault_wipe(docker, sizeof *docker);
            svc_room_return(docker);
            return e;
        }
        mutual = &identity;
    }
    char auth[280];
    const char *fields[2] = {NULL, NULL};
    if (eq(d->app, "github") && *field(d, "token")) {
        snprintf(auth, sizeof auth, "Authorization: Bearer %.256s", field(d, "token"));
        fields[0] = auth;
    }
    svc_request_t rq = {.post = post, .url = url, .fields = fields, .timeout = 8500,
                        .stop = interrupted, .identity = mutual};
    svc_http_t h;
    int r = OS_FAILED_REQUEST;
    int e = svc_http_open(&h, &rq);
    vault_wipe(auth, sizeof auth);
    if (e || interrupted())
        goto end;
    if (h.status == 401 || h.status == 403) {
        r = OS_DENIED;
        goto end;
    }
    if (h.status == 409 || h.status == 404) {
        r = OS_CHANGED;
        goto end;
    }
    if (h.status < 200 || h.status >= 300)
        goto end;
    if (h.status == 204 || !sink) {
        r = 0;
        goto end;
    }
    if (h.length > BODY_MAX) {
        r = OS_TOO_LARGE;
        goto end;
    }
    int total = 0;
    while (!interrupted()) {
        uint8_t buf[1024];
        int got = svc_http_read(&h, buf, sizeof buf);
        if (got < 0)
            break;
        if (!got) {
            r = 0;
            break;
        }
        total += got;
        if (total > BODY_MAX) {
            r = OS_TOO_LARGE;
            break;
        }
        if (!sink(ctx, buf, (size_t)got))
            break;
    }
end:
    svc_http_close(&h);
    if (docker) {
        vault_wipe(docker, sizeof *docker);
        svc_room_return(docker);
    }
    return r;
}

/* The streams open now and the fiber that opened each. A fiber's first
 * stream takes the room's static connection, waiting in its line. A
 * second one at once (FTP's data beside its control connection) is a
 * lease on the lent app page instead: the room refuses a holder a second
 * static connection, and with no page lent the stream fails at once. The
 * release services close every stream they open, on every path. */
enum { STREAMS = SVC_TASKS * 2 };
static struct {
    const s3_fiber_t *fiber;
    stream_t *stream;
    bool lent;
} streams[STREAMS];

static bool ended(const s3_fiber_t *f)
{
    return f->state == S3_FIBER_DONE || f->state == S3_FIBER_BROKEN || f->state == S3_FIBER_IDLE;
}

/* A connection in a lease, set up as the room sets up its own. */
static stream_t *lent_connection(void)
{
    svc_conn_t *c = svc_room_borrow(sizeof *c);
    if (!c)
        return NULL;
    memset(c, 0, sizeof *c);
    c->used = true;
    c->tcp = -1;
    c->timeout = 9000;
    return c;
}

static void release(stream_t *c, bool lent)
{
    svc_conn_give(c);
    if (lent)
        svc_room_return(c);
}

stream_t *stream_open(const char *host, int port, bool tls)
{
    if (interrupted() || port <= 0 || port > 65535)
        return NULL;
    const s3_fiber_t *self = s3_fiber_self();
    unsigned slot = STREAMS;
    bool second = false;
    for (unsigned i = 0; i < STREAMS; ++i) {
        /* What an ended fiber left open went back to the room with it. */
        if (streams[i].fiber && ended(streams[i].fiber))
            streams[i].fiber = NULL;
        if (!streams[i].fiber && slot == STREAMS)
            slot = i;
        else if (streams[i].fiber && streams[i].fiber == self)
            second = true;
    }
    if (self && slot == STREAMS)
        return NULL;
    stream_t *c = second ? lent_connection() : svc_conn_take();
    if (!c)
        return NULL;
    c->stop = interrupted;
    if (svc_conn_open(c, host, (uint16_t)port, tls)) {
        release(c, second);
        return NULL;
    }
    /* Outside a fiber nothing can open a second one. */
    if (!self)
        return c;
    streams[slot].fiber = self;
    streams[slot].stream = c;
    streams[slot].lent = second;
    return c;
}

/* AUTH TLS after the FTP greeting. No other plaintext command is sent. */
bool stream_secure(stream_t *c)
{
    return !interrupted() && !svc_conn_secure(c);
}

int stream_read(stream_t *c, void *data, size_t n)
{
    if (interrupted())
        return -1;
    int got = svc_conn_read(c, data, n);
    return got < 0 ? -1 : got;
}

bool stream_write(stream_t *c, const void *data, size_t n)
{
    return !interrupted() && !svc_conn_write(c, data, n);
}

/* FTPS servers distinguish close_notify from a truncated upload. */
void stream_close(stream_t *c)
{
    if (!c)
        return;
    for (unsigned i = 0; i < STREAMS; ++i)
        if (streams[i].fiber && streams[i].stream == c) {
            streams[i].fiber = NULL;
            release(c, streams[i].lent);
            return;
        }
    svc_conn_give(c);
}
