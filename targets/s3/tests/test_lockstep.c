/* The lockstep clock (lockstep.h) when the host gives a local port again at
 * once, as Linux does when the other end of the connection differs. Server
 * and client are one process here. */
#include <netinet/in.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "../../../tests/test.h"
#include "../svc/transport.h"
#include "lockstep.h"
#include "svc_posix.h"

static int listener(const char *name)
{
    struct sockaddr_in a = {.sin_family = AF_INET};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof a;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || bind(fd, (struct sockaddr *)&a, size) || listen(fd, 4) ||
        getsockname(fd, (struct sockaddr *)&a, &size)) {
        perror("listener");
        exit(EXIT_FAILURE);
    }
    svc_posix_route(name, 1, ntohs(a.sin_port));
    return fd;
}

/* A local port that no other program is given meanwhile: hosts hand out
 * those from 32768 up. */
static uint16_t own_port(void)
{
    for (unsigned i = 0; i < 10000; ++i) {
        uint16_t port = (uint16_t)(20000 + ((unsigned)getpid() + i) % 10000);
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port)};
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        bool ours = !bind(fd, (struct sockaddr *)&a, sizeof a);
        close(fd);
        if (ours)
            return port;
    }
    fprintf(stderr, "no free port\n");
    exit(EXIT_FAILURE);
}

/* A connection that did not come would hold the test for ever. */
static int accepted(int from)
{
    struct pollfd p = {from, POLLIN, 0};
    int fd = poll(&p, 1, 10000) == 1 ? accept(from, NULL, NULL) : -1;
    if (fd < 0) {
        fprintf(stderr, "no connection to accept\n");
        exit(EXIT_FAILURE);
    }
    lockstep_accepted(fd);
    return fd;
}

static void say(int fd, const char *text)
{
    CHECK_EQ(write(fd, text, strlen(text)), (int)strlen(text));
    lockstep_wrote(fd, strlen(text));
}

static void leave(int fd)
{
    lockstep_closing(fd);
    close(fd);
}

/* Within two seconds: loopback delivers late on a busy host. */
static bool quiet(void)
{
    for (unsigned i = 0; i < 20000; ++i, usleep(100))
        if (lockstep_quiet())
            return true;
    return false;
}

int main(void)
{
    lockstep_init();
    int first = listener("first"), second = listener("second");
    int server = lockstep_spawn();
    lockstep_become(server);
    lockstep_reading(); /* it waits on the client from here on */
    uint16_t port = own_port();
    svc_posix_local(port);

    /* A connection that gets five bytes and is closed. */
    int h = svc_tcp_open("first", 1);
    CHECK(h >= 0);
    int fd = accepted(first);
    say(fd, "hello");
    leave(fd);
    CHECK(quiet());
    char got[8];
    CHECK_EQ(svc_tcp_recv(h, got, sizeof got), 5);
    svc_posix_socket_t s;
    CHECK_EQ(svc_posix_socket((unsigned)h, &s), 1);
    CHECK_EQ(s.port, port);
    svc_tcp_close(h);
    CHECK(quiet());

    /* The same local port to a listener that nobody polls: the server owes
     * nothing, whatever it once wrote on that port. */
    h = svc_tcp_open("second", 1);
    CHECK(h >= 0);
    CHECK_EQ(svc_posix_socket((unsigned)h, &s), 1);
    CHECK_EQ(s.port, port);
    CHECK(quiet());
    /* Accepted, the connection has a record of its own. */
    fd = accepted(second);
    lockstep_wrote(fd, 3);
    CHECK(!lockstep_quiet());
    CHECK_EQ(write(fd, "abc", 3), 3);
    CHECK(quiet());

    /* The client leaves and takes the port again, to the other listener. The
     * server has not seen the close: it owes that. */
    svc_tcp_close(h);
    h = svc_tcp_open("first", 1);
    CHECK(h >= 0);
    CHECK_EQ(svc_posix_socket((unsigned)h, &s), 1);
    CHECK_EQ(s.port, port);
    for (unsigned i = 0; i < 200; ++i, usleep(100)) /* past the connect */
        CHECK(!lockstep_quiet());
    leave(fd);
    CHECK(quiet());
    svc_tcp_close(h);
    CHECK(lockstep_settled());
    TEST_END();
}
