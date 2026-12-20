/* A single bounded exec channel. Never try credentials before matching the
 * configured OpenSSH SHA256 fingerprint. No agent, forwarding, or local shell. */
#include "direct.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <libssh/libssh.h>

static bool verified(ssh_session s, const char *pin)
{
    ssh_key key = NULL;
    unsigned char *hash = NULL;
    size_t n = 0;
    bool ok = false;
    if (ssh_get_server_publickey(s, &key) == SSH_OK &&
        ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &n) == SSH_OK) {
        char *fp = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, n);
        ok = eq(fp, pin);
        if (fp)
            ssh_string_free_char(fp);
        ssh_clean_pubkey_hash(&hash);
    }
    if (key)
        ssh_key_free(key);
    return ok;
}
int ssh_request(direct_t *d)
{
    if (!op(d, "exec") || !*d->input || strlen(d->input) > 512 || strpbrk(d->input, "\r\n"))
        return OS_DENIED;
    static bool initialized;
    if (!initialized) {
        /* libssh expands its default known-hosts paths during connect even
         * with config loading off. ESP-IDF has no POSIX user directory. */
        if (!getenv("HOME") && setenv("HOME", "/", 0))
            return OS_FAILED_REQUEST;
        if (ssh_init() != SSH_OK)
            return OS_FAILED_REQUEST;
        initialized = true;
    }
    ssh_session s = ssh_new();
    if (!s)
        return OS_FAILED_REQUEST;
    int r = OS_FAILED_REQUEST;
    ssh_channel ch = NULL;
    unsigned port = *field(d, "port") ? (unsigned)number(field(d, "port"), 65535) : 22;
    long seconds = 9;
    bool config = false;
    if (ssh_options_set(s, SSH_OPTIONS_PROCESS_CONFIG, &config) != SSH_OK ||
        ssh_options_set(s, SSH_OPTIONS_HOST, field(d, "host")) != SSH_OK ||
        ssh_options_set(s, SSH_OPTIONS_PORT, &port) != SSH_OK ||
        ssh_options_set(s, SSH_OPTIONS_USER, field(d, "user")) != SSH_OK ||
        ssh_options_set(s, SSH_OPTIONS_TIMEOUT, &seconds) != SSH_OK || ssh_connect(s) != SSH_OK ||
        interrupted())
        goto done;
    if (!verified(s, field(d, "pin")) ||
        ssh_userauth_password(s, NULL, field(d, "password")) != SSH_AUTH_SUCCESS) {
        r = OS_DENIED;
        goto done;
    }
    ch = ssh_channel_new(s);
    if (!ch || ssh_channel_open_session(ch) != SSH_OK || interrupted() ||
        ssh_channel_request_exec(ch, d->input) != SSH_OK)
        goto done;
    ssh_channel_send_eof(ch);
    while (!interrupted()) {
        bool received = false;
        for (int stream = 0; stream < 2; stream++) {
            if (d->used == d->limit) {
                r = 0;
                goto done;
            }
            int n = ssh_channel_read_nonblocking(ch, d->out + d->used, d->limit - d->used, stream);
            if (n < 0 && n != SSH_AGAIN && n != SSH_EOF)
                goto done;
            if (n > 0) {
                d->used += n;
                received = true;
            }
        }
        if (!received) {
            if (ssh_channel_is_eof(ch) || !ssh_channel_is_open(ch)) {
                r = 0;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
done:
    if (ch) {
        ssh_channel_close(ch);
        ssh_channel_free(ch);
    }
    ssh_disconnect(s);
    ssh_free(s);
    d->out[d->used] = 0;
    clip(d->out, d->limit + 1, d->out, true);
    d->used = strlen(d->out);
    return r;
}
