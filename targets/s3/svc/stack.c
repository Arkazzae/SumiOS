/* transport.h on the native IPv4 stack. Every call returns at once. The
 * scheduler's turn (svc_stack_step) advances lookups and closes, so a
 * fiber only ever reads state that the last ip_input left behind. */
#include <limits.h>
#include <string.h>
#include "stack.h"
#include "transport.h"

typedef enum {
    FREE,    /* unused */
    LOOKUP,  /* the resolver is working on the name */
    OPEN,    /* the TCP connection belongs to the caller */
    FAILED,  /* the caller still holds the handle, error is set */
    CLOSING, /* released by the caller, the FIN exchange goes on */
} phase_t;

typedef struct {
    ip_tcp_t tcp;
    dns_query_t query;
    uint16_t port;
    uint8_t phase;
    bool connected; /* ESTABLISHED was seen, so a reset is SVC_TCP_RESET */
    int8_t error;
    uint32_t closed; /* when the caller let go, for CLOSING */
    uint32_t heard;  /* the peer's sequence number then */
} handle_t;

static struct {
    ip_stack_t *ip;
    dns_t *dns;
    ip_link_t *link, *tunnel;
    uint32_t now;
    handle_t handles[SVC_STACK_HANDLES];
} st;

/* The handles' buffers. Those of a FREE handle are not touched. */
static struct {
    uint8_t rx[SVC_STACK_RX], tx[SVC_STACK_TX];
} buffers[SVC_STACK_HANDLES];

#ifdef S3_IDLE_TEST
#include "../tests/idle.h"
__attribute__((constructor)) static void idle_at_start(void) { s3_idle(buffers, sizeof buffers); }
#else
#define s3_idle(at, size) ((void)0)
#define s3_busy(at, size) ((void)0)
#endif

/* Zero disables a TCP deadline, so a time that wraps to zero moves on by 1 ms. */
static uint32_t later(uint32_t ms)
{
    uint32_t at = st.now + ms;
    return at ? at : 1;
}

static void release(handle_t *h)
{
    if (h->phase == LOOKUP)
        dns_cancel(&h->query);
    if (h->tcp.state != IP_TCP_FREE && h->tcp.state != IP_TCP_CLOSED)
        ip_tcp_abort(st.ip, &h->tcp);
    ip_tcp_release(&h->tcp);
    h->phase = FREE;
    s3_idle(&buffers[h - st.handles], sizeof buffers[0]);
}

void svc_stack_drop(void)
{
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i)
        if (st.handles[i].phase != FREE)
            release(&st.handles[i]);
}

void svc_stack_bind(ip_stack_t *ip, dns_t *dns, ip_link_t *link)
{
    svc_stack_drop();
    st.ip = ip;
    st.dns = dns;
    st.link = ip ? link : NULL;
    st.tunnel = NULL;
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i) {
        ip_tcp_init(&st.handles[i].tcp, buffers[i].rx, sizeof buffers[i].rx, buffers[i].tx,
                    sizeof buffers[i].tx);
    }
}

void svc_stack_tunnel(ip_link_t *link)
{
    st.tunnel = link;
}

bool svc_stack_online(void)
{
    const ip_link_t *l = st.link;
    return st.ip && st.dns && l && l->up && !l->private && l->address && l->gateway;
}

/* Note ESTABLISHED as soon as the stack reaches it. The connect deadline
 * only covers the handshake. */
static void observe(handle_t *h)
{
    if (h->phase == OPEN && !h->connected && h->tcp.state >= IP_TCP_ESTABLISHED) {
        h->connected = true;
        ip_tcp_deadline(&h->tcp, 0);
    }
}

/* transport.h separates a failed connect from a reset after it. A
 * connection can reach ESTABLISHED and fail within one ip_input, so an
 * acknowledged SYN (SND.UNA past ISS) also counts as connected. */
static int failure(const handle_t *h, int error)
{
    if (error == IP_EFULL)
        return SVC_TCP_NO_ROOM;
    if (!h->connected && h->tcp.una == h->tcp.iss)
        return error == IP_EREFUSED || error == IP_ERESET || error == IP_EUNREACH ? SVC_TCP_REFUSED
                                                                                 : SVC_TCP_FAILED;
    return error == IP_ERESET ? SVC_TCP_RESET : SVC_TCP_FAILED;
}

static void fail(handle_t *h, int error)
{
    h->phase = FAILED;
    h->error = (int8_t)error;
}

static void begin(handle_t *h, uint32_t address)
{
    /* The link may have gone since the lookup began. */
    if (!svc_stack_online())
        return fail(h, SVC_TCP_REFUSED);
    int e = ip_tcp_connect(st.ip, &h->tcp, address, h->port);
    if (e != IP_OK)
        return fail(h, failure(h, e));
    /* A dotted address on another link's subnet routes on-link there.
     * Only the service link or the VPN tunnel may carry the connection. */
    if (h->tcp.link != st.link && (!st.tunnel || h->tcp.link != st.tunnel)) {
        ip_tcp_abort(st.ip, &h->tcp);
        ip_tcp_release(&h->tcp);
        return fail(h, SVC_TCP_REFUSED);
    }
    ip_tcp_nodelay(&h->tcp, true);
    ip_tcp_deadline(&h->tcp, later(SVC_STACK_CONNECT));
    h->phase = OPEN;
}

