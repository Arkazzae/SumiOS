/* The lockstep clock of lockstep.h: a table in shared memory that server
 * processes write and the client reads. Every change bumps a generation
 * count after it, so the client takes a reading only when no change fell
 * inside it. */
#include "lockstep.h"
#include <netinet/in.h>
#include <netinet/tcp.h>
#ifdef __APPLE__
#include <netinet/tcp_fsm.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include "svc_posix.h"

enum { WORKERS = 64, CONNS = 128, LISTENS = 8, FDS = 1024 };
/* More than the client reads in one step, less than any host's socket
 * holds. */
enum { PLENTY = 65536 };
enum { FREE, BUSY, WAITING, PACED };
enum { NONE, OPEN, CLOSED };

typedef struct {
    volatile int state, listens;
    volatile uint32_t until;
    volatile uint16_t listening[LISTENS]; /* ports of the listeners it polls */
} worker_t;

typedef struct {
    volatile int state, out; /* out: the server waits for room to write */
    volatile uint32_t seq;  /* counts what the servers accepted */
    volatile uint16_t port; /* the client's */
    volatile uint64_t rx, tx;
} conn_t;

typedef struct {
    volatile uint32_t gen, now, seq;
    worker_t workers[WORKERS];
    conn_t conns[CONNS];
} table_t;

static table_t *t;
static int me = -1;
static int conn_of[FDS]; /* this process's sockets: conns index + 1 */

static void bump(void)
{
    __atomic_add_fetch(&t->gen, 1, __ATOMIC_SEQ_CST);
}

static void store(volatile int *at, int v)
{
    __atomic_store_n(at, v, __ATOMIC_SEQ_CST);
    bump();
}

static conn_t *conn(int fd)
{
    return fd >= 0 && fd < FDS && conn_of[fd] ? &t->conns[conn_of[fd] - 1] : NULL;
}

static uint32_t accepted(void)
{
    return __atomic_load_n(&t->seq, __ATOMIC_SEQ_CST);
}

void lockstep_init(void)
{
    t = mmap(NULL, sizeof *t, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (t == MAP_FAILED) {
        perror("lockstep");
        exit(EXIT_FAILURE);
    }
    svc_posix_stamp = accepted;
}

void lockstep_set_now(uint32_t ms)
{
    __atomic_store_n(&t->now, ms, __ATOMIC_SEQ_CST);
}

uint32_t lockstep_now(void)
{
    return __atomic_load_n(&t->now, __ATOMIC_SEQ_CST);
}

/* ---- Servers ------------------------------------------------------------ */

int lockstep_spawn(void)
{
    for (int w = 0; w < WORKERS; ++w) {
        int free_state = FREE;
        if (__atomic_compare_exchange_n(&t->workers[w].state, &free_state, BUSY, false, __ATOMIC_SEQ_CST,
                                        __ATOMIC_SEQ_CST)) {
            t->workers[w].listens = 0;
            bump();
            return w;
        }
    }
    fprintf(stderr, "lockstep: no room for another server process\n");
    exit(EXIT_FAILURE);
}

void lockstep_become(int w)
{
    me = w;
}

void lockstep_exit(void)
{
    if (me >= 0)
        store(&t->workers[me].state, FREE);
    me = -1;
}

void lockstep_busy(void)
{
    store(&t->workers[me].state, BUSY);
}

void lockstep_reading(void)
{
    store(&t->workers[me].state, WAITING);
}

void lockstep_paced(uint32_t until)
{
    __atomic_store_n(&t->workers[me].until, until, __ATOMIC_SEQ_CST);
    store(&t->workers[me].state, PACED);
}

/* A bound socket without a peer: a listener. (SO_ACCEPTCONN would say
 * so directly, but macOS does not answer it.) */
static bool listening(int fd, uint16_t *port)
{
    struct sockaddr_in a;
    socklen_t size = sizeof a;
    if (!getpeername(fd, (struct sockaddr *)&a, &size))
        return false;
    size = sizeof a;
    if (getsockname(fd, (struct sockaddr *)&a, &size) || !a.sin_port)
        return false;
    *port = ntohs(a.sin_port);
    return true;
}

int lockstep_poll(struct pollfd *fds, nfds_t n, int ms)
{
    worker_t *w = &t->workers[me];
    int listens = 0;
    for (nfds_t i = 0; i < n; ++i) {
        uint16_t port;
        if ((fds[i].events & POLLIN) && listens < LISTENS && listening(fds[i].fd, &port))
            w->listening[listens++] = port;
        conn_t *c = conn(fds[i].fd);
        if (c && (fds[i].events & POLLOUT))
            store(&c->out, 1);
    }
    store(&w->listens, listens);
    store(&w->state, WAITING);
    int ready = poll(fds, n, ms);
    store(&w->state, BUSY);
    store(&w->listens, 0);
    for (nfds_t i = 0; i < n; ++i) {
        conn_t *c = conn(fds[i].fd);
        if (c && c->out)
            store(&c->out, 0);
    }
    return ready;
}

void lockstep_accepted(int fd)
{
    struct sockaddr_in a;
    socklen_t size = sizeof a;
    if (fd < 0 || fd >= FDS || getpeername(fd, (struct sockaddr *)&a, &size))
        return;
    /* Room for anything a test writes, so a write waits on the client
     * only when the client stops reading. */
    int room = 1 << 20;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &room, sizeof room);
    uint32_t seq = __atomic_add_fetch(&t->seq, 1, __ATOMIC_SEQ_CST);
    conn_t *c = &t->conns[seq % CONNS];
    store(&c->state, NONE);
    __atomic_store_n(&c->rx, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&c->tx, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&c->out, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&c->port, ntohs(a.sin_port), __ATOMIC_SEQ_CST);
    __atomic_store_n(&c->seq, seq, __ATOMIC_SEQ_CST);
    store(&c->state, OPEN);
    conn_of[fd] = (int)(seq % CONNS) + 1;
}

