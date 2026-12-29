/* The service transport on POSIX sockets, for tests only. Names resolve
 * through a route table to ports on 127.0.0.1. */
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "svc_posix.h"
#include "../svc/svc.h"
#include "../svc/transport.h"

enum { SOCKETS = 8, ROUTES = 12 };

static struct {
    int fd;
    bool connected, failed;
    uint16_t port; /* local */
    uint32_t stamp;
    uint64_t sent, received;
} sockets[SOCKETS];
static struct {
    char host[64];
    uint16_t port, to;
} routes[ROUTES];
static unsigned opened;
static uint16_t local;
uint32_t (*svc_posix_stamp)(void);
uint32_t svc_posix_turn, svc_posix_tick, svc_posix_count;

uint32_t svc_count(void)
{
    return svc_posix_count += svc_posix_tick;
}

uint32_t svc_turn(void)
{
    return svc_posix_turn;
}

void svc_posix_local(uint16_t port)
{
    local = port;
}

void svc_posix_route(const char *host, uint16_t port, uint16_t to)
{
    for (unsigned i = 0; i < ROUTES; ++i) {
        if (routes[i].to && (strcmp(routes[i].host, host) || routes[i].port != port))
            continue;
        snprintf(routes[i].host, sizeof routes[i].host, "%s", host);
        routes[i].port = port;
        routes[i].to = to;
        return;
    }
    abort(); /* A lost route would pass for a refusal. */
}

unsigned svc_posix_open_count(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < SOCKETS; ++i)
        n += sockets[i].fd > 0;
    return n;
}

unsigned svc_posix_connections(void)
{
    return opened;
}

int svc_posix_socket(unsigned i, svc_posix_socket_t *out)
{
    if (i >= SOCKETS)
        return -1;
    if (sockets[i].fd <= 0)
        return 0;
    *out = (svc_posix_socket_t){sockets[i].fd, sockets[i].port, sockets[i].stamp, sockets[i].sent,
                                  sockets[i].received};
    return 1;
}

int svc_tcp_open(const char *host, uint16_t port)
{
    uint16_t to = 0;
    for (unsigned i = 0; i < ROUTES; ++i)
        if (routes[i].to && !strcmp(routes[i].host, host) && routes[i].port == port)
            to = routes[i].to;
    if (!to)
        return SVC_TCP_NO_NAME;
    for (int i = 0; i < SOCKETS; ++i) {
        if (sockets[i].fd > 0)
            continue;
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
            return SVC_TCP_FAILED;
        int one = 1;
#ifdef SO_NOSIGPIPE
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        (void)one;
        /* Room for a stream's lead while the player's ring is full, so a
         * test server is not held up by a closed window. */
        int room = 1 << 20;
        setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &room, sizeof room);
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(local)};
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (local) {
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
            setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
            if (bind(fd, (struct sockaddr *)&a, sizeof a)) {
                close(fd);
                return SVC_TCP_FAILED;
            }
        }
        a.sin_port = htons(to);
        uint32_t stamp = svc_posix_stamp ? svc_posix_stamp() : 0;
        if (connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS) {
            close(fd);
            return SVC_TCP_REFUSED;
        }
        socklen_t size = sizeof a;
        if (getsockname(fd, (struct sockaddr *)&a, &size)) {
            close(fd);
            return SVC_TCP_FAILED;
        }
        sockets[i].fd = fd;
        sockets[i].connected = sockets[i].failed = false;
        sockets[i].port = ntohs(a.sin_port);
        sockets[i].stamp = stamp;
        sockets[i].sent = sockets[i].received = 0;
        ++opened;
        return i;
    }
    return SVC_TCP_NO_ROOM;
}

static bool valid(int h)
{
    return h >= 0 && h < SOCKETS && sockets[h].fd > 0;
}

int svc_tcp_status(int h)
{
    if (!valid(h))
        return SVC_TCP_FAILED;
    if (sockets[h].failed)
        return SVC_TCP_RESET;
    struct pollfd p = {sockets[h].fd, POLLIN | POLLOUT, 0};
    if (poll(&p, 1, 0) < 0)
        return SVC_TCP_FAILED;
    if (!sockets[h].connected) {
        if (!(p.revents & (POLLOUT | POLLERR | POLLHUP)))
            return 0;
        int error = 0;
        socklen_t size = sizeof error;
        if (getsockopt(sockets[h].fd, SOL_SOCKET, SO_ERROR, &error, &size) || error) {
            sockets[h].failed = true;
            return SVC_TCP_REFUSED;
        }
        sockets[h].connected = true;
    }
    int flags = SVC_TCP_CONNECTED;
    if (p.revents & (POLLIN | POLLHUP | POLLERR))
        flags |= SVC_TCP_READABLE;
    if (p.revents & POLLOUT)
        flags |= SVC_TCP_WRITABLE;
    return flags;
}

int svc_tcp_send(int h, const void *data, size_t size)
{
    if (!valid(h) || sockets[h].failed)
        return SVC_TCP_FAILED;
    ssize_t n = send(sockets[h].fd, data, size, 0);
    if (n >= 0) {
        sockets[h].sent += (uint64_t)n;
        return (int)n;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK)
        return 0;
    sockets[h].failed = true;
    return SVC_TCP_RESET;
}

int svc_tcp_recv(int h, void *data, size_t size)
{
    if (!valid(h) || sockets[h].failed)
        return SVC_TCP_FAILED;
    ssize_t n = recv(sockets[h].fd, data, size, 0);
    if (n > 0) {
        sockets[h].received += (uint64_t)n;
        return (int)n;
    }
    if (!n)
        return SVC_TCP_END;
    if (errno == EAGAIN || errno == EWOULDBLOCK)
        return 0;
    sockets[h].failed = true;
    return SVC_TCP_RESET;
}

void svc_sockets_forget(const void *memory, size_t size)
{
    (void)memory, (void)size;
}

void svc_tcp_close(int h)
{
    if (!valid(h))
        return;
    close(sockets[h].fd);
    sockets[h].fd = 0;
}