int svc_tcp_open(const char *host, uint16_t port)
{
    if (!port || !svc_stack_online())
        return SVC_TCP_REFUSED;
    handle_t *h = NULL;
    for (unsigned i = 0; i < SVC_STACK_HANDLES && !h; ++i)
        if (st.handles[i].phase == FREE)
            h = &st.handles[i];
    /* A new connection wins over the oldest one still finishing its FIN
     * exchange: the caller already let that one go. */
    handle_t *oldest = NULL;
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i) {
        handle_t *c = &st.handles[i];
        if (c->phase == CLOSING && (!oldest || (int32_t)(c->closed - oldest->closed) < 0))
            oldest = c;
    }
    if (!h)
        h = oldest;
    if (!h)
        return SVC_TCP_NO_ROOM;
    if (h->phase == CLOSING)
        release(h);
    h->port = port;
    h->connected = false;
    h->error = 0;
    s3_busy(&buffers[h - st.handles], sizeof buffers[0]);
    h->phase = LOOKUP;
    /* A dotted address or a cached name answers at once. */
    int e = dns_resolve(st.dns, &h->query, host, st.now);
    if (e == IP_OK)
        begin(h, h->query.address);
    else if (e != IP_AGAIN)
        fail(h, SVC_TCP_NO_NAME);
    return (int)(h - st.handles);
}

static handle_t *held(int handle)
{
    if (handle < 0 || handle >= SVC_STACK_HANDLES)
        return NULL;
    handle_t *h = &st.handles[handle];
    return h->phase == LOOKUP || h->phase == OPEN || h->phase == FAILED ? h : NULL;
}

int svc_tcp_status(int handle)
{
    handle_t *h = held(handle);
    if (!h)
        return SVC_TCP_FAILED;
    if (h->phase == FAILED)
        return h->error;
    observe(h);
    if (h->phase == LOOKUP || h->tcp.state == IP_TCP_SYN_SENT)
        return 0;
    if (h->tcp.state == IP_TCP_CLOSED)
        return failure(h, ip_tcp_error(&h->tcp));
    unsigned e = ip_tcp_events(&h->tcp);
    int flags = SVC_TCP_CONNECTED;
    if (e & (IP_TCP_READABLE | IP_TCP_EOF))
        flags |= SVC_TCP_READABLE;
    if (e & IP_TCP_WRITABLE)
        flags |= SVC_TCP_WRITABLE;
    return flags;
}

int svc_tcp_send(int handle, const void *data, size_t size)
{
    int status = svc_tcp_status(handle);
    if (status <= 0)
        return status;
    if (size > INT_MAX)
        size = INT_MAX;
    return (int)ip_tcp_write(&st.handles[handle].tcp, data, size);
}

int svc_tcp_recv(int handle, void *data, size_t size)
{
    int status = svc_tcp_status(handle);
    if (status <= 0)
        return status;
    ip_tcp_t *c = &st.handles[handle].tcp;
    if (size > INT_MAX)
        size = INT_MAX;
    size_t n = ip_tcp_read(c, data, size);
    if (n)
        return (int)n;
    return ip_tcp_events(c) & IP_TCP_EOF ? SVC_TCP_END : 0;
}

void svc_tcp_close(int handle)
{
    handle_t *h = held(handle);
    if (!h)
        return;
    ip_tcp_state_t s = ip_tcp_state(&h->tcp);
    if (h->phase != OPEN || s == IP_TCP_SYN_SENT || s == IP_TCP_CLOSED) {
        release(h);
        return;
    }
    /* FIN after the queued bytes. A peer that never answers is cut off. */
    ip_tcp_close(&h->tcp);
    ip_tcp_deadline(&h->tcp, later(SVC_STACK_LINGER));
    h->closed = st.now;
    h->heard = h->tcp.rcv;
    h->phase = CLOSING;
}

void svc_sockets_forget(const void *memory, size_t size)
{
    if (st.ip)
        ip_udp_forget(st.ip, memory, size);
}

void svc_stack_step(uint32_t now)
{
    st.now = now;
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i) {
        handle_t *h = &st.handles[i];
        if (h->phase == LOOKUP) {
            int e = dns_step(&h->query, now);
            if (e == IP_OK)
                begin(h, h->query.address);
            else if (e != IP_AGAIN)
                fail(h, SVC_TCP_NO_NAME);
        } else if (h->phase == OPEN) {
            observe(h);
        } else if (h->phase == CLOSING) {
            /* A peer that goes on sending, as a radio station does, is
             * reset (RFC 1122 4.2.2.13). Nobody reads it, and it crowds
             * out the next lookup. Not before it has all of ours. */
            bool talks = h->tcp.state == IP_TCP_FIN_WAIT_2 && h->tcp.rcv - h->heard > SVC_STACK_TAIL;
            if (talks || h->tcp.state == IP_TCP_CLOSED)
                release(h);
        }
    }
}

unsigned svc_stack_busy(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i)
        n += st.handles[i].phase != FREE;
    return n;
}
