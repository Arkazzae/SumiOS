/* The release seam (components/system/src/direct/network.c) on fibers.
 * Same signatures and results, so the direct services compile unchanged. */
#include "direct.h"
#include "md5.h"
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
 * PEM, decoded in place to DER. One Docker request at a time. */
static struct {
    bool used;
    uint8_t pem[3][3072];
} docker;

static int docker_identity(const direct_t *d, svc_identity_t *id)
{
    static const char *const kinds[3] = {"ca", "crt", "key"};
    int der[3];
    for (unsigned i = 0; i < 3; ++i) {
        char file[24];
        snprintf(file, sizeof file, "dock%d.%s", d->index + 1, kinds[i]);
        int n = profile_load(file, (char *)docker.pem[i], sizeof docker.pem[i]);
        if (n < 0)
            return OS_UNCONFIGURED;
        /* An encrypted key, or PEM that does not decode, fails like a refused handshake. */
        size_t size = (size_t)n < sizeof docker.pem[i] ? (size_t)n : sizeof docker.pem[i];
        der[i] = tls_pem(docker.pem[i], size, i < 2 ? "CERTIFICATE" : NULL);
        if (der[i] <= 0)
            return OS_FAILED_REQUEST;
    }
    *id = (svc_identity_t){.ca = docker.pem[0], .ca_size = (size_t)der[0],
                           .cert = docker.pem[1], .cert_size = (size_t)der[1],
                           .key = docker.pem[2], .key_size = (size_t)der[2]};
    return 0;
}

/* No redirects, so a request carrying a token never leaves its host.
 * Parse while reading instead of storing a whole reply. */
int fetch_url(direct_t *d, const char *url, bool post, sink_t *sink, void *ctx)
{
    if (interrupted() || strncmp(url, "https://", 8))
        return OS_DENIED;
    svc_identity_t identity, *mutual = NULL;
    if (eq(d->app, "docker")) {
        /* Only the server's own CA is trusted, and this side shows its certificate. */
        if (docker.used)
            return OS_FAILED_REQUEST;
        docker.used = true;
        int e = docker_identity(d, &identity);
        if (e) {
            vault_wipe(&docker, sizeof docker);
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
    if (mutual)
        vault_wipe(&docker, sizeof docker);
    return r;
}

stream_t *stream_open(const char *host, int port, bool tls)
{
    if (interrupted() || port <= 0 || port > 65535)
        return NULL;
    stream_t *c = svc_conn_take();
    if (!c)
        return NULL;
    c->stop = interrupted;
    if (svc_conn_open(c, host, (uint16_t)port, tls)) {
        svc_conn_give(c);
        return NULL;
    }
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
    svc_conn_give(c);
}
