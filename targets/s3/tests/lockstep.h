/* A virtual clock in lockstep with test servers in other processes.
 *
 * The client steps its clock, and runs, only when the servers owe it
 * nothing at this moment: every server process waits on the client or is
 * paced past now, the server has read all the client sent on each of the
 * client's connections, all it wrote has reached the client's socket
 * (or the client has plenty to read meanwhile), a close it made has
 * arrived and a close the client made has been seen. A connection a
 * waiting server would accept counts as owed. So a busy or slow host
 * runs the same test, only slower.
 *
 * The servers report what they do through the calls below, into memory
 * shared with the client and made before the fork. The client's side
 * reads its sockets through svc_posix. */
#pragma once
#include <poll.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <openssl/ssl.h>

void lockstep_init(void); /* in the client, before the servers fork */

/* ---- Client ---- */
bool lockstep_quiet(void);
/* Quiet, and every connection a server accepted is closed: what the
 * client left behind has been read and answered. */
bool lockstep_settled(void);
/* What every server and socket owes, for a test that gives up. */
void lockstep_report(void);
void lockstep_set_now(uint32_t ms); /* the virtual clock, for paced servers */

/* ---- Servers ---- */
uint32_t lockstep_now(void);
/* Before fork(): a busy record for the child, so the clock waits from
 * the fork on, even for a child slow to start. */
int lockstep_spawn(void);
void lockstep_become(int w); /* in the child, with what lockstep_spawn gave */
void lockstep_exit(void);    /* before the process ends */
void lockstep_busy(void);
void lockstep_reading(void); /* a blocking read waits on the client */
/* Nothing is due before `until` + 1 ms; the clock may run until then. */
void lockstep_paced(uint32_t until);
/* poll() as a wait on the client: listening sockets among `fds` are
 * owed what is in their backlog, a socket waited on for POLLOUT holds
 * nothing back. */
int lockstep_poll(struct pollfd *fds, nfds_t n, int ms);
/* A connection the process accepted, the bytes it read from and wrote to
 * it, and its close, called before close(). */
void lockstep_accepted(int fd);
void lockstep_received(int fd, size_t n);
void lockstep_wrote(int fd, size_t n);
void lockstep_closing(int fd);
/* Counts TLS through the socket's BIO. With `blocking`, every read of the
 * BIO is a wait on the client. */
void lockstep_tls(SSL *ssl, int fd, bool blocking);
