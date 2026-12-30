/* The release SSH service on the
 * native client in ../ssh: one bounded exec channel, the configured
 * OpenSSH SHA256 pin checked before any credential, no agent, forwarding
 * or shell. Same checks, results and answer, and a login with a key: an
 * account that names one never sends its password.
 *
 * The connection is the room's, through stream_open, so the release's
 * 9 s per wait and the job's cancel apply. Once the command runs its
 * output is awaited until the job's time is up, as the release polls.
 * The client's state, about 7 KiB with its packet buffers, is a lease on
 * the page the open app lends; with none the request fails at once. */
#include "direct.h"
#include "room.h"
#include "settings.h"
#include "svc.h"
#include "../fiber.h"
#include "../ssh/key.h"
#include "../ssh/ssh.h"
#include "../vault.h"

enum { SSH_POLL = 1000 }; /* ms between checks of the job's time while output is awaited */

typedef struct {
    stream_t *stream;
    const ssh_job_t *job;
} link_t;

static int link_read(void *context, void *data, size_t size)
{
    link_t *l = context;
    if (!l->job->running)
        return stream_read(l->stream, data, size);
    l->stream->timeout = SSH_POLL;
    for (;;) {
        int got = svc_conn_read(l->stream, data, size);
        if (got != SVC_TIMEOUT || interrupted())
            return got < 0 ? -1 : got;
    }
}

static bool link_write(void *context, const void *data, size_t size)
{
    return stream_write(((link_t *)context)->stream, data, size);
}

static bool link_yield(void *context)
{
    (void)context;
    return !interrupted() && s3_fiber_yield();
}

int ssh_request(direct_t *d)
{
    if (!op(d, "exec") || !*d->input || strlen(d->input) > 512 || strpbrk(d->input, "\r\n"))
        return OS_DENIED;
    int r = OS_FAILED_REQUEST;
    struct {
        ssh_t client;
        uint8_t key[SSH_KEY];
    } *s = svc_room_borrow(sizeof *s);
    if (!s)
        return r;
    /* Without its key the account is as good as refused: the form helps,
     * and the password is no way around it. */
    const char *name = field(d, "key");
    if (*name) {
        uint8_t public[32];
        unsigned slot = ssh_key_named(name, public);
        if (!slot || !accounts_ssh_load(slot, public, s->key)) {
            svc_room_return(s);
            return OS_DENIED;
        }
    }
    int port = *field(d, "port") ? number(field(d, "port"), 65535) : 22;
    stream_t *c = stream_open(field(d, "host"), port, false);
    if (c && !interrupted()) {
        ssh_job_t job = {.user = field(d, "user"),
                         .password = field(d, "password"),
                         .key = *name ? s->key : NULL,
                         .pin = field(d, "pin"),
                         .command = d->input,
                         .out = d->out + d->used,
                         .limit = d->limit - d->used};
        link_t l = {c, &job};
        ssh_io_t io = {link_read, link_write, link_yield, svc_random, &l};
        int result = ssh_run(&s->client, &io, &job);
        d->used += job.used;
        r = result == SSH_OK ? 0 : result == SSH_DENIED ? OS_DENIED : OS_FAILED_REQUEST;
    }
    vault_wipe(s->key, sizeof s->key);
    if (c)
        stream_close(c);
    svc_room_return(s);
    d->out[d->used] = 0;
    clip(d->out, d->limit + 1, d->out, true);
    d->used = strlen(d->out);
    return r;
}