void lockstep_received(int fd, size_t n)
{
    conn_t *c = conn(fd);
    if (c && n) {
        __atomic_add_fetch(&c->rx, (uint64_t)n, __ATOMIC_SEQ_CST);
        bump();
    }
}

void lockstep_wrote(int fd, size_t n)
{
    conn_t *c = conn(fd);
    if (c && n) {
        __atomic_add_fetch(&c->tx, (uint64_t)n, __ATOMIC_SEQ_CST);
        bump();
    }
}

/* LOCKSTEP_RESET=1: servers close with a reset, as Linux does when a
 * socket closes with bytes unread, so any host tries the client's side
 * of it. */
static bool resets(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("LOCKSTEP_RESET") && *getenv("LOCKSTEP_RESET") == '1';
    return on;
}

void lockstep_closing(int fd)
{
    conn_t *c = conn(fd);
    if (c)
        store(&c->state, CLOSED);
    if (resets()) {
        struct linger now = {1, 0};
        setsockopt(fd, SOL_SOCKET, SO_LINGER, &now, sizeof now);
    }
    if (fd >= 0 && fd < FDS)
        conn_of[fd] = 0;
}

/* The socket BIO's own reads and writes: arg is the socket, plus FDS
 * when a read waits on the client. */
static long count_io(BIO *b, int oper, const char *argp, size_t len, int argi, long argl, int ret,
                     size_t *processed)
{
    (void)argp;
    (void)len;
    (void)argi;
    (void)argl;
    intptr_t arg = (intptr_t)BIO_get_callback_arg(b);
    int fd = (int)(arg % FDS);
    bool blocking = arg >= FDS;
    if (oper == BIO_CB_READ && blocking)
        lockstep_reading();
    if (oper == (BIO_CB_READ | BIO_CB_RETURN)) {
        if (blocking)
            lockstep_busy();
        if (ret > 0 && processed)
            lockstep_received(fd, *processed);
    }
    if (oper == (BIO_CB_WRITE | BIO_CB_RETURN) && ret > 0 && processed)
        lockstep_wrote(fd, *processed);
    return ret;
}

