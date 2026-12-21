/* Test transport: route a host name and port to a port on 127.0.0.1. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

void svc_posix_route(const char *host, uint16_t port, uint16_t to);
/* Sockets still open, and connections made since the start. */
unsigned svc_posix_open_count(void);
unsigned svc_posix_connections(void);
/* Socket i, its local port and the bytes sent and read on it: 1 when it
 * is open, 0 when it is closed, -1 past the last. */
typedef struct {
    int fd;
    uint16_t port;
    uint64_t sent, received;
} svc_posix_socket_t;
int svc_posix_socket(unsigned i, svc_posix_socket_t *out);
