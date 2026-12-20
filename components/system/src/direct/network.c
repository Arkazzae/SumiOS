#include "../album_jpeg.h"
#include "direct.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_random.h"
#include "esp_rom_md5.h"
#include "esp_tls.h"
#include "mbedtls/ssl.h"
#include "system/play.h"

uint32_t transfer_nonce(void)
{
    return esp_random();
}
bool decode_cover(const uint8_t *bytes, size_t n, void *pixels)
{
    uint16_t *p = pixels;
    if (!album_jpeg(bytes, n, p))
        return false;
    /* Expand the existing 76-pixel decoder's result in place, backwards. */
    for (int y = 95; y >= 0; y--)
        for (int x = 95; x >= 0; x--)
            p[y * 96 + x] = p[(y * OS_ALBUM_SIZE / 96) * OS_ALBUM_SIZE + x * OS_ALBUM_SIZE / 96];
    return true;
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
bool subsonic_token(const char *password, char salt[25], char token[33])
{
    uint8_t bytes[16];
    esp_fill_random(bytes, 12);
    hex(salt, bytes, 12);
    md5_context_t ctx;
    esp_rom_md5_init(&ctx);
    esp_rom_md5_update(&ctx, password, strlen(password));
    esp_rom_md5_update(&ctx, salt, 24);
    esp_rom_md5_final(bytes, &ctx);
    hex(token, bytes, 16);
    erase_bytes(&ctx, sizeof ctx);
    return true;
}
int music_command(const char *action, const os_track_t *tracks, int count, int first, direct_t *d)
{
    if (tracks)
        return play_nami(tracks, count, first) ? 0 : OS_FAILED_REQUEST;
    play_facts_t state = {0};
    play_facts(&state);
    if (!eq(state.owner, "nami"))
        return eq(action, "state") ? 0 : OS_CHANGED;
    if (eq(action, "state")) {
        clip(state.title, sizeof state.title, state.title, false);
        put(d, "%u\t%u\t%u\t%u\t%s", state.state, state.track, (unsigned)state.seconds,
            (unsigned)state.length, state.title);
    } else if (eq(action, "stop"))
        play_stop();
    else if (eq(action, "prev") || eq(action, "next"))
        play_step(eq(action, "next") ? 1 : -1);
    else
        play_pause(eq(action, "pause"));
    return 0;
}

/* Disable redirects on requests carrying authentication. Parse while reading
 * instead of storing a whole repository, album or feed on the ESP32. */
int fetch_url(direct_t *d, const char *url, bool post, sink_t *sink, void *ctx)
{
    if (interrupted() || strncmp(url, "https://", 8))
        return OS_DENIED;
    struct pem {
        char ca[3072], cert[3072], key[3072];
    } *pem = NULL;
    esp_http_client_config_t cfg = {.url = url,
                                    .method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET,
                                    .timeout_ms = 8500,
                                    .user_agent = "SumiOS",
                                    .disable_auto_redirect = true,
                                    .buffer_size = 1536,
                                    .buffer_size_tx = 1024,
                                    .crt_bundle_attach = esp_crt_bundle_attach};
    int r = OS_FAILED_REQUEST;
    esp_http_client_handle_t c = NULL;
    if (eq(d->app, "docker")) {
        pem = calloc(1, sizeof *pem);
        if (!pem)
            return r;
        char file[24];
        r = OS_UNCONFIGURED;
        snprintf(file, sizeof file, "dock%d.ca", d->index + 1);
        if (profile_load(file, pem->ca, sizeof pem->ca) < 0)
            goto end;
        snprintf(file, sizeof file, "dock%d.crt", d->index + 1);
        if (profile_load(file, pem->cert, sizeof pem->cert) < 0)
            goto end;
        snprintf(file, sizeof file, "dock%d.key", d->index + 1);
        if (profile_load(file, pem->key, sizeof pem->key) < 0)
            goto end;
        cfg.crt_bundle_attach = NULL;
        cfg.cert_pem = pem->ca;
        cfg.client_cert_pem = pem->cert;
        cfg.client_key_pem = pem->key;
    }
    r = OS_FAILED_REQUEST;
    c = esp_http_client_init(&cfg);
    if (!c)
        goto end;
    if (eq(d->app, "github") && *field(d, "token")) {
        char auth[280];
        snprintf(auth, sizeof auth, "Bearer %.256s", field(d, "token"));
        bool ok = esp_http_client_set_header(c, "Authorization", auth) == ESP_OK;
        erase_bytes(auth, sizeof auth);
        if (!ok)
            goto end;
    }
    if (esp_http_client_open(c, 0) != ESP_OK || interrupted())
        goto end;
    int64_t n = esp_http_client_fetch_headers(c);
    if (n < 0)
        goto end;
    int status = esp_http_client_get_status_code(c);
    if (status == 401 || status == 403) {
        r = OS_DENIED;
        goto end;
    }
    if (status == 409 || status == 404) {
        r = OS_CHANGED;
        goto end;
    }
    if (status < 200 || status >= 300)
        goto end;
    if (status == 204 || !sink) {
        r = 0;
        goto end;
    }
    if (n > 2097152) {
        r = OS_TOO_LARGE;
        goto end;
    }
    int total = 0;
    while (!interrupted()) {
        uint8_t buf[1024];
        int got = esp_http_client_read(c, (char *)buf, sizeof buf);
        if (got < 0)
            break;
        if (!got) {
            if (esp_http_client_is_complete_data_received(c))
                r = 0;
            break;
        }
        total += got;
        if (total > 2097152) {
            r = OS_TOO_LARGE;
            break;
        }
        if (!sink(ctx, buf, got))
            break;
    }
end:
    if (c)
        esp_http_client_cleanup(c);
    if (pem) {
        erase_bytes(pem, sizeof *pem);
        free(pem);
    }
    return r;
}

struct channel {
    const char *host;
    int port;
    esp_tls_t *tls;
    bool secure;
    uint8_t buffer[512];
    int used, at;
};
stream_t *stream_open(const char *host, int port, bool tls)
{
    stream_t *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->host = host;
    c->port = port;
    c->tls = esp_tls_init();
    esp_tls_cfg_t cfg = {
        .timeout_ms = 9000, .is_plain_tcp = !tls, .crt_bundle_attach = esp_crt_bundle_attach};
    if (c->tls && !interrupted() &&
        esp_tls_conn_new_sync(host, strlen(host), port, &cfg, c->tls) == 1) {
        c->secure = tls;
        return c;
    }
    stream_close(c);
    return NULL;
}
bool stream_secure(stream_t *c)
{
    /* AUTH TLS after the FTP greeting. No other plaintext command is sent. */
    if (c->used != c->at || interrupted())
        return false;
    esp_tls_cfg_t cfg = {.timeout_ms = 9000, .crt_bundle_attach = esp_crt_bundle_attach};
    c->secure = esp_tls_set_conn_state(c->tls, ESP_TLS_CONNECTING) == ESP_OK &&
                esp_tls_conn_new_sync(c->host, strlen(c->host), c->port, &cfg, c->tls) == 1;
    return c->secure;
}
int stream_read(stream_t *c, void *data, size_t n)
{
    if (interrupted())
        return -1;
    if (c->at < c->used) {
        if (n > (size_t)(c->used - c->at))
            n = c->used - c->at;
        memcpy(data, c->buffer + c->at, n);
        c->at += n;
        return (int)n;
    }
    if (n >= sizeof c->buffer)
        return esp_tls_conn_read(c->tls, data, n);
    c->at = 0;
    c->used = esp_tls_conn_read(c->tls, c->buffer, sizeof c->buffer);
    if (c->used <= 0)
        return c->used;
    return stream_read(c, data, n);
}
bool stream_write(stream_t *c, const void *data, size_t n)
{
    const char *p = data;
    while (n && !interrupted()) {
        int sent = esp_tls_conn_write(c->tls, p, n);
        if (sent <= 0)
            return false;
        n -= sent;
        p += sent;
    }
    return n == 0;
}
void stream_close(stream_t *c)
{
    if (!c)
        return;
    /* FTPS servers distinguish close_notify from a truncated upload. */
    if (c->secure)
        mbedtls_ssl_close_notify(esp_tls_get_ssl_context(c->tls));
    if (c->tls)
        esp_tls_conn_destroy(c->tls);
    erase_bytes(c, sizeof *c);
    free(c);
}
