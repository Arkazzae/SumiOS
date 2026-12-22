/* The only thing the service seam needs from a TCP/IP stack: outbound TCP
 * streams by host name and port, polled for readiness. Every call returns
 * at once. The seam parks its fiber until the status changes.
 *
 * One implementation is linked per build. The tests use POSIX sockets
 * (tests/svc_posix.c). The native stack provides a small adapter. */
#pragma once

#include <stddef.h>
#include <stdint.h>

enum {
    SVC_TCP_CONNECTED = 1, /* the handshake has finished */
    SVC_TCP_READABLE = 2,  /* data is waiting, or the peer has finished */
    SVC_TCP_WRITABLE = 4,  /* send would take at least one byte */
};

/* Errors are negative. Any of them ends the connection except
 * SVC_TCP_END, which only ends the incoming direction. */
enum {
    SVC_TCP_END = -1,      /* the peer sent FIN and all data has been read */
    SVC_TCP_NO_NAME = -2,  /* name lookup failed */
    SVC_TCP_REFUSED = -3,  /* reset or unreachable during connect */
    SVC_TCP_RESET = -4,    /* reset after connect */
    SVC_TCP_NO_ROOM = -5,  /* no free connection */
    SVC_TCP_FAILED = -6,   /* anything else */
};

/* Start resolving and connecting. Returns a handle >= 0 or an error.
 * host is a DNS name or a dotted IPv4 address. */
int svc_tcp_open(const char *host, uint16_t port);
/* A mask of SVC_TCP_* flags, or an error once the connection has failed. */
int svc_tcp_status(int handle);
/* Bytes taken, 0 when the send buffer is full, or an error. */
int svc_tcp_send(int handle, const void *data, size_t size);
/* Bytes read, 0 when nothing is waiting, SVC_TCP_END after the peer's
 * FIN, or an error. */
int svc_tcp_recv(int handle, void *data, size_t size);
/* Send FIN after any queued data and release the handle. The stack may
 * finish the close in the background. */
void svc_tcp_close(int handle);
/* Memory of a fiber that broke goes to somebody else: the stack lets go of
 * every socket in it and never writes there again. */
void svc_sockets_forget(const void *memory, size_t size);