void lockstep_tls(SSL *ssl, int fd, bool blocking)
{
    BIO *b = SSL_get_rbio(ssl);
    BIO_set_callback_arg(b, (char *)(intptr_t)(fd + (blocking ? FDS : 0)));
    BIO_set_callback_ex(b, count_io);
}

/* ---- Client ------------------------------------------------------------- */

enum { CONNECTING, CONNECTED, ENDED, GONE };

/* Where the client's side of a connection is: still connecting (a
 * loopback connect can finish after connect() returns), connected, past
 * the peer's FIN, or gone: reset or never connected. */
static int tcp_state(int fd)
{
#ifdef __APPLE__
    struct tcp_connection_info info;
    socklen_t size = sizeof info;
    if (getsockopt(fd, IPPROTO_TCP, TCP_CONNECTION_INFO, &info, &size) || info.tcpi_state == TCPS_CLOSED)
        return GONE;
    return info.tcpi_state == TCPS_SYN_SENT ? CONNECTING : info.tcpi_state == TCPS_ESTABLISHED ? CONNECTED : ENDED;
#else
    struct tcp_info info;
    socklen_t size = sizeof info;
    if (getsockopt(fd, IPPROTO_TCP, TCP_INFO, &info, &size) || info.tcpi_state == TCP_CLOSE)
        return GONE;
    return info.tcpi_state == TCP_SYN_SENT ? CONNECTING : info.tcpi_state == TCP_ESTABLISHED ? CONNECTED : ENDED;
#endif
}

/* A server process waits on this listener, so it owes the accept. */
static bool awaited(int fd)
{
    int state = tcp_state(fd);
    if (state == CONNECTING)
        return true;
    struct sockaddr_in a;
    socklen_t size = sizeof a;
    if (state >= ENDED || getpeername(fd, (struct sockaddr *)&a, &size))
        return false; /* refused or reset: nobody owes it anything */
    uint16_t port = ntohs(a.sin_port);
    for (int w = 0; w < WORKERS; ++w) {
        const worker_t *k = &t->workers[w];
        if (__atomic_load_n(&k->state, __ATOMIC_SEQ_CST) != WAITING)
            continue;
        int n = __atomic_load_n(&k->listens, __ATOMIC_SEQ_CST);
        for (int i = 0; i < n && i < LISTENS; ++i)
            if (k->listening[i] == port)
                return true;
    }
    return false;
}

static const char *const state_names[] = {"connecting", "connected", "ended", "gone"};

/* The server's record of this very connection. The host may give a local
 * port again as soon as the other end differs, so the port alone can find
 * the record of an older one. That was accepted before this one connected. */
static bool same(const svc_posix_socket_t *s, const conn_t *c)
{
    return s->port == c->port && (int32_t)(c->seq - s->stamp) > 0;
}

/* Why the server owes this socket something, or NULL. */
static const char *owed(const svc_posix_socket_t *s)
{
    const conn_t *c = NULL;
    for (int k = 0; k < CONNS; ++k) {
        const conn_t *x = &t->conns[k];
        if (__atomic_load_n(&x->state, __ATOMIC_SEQ_CST) != NONE && same(s, x) &&
            (!c || (int32_t)(x->seq - c->seq) > 0))
            c = x;
    }
    if (!c)
        return awaited(s->fd) ? "an accept" : NULL;
    if (__atomic_load_n(&c->out, __ATOMIC_SEQ_CST))
        return NULL; /* the server waits for the client to read */
    /* Reset: nothing more comes or goes, and Linux has dropped what the
     * socket held, so the counts never meet. */
    if (tcp_state(s->fd) == GONE)
        return NULL;
    bool closed = __atomic_load_n(&c->state, __ATOMIC_SEQ_CST) == CLOSED;
    /* What the client sent after the server closed is never read. */
    if (!closed && __atomic_load_n(&c->rx, __ATOMIC_SEQ_CST) != s->sent)
        return "a read";
    /* Bytes still on their way are waited for, unless the client has
     * plenty to read already: then they wait for room it makes, and it
     * reads the same bytes either way. */
    int queued = 0;
    if (ioctl(s->fd, FIONREAD, &queued))
        return "bytes on their way";
    if (s->received + (uint64_t)queued != __atomic_load_n(&c->tx, __ATOMIC_SEQ_CST) && queued < PLENTY)
        return "bytes on their way";
    return closed && tcp_state(s->fd) < ENDED ? "its close" : NULL;
}

