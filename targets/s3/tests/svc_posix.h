/* Test transport: route a host name and port to a port on 127.0.0.1. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

void svc_posix_route(const char *host, uint16_t port, uint16_t to);
/* Sockets still open, and connections made since the start. */
unsigned svc_posix_open_count(void);
unsigned svc_posix_connections(void);
/* Bind the next connections to this local port, 0 for any. A host may give
 * a port again at once when the other end differs; this makes it happen. */
void svc_posix_local(uint16_t port);
/* The hooks of svc.h: what svc_turn answers, 0 at first, and what each call of
 * svc_count adds, as if the work since the last one had taken it. */
extern uint32_t svc_posix_turn, svc_posix_tick, svc_posix_count;
/* Called right before each connect. What it returns is the socket's stamp. */
extern uint32_t (*svc_posix_stamp)(void);
/* Socket i, its local port, its stamp and the bytes sent and read on it: 1
 * when it is open, 0 when it is closed, -1 past the last. */
typedef struct {
    int fd;
    uint16_t port;
    uint32_t stamp;
    uint64_t sent, received;
} svc_posix_socket_t;
int svc_posix_socket(unsigned i, svc_posix_socket_t *out);