static bool owes(const svc_posix_socket_t *s)
{
    return owed(s) != NULL;
}

/* The client closed this connection and the server has not seen it yet:
 * the server owes its answer to the close. */
static bool left(const conn_t *c)
{
    if (__atomic_load_n(&c->state, __ATOMIC_SEQ_CST) != OPEN)
        return false;
    svc_posix_socket_t s;
    int open;
    for (unsigned i = 0; (open = svc_posix_socket(i, &s)) >= 0; ++i)
        if (open && same(&s, c))
            return false;
    return true;
}

bool lockstep_quiet(void)
{
    uint32_t gen = __atomic_load_n(&t->gen, __ATOMIC_SEQ_CST);
    uint32_t now = lockstep_now();
    svc_posix_socket_t s;
    int open;
    for (unsigned i = 0; (open = svc_posix_socket(i, &s)) >= 0; ++i)
        if (open && owes(&s))
            return false;
    for (int k = 0; k < CONNS; ++k)
        if (left(&t->conns[k]))
            return false;
    for (int w = 0; w < WORKERS; ++w) {
        int state = __atomic_load_n(&t->workers[w].state, __ATOMIC_SEQ_CST);
        if (state == BUSY)
            return false;
        if (state == PACED && (int32_t)(__atomic_load_n(&t->workers[w].until, __ATOMIC_SEQ_CST) - now) < 0)
            return false;
    }
    return __atomic_load_n(&t->gen, __ATOMIC_SEQ_CST) == gen;
}

bool lockstep_settled(void)
{
    uint32_t gen = __atomic_load_n(&t->gen, __ATOMIC_SEQ_CST);
    for (int k = 0; k < CONNS; ++k)
        if (__atomic_load_n(&t->conns[k].state, __ATOMIC_SEQ_CST) == OPEN)
            return false;
    return lockstep_quiet() && __atomic_load_n(&t->gen, __ATOMIC_SEQ_CST) == gen;
}

void lockstep_report(void)
{
    uint32_t now = lockstep_now();
    printf("lockstep at %u ms:\n", now);
    static const char *const worker_states[] = {"free", "busy", "waiting", "paced"};
    for (int w = 0; w < WORKERS; ++w) {
        const worker_t *k = &t->workers[w];
        if (k->state != FREE && k->state >= 0 && k->state <= PACED)
            printf("  server %d %s until %u, %d listeners\n", w, worker_states[k->state], k->until, k->listens);
    }
    svc_posix_socket_t s;
    int open;
    for (unsigned i = 0; (open = svc_posix_socket(i, &s)) >= 0; ++i) {
        if (!open)
            continue;
        const conn_t *c = NULL;
        for (int k = 0; k < CONNS; ++k)
            if (t->conns[k].state != NONE && same(&s, &t->conns[k]) && (!c || (int32_t)(t->conns[k].seq - c->seq) > 0))
                c = &t->conns[k];
        int queued = -1;
        ioctl(s.fd, FIONREAD, &queued);
        int error = 0;
        socklen_t size = sizeof error;
        getsockopt(s.fd, SOL_SOCKET, SO_ERROR, &error, &size);
        const char *why = owed(&s);
        printf("  socket %u port %u %s, error %d: sent %llu, received %llu + %d queued", i, s.port,
               state_names[tcp_state(s.fd)], error, (unsigned long long)s.sent, (unsigned long long)s.received,
               queued);
        if (c)
            printf("; server %s, read %llu, wrote %llu%s", c->state == OPEN ? "open" : "closed",
                   (unsigned long long)c->rx, (unsigned long long)c->tx, c->out ? ", waits to write" : "");
        printf("; owes %s\n", why ? why : "nothing");
    }
    for (int k = 0; k < CONNS; ++k)
        if (left(&t->conns[k]))
            printf("  server still open on port %u, which the client closed\n", t->conns[k].port);
}
