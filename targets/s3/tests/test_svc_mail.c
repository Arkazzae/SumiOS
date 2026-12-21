/* Mail and FTP on the native service layer, on host fibers, against
 * scripted IMAP, SMTP and FTP servers on 127.0.0.1 with a test CA made for
 * each run. The release direct.c, mail.c and ftp.c run unchanged, their
 * heap on the fixed pool of svc/glue.c, FTP's files through svc/card.c on
 * the native FAT of a card in RAM. Accounts and passwords are made up for
 * these servers. Nothing leaves 127.0.0.1. */
#include <netinet/in.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
/* glibc's <netinet/in.h> defines the IP_MTU socket option, which this test
 * does not use and which would replace the stack's IP_MTU in ip.h. */
#undef IP_MTU
#include "test.h"
#include "lockstep.h"
#include "tls_chain.h"
#include "svc_posix.h"
#include "ram_card.h"
#include "../fiber.h"
#include "../svc/glue.h"
#include "../svc/room.h"
#include "../svc/svc.h"
#include "../card/files.h"
#include "direct.h"
#include "sumios/system.h"
#include "system/play.h"

enum {
    DAY = 86400,
    OUT = 16384,
    FAULT_MAX = 20480,
    FILE_MAX = 65536,
    DATA_PORT = 50000,  /* what EPSV names, routed to the data listener */
    DEAD_PORT = 50001,  /* routed to a port nobody listens on */
    STAMP = 1797848430, /* os_time below: 2026-12-21 10:20:30 */
};

#define REQUIRE(cond)                                                \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("%s:%d: required %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                      \
        }                                                            \
    } while (0)

/* ---- Server ------------------------------------------------------------ */

/* What a fault does after its reply: go on, cut the connection without
 * close_notify, or stop answering until the client goes. */
enum { GO_ON, CUT, STALL };

/* How the FTP data connection behaves. */
/* DATA_HALT: half the file over TLS, then silence. */
enum { DATA_OK, DATA_CUT, DATA_EXTRA, DATA_SHORT, DATA_PLAIN, DATA_STALL, DATA_HALT };

typedef struct {
    unsigned uid;
    char flags[32];
    char head[1024];
} message_t;

typedef struct {
    /* The next fault: the first client line starting with `on` gets
     * `reply` instead of the normal answer, then `after`. "*greeting*"
     * stands for the server's first line. */
    struct {
        char on[64];
        int after;
        bool armed;
        size_t size;
        char reply[FAULT_MAX];
    } fault;
    int data_mode;
    char user[64], password[64];
    /* FTP: one file on the server, the listing, what STOR received. */
    char remote_name[160];
    size_t remote_size;
    uint8_t remote[FILE_MAX];
    char listing[4096];
    char stored_name[160];
    size_t stored_size;
    uint8_t stored[FILE_MAX];
    bool stored_cleanly;
    /* IMAP: the mailbox. Every message has the same body. */
    int messages;
    unsigned validity;
    message_t message[4];
    size_t body_size;
    char body[FAULT_MAX];
    char message_id[128];
    /* SMTP: the DATA lines, each ending in \n. */
    size_t data_size;
    char data[8192];
    /* What the client sent: every command line, each ending in \n. */
    volatile int connections, clean_data;
    size_t log_size;
    char log[16384];
} shared_t;

static shared_t *shared;
static pid_t server_pid;
static uint16_t ftp_port, ftps_port, imap_port, smtp_port, data_port, dead_port;
static int data_listener;

typedef struct {
    SSL *ssl;
    int fd;
} peer_t;

/* Every read waits on the client (lockstep.h): over TLS through the
 * socket's BIO, see tls_accept. */
static int peer_read(peer_t *p, void *b, int n)
{
    if (p->ssl)
        return SSL_read(p->ssl, b, n);
    lockstep_reading();
    int got = (int)recv(p->fd, b, (size_t)n, 0);
    lockstep_busy();
    if (got > 0)
        lockstep_received(p->fd, (size_t)got);
    return got;
}

static void peer_write(peer_t *p, const void *b, size_t n)
{
    const char *s = b;
    while (n) {
        int w = p->ssl ? SSL_write(p->ssl, s, (int)n) : (int)send(p->fd, s, n, 0);
        if (w <= 0)
            return;
        if (!p->ssl)
            lockstep_wrote(p->fd, (size_t)w);
        s += w;
        n -= (size_t)w;
    }
}

static void say(peer_t *p, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void say(peer_t *p, const char *format, ...)
{
    char b[2048];
    va_list ap;
    va_start(ap, format);
    int n = vsnprintf(b, sizeof b, format, ap);
    va_end(ap);
    if (n > 0 && (size_t)n < sizeof b)
        peer_write(p, b, (size_t)n);
}

/* One line without its CR LF, or -1 at the end. */
static int get_line(peer_t *p, char *line, size_t cap)
{
    size_t n = 0;
    for (;;) {
        char c;
        if (peer_read(p, &c, 1) != 1)
            return -1;
        if (c == '\n')
            break;
        if (c != '\r' && n + 1 < cap)
            line[n++] = c;
    }
    line[n] = 0;
    return (int)n;
}

static void note(const char *line)
{
    size_t n = strlen(line);
    if (shared->log_size + n + 2 < sizeof shared->log) {
        memcpy(shared->log + shared->log_size, line, n);
        shared->log_size += n;
        shared->log[shared->log_size++] = '\n';
        shared->log[shared->log_size] = 0;
    }
}

/* Only a guard against a hang: in lockstep the client's clock moves
 * while the server waits, so no wait the tests rely on is this long. */
enum { HANG_MS = 60000 };

static void hang_guard(int fd)
{
    struct timeval limit = {HANG_MS / 1000, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
}

/* Silence: read and drop what comes until the client leaves. */
static void linger(int fd)
{
    struct pollfd p = {fd, POLLIN, 0};
    char b[256];
    while (lockstep_poll(&p, 1, HANG_MS) == 1) {
        ssize_t got = recv(fd, b, sizeof b, 0);
        if (got <= 0)
            return;
        lockstep_received(fd, (size_t)got);
    }
}

/* 0: answer normally. 1: the fault answered. 2: end the connection now. */
static int fault(peer_t *p, const char *line)
{
    size_t n = strlen(shared->fault.on);
    if (!shared->fault.armed || !n || strncmp(line, shared->fault.on, n))
        return 0;
    shared->fault.armed = false;
    peer_write(p, shared->fault.reply, shared->fault.size);
    if (shared->fault.after == STALL)
        linger(p->fd);
    return shared->fault.after == GO_ON ? 1 : 2;
}

static bool tls_accept(SSL_CTX *ctx, peer_t *p)
{
    p->ssl = SSL_new(ctx);
    SSL_set_fd(p->ssl, p->fd);
    lockstep_tls(p->ssl, p->fd, true);
    return SSL_accept(p->ssl) == 1;
}

/* close_notify, then the client's own, or its close. True if
 * close_notify came. */
static bool peer_close(peer_t *p)
{
    if (!p->ssl)
        return false;
    int r = SSL_shutdown(p->ssl);
    if (r == 0)
        r = SSL_shutdown(p->ssl);
    return r == 1;
}

static void tls_free(peer_t *p)
{
    if (p->ssl)
        SSL_free(p->ssl);
    p->ssl = NULL;
}

/* ---- FTP server ------------------------------------------------------------ */

/* The client's data connection, or none if the client speaks or
 * leaves on the control connection first. */
static bool data_accept(peer_t *d, peer_t *control)
{
    struct pollfd p[2] = {{data_listener, POLLIN, 0}, {control->fd, POLLIN, 0}};
    *d = (peer_t){NULL, -1};
    if (control->ssl && SSL_pending(control->ssl) > 0)
        return false;
    if (lockstep_poll(p, 2, HANG_MS) <= 0 || !(p[0].revents & POLLIN))
        return false;
    d->fd = accept(data_listener, NULL, NULL);
    if (d->fd < 0)
        return false;
    lockstep_accepted(d->fd);
    hang_guard(d->fd);
    return true;
}

static void data_close(peer_t *d)
{
    tls_free(d);
    lockstep_closing(d->fd);
    close(d->fd);
}

/* A data connection that was opened and never used. */
static void data_drain(void)
{
    struct pollfd p = {data_listener, POLLIN, 0};
    while (poll(&p, 1, 0) == 1) {
        int fd = accept(data_listener, NULL, NULL);
        if (fd < 0)
            return;
        lockstep_accepted(fd);
        lockstep_closing(fd);
        close(fd);
    }
}

/* The listing or the file, after 150, as data_mode says. */
static void data_send(SSL_CTX *ctx, peer_t *control, const void *bytes, size_t n)
{
    say(control, "150 Opening data connection\r\n");
    peer_t d;
    if (!data_accept(&d, control)) {
        say(control, "425 No data connection\r\n");
        return;
    }
    const char *done = "226 Transfer complete\r\n";
    if (shared->data_mode == DATA_PLAIN) {
        peer_write(&d, bytes, n);
    } else if (shared->data_mode == DATA_STALL) {
        linger(d.fd);
        done = "426 Gave up\r\n";
    } else if (!tls_accept(ctx, &d)) {
        done = "425 No TLS\r\n";
    } else if (shared->data_mode == DATA_CUT) {
        peer_write(&d, bytes, n / 2);
        done = "426 Connection closed\r\n";
    } else if (shared->data_mode == DATA_HALT) {
        peer_write(&d, bytes, n / 2);
        linger(d.fd);
        done = "426 Gave up\r\n";
    } else {
        size_t sent = shared->data_mode == DATA_SHORT && n > 10 ? n - 10 : n;
        peer_write(&d, bytes, sent);
        if (shared->data_mode == DATA_EXTRA)
            peer_write(&d, "0123456789", 10);
        if (peer_close(&d))
            shared->clean_data++;
    }
    data_close(&d);
    say(control, "%s", done);
}

static void data_receive(SSL_CTX *ctx, peer_t *control, const char *name)
{
    say(control, "150 Ready for data\r\n");
    peer_t d;
    if (!data_accept(&d, control)) {
        say(control, "425 No data connection\r\n");
        return;
    }
    snprintf(shared->stored_name, sizeof shared->stored_name, "%s", name);
    shared->stored_size = 0;
    shared->stored_cleanly = false;
    /* A data connection that never handshakes, until the client leaves. */
    if (shared->data_mode == DATA_STALL)
        linger(d.fd);
    bool good = shared->data_mode != DATA_STALL && tls_accept(ctx, &d);
    while (good) {
        if (shared->data_mode == DATA_CUT && shared->stored_size >= 1000)
            break;
        uint8_t b[1024];
        int got = peer_read(&d, b, sizeof b);
        if (got <= 0) {
            shared->stored_cleanly = SSL_get_shutdown(d.ssl) & SSL_RECEIVED_SHUTDOWN;
            break;
        }
        if (shared->stored_size + (size_t)got > sizeof shared->stored)
            break;
        memcpy(shared->stored + shared->stored_size, b, (size_t)got);
        shared->stored_size += (size_t)got;
    }
    bool cut = !good || shared->data_mode == DATA_CUT;
    if (!cut && shared->stored_cleanly) {
        SSL_shutdown(d.ssl);
        shared->clean_data++;
    }
    data_close(&d);
    say(control, "%s", cut ? "426 Connection closed\r\n" : "226 Stored\r\n");
}

static bool ftp_folder(const char *path)
{
    return !strcmp(path, "/") || !strcmp(path, "/pub") || !strcmp(path, "docs") || !strcmp(path, "docs/deep");
}

static void ftp_session(SSL_CTX *ctx, peer_t *p, bool implicit)
{
    if (implicit && !tls_accept(ctx, p))
        return;
    int f = fault(p, "*greeting*");
    if (f == 2)
        return;
    if (!f)
        say(p, "220 Test FTP ready\r\n");
    char line[1024];
    while (get_line(p, line, sizeof line) >= 0) {
        note(line);
        f = fault(p, line);
        if (f == 2)
            return;
        if (f)
            continue;
        const char *arg = strchr(line, ' ') ? strchr(line, ' ') + 1 : "";
        if (!strcmp(line, "AUTH TLS")) {
            say(p, "234 Go ahead\r\n");
            if (!tls_accept(ctx, p))
                return;
        } else if (!strncmp(line, "USER ", 5)) {
            say(p, "331 Password please\r\n");
        } else if (!strncmp(line, "PASS ", 5)) {
            say(p, !strcmp(arg, shared->password) ? "230 Logged in\r\n" : "530 Login incorrect\r\n");
        } else if (!strcmp(line, "PBSZ 0") || !strcmp(line, "PROT P") || !strcmp(line, "TYPE I")) {
            say(p, "200 OK\r\n");
        } else if (!strncmp(line, "CWD ", 4)) {
            say(p, ftp_folder(arg) ? "250 Directory changed\r\n" : "550 No such directory\r\n");
        } else if (!strncmp(line, "SIZE ", 5)) {
            if (*shared->remote_name && !strcmp(arg, shared->remote_name))
                say(p, "213 %zu\r\n", shared->remote_size);
            else
                say(p, "550 No such file\r\n");
        } else if (!strcmp(line, "EPSV")) {
            say(p, "229 Entering Extended Passive Mode (|||%d|)\r\n", DATA_PORT);
        } else if (!strcmp(line, "MLSD")) {
            data_send(ctx, p, shared->listing, strlen(shared->listing));
        } else if (!strncmp(line, "RETR ", 5)) {
            if (strcmp(arg, shared->remote_name))
                say(p, "550 No such file\r\n");
            else
                data_send(ctx, p, shared->remote, shared->remote_size);
        } else if (!strncmp(line, "STOR ", 5)) {
            data_receive(ctx, p, arg);
        } else if (!strncmp(line, "RNFR ", 5)) {
            say(p, !strcmp(arg, shared->stored_name) ? "350 Ready\r\n" : "550 No such file\r\n");
        } else if (!strncmp(line, "RNTO ", 5)) {
            snprintf(shared->remote_name, sizeof shared->remote_name, "%s", arg);
            memcpy(shared->remote, shared->stored, shared->stored_size);
            shared->remote_size = shared->stored_size;
            say(p, "250 Renamed\r\n");
        } else if (!strncmp(line, "DELE ", 5)) {
            say(p, "250 Deleted\r\n");
        } else {
            say(p, "502 Not implemented\r\n");
        }
    }
    peer_close(p);
}

/* ---- IMAP and SMTP servers ---------------------------------------------- */

/* An IMAP quoted string with its escapes. */
static const char *quoted(const char *s, char *out, size_t cap)
{
    size_t n = 0;
    if (*s++ != '"')
        return NULL;
    while (*s && *s != '"') {
        if (*s == '\\')
            s++;
        if (!*s || n + 1 >= cap)
            return NULL;
        out[n++] = *s++;
    }
    out[n] = 0;
    return *s == '"' ? s + 1 : NULL;
}

static const message_t *message(unsigned uid, int *at)
{
    for (int i = 0; i < shared->messages; ++i)
        if (shared->message[i].uid == uid) {
            *at = i + 1;
            return &shared->message[i];
        }
    return NULL;
}

static void imap_session(peer_t *p)
{
    int f = fault(p, "*greeting*");
    if (f == 2)
        return;
    if (!f)
        say(p, "* OK [CAPABILITY IMAP4rev1] Test IMAP ready\r\n");
    char line[1024];
    while (get_line(p, line, sizeof line) >= 0) {
        note(line);
        f = fault(p, line);
        if (f == 2)
            return;
        if (f)
            continue;
        if (!strncmp(line, "A LOGIN ", 8)) {
            char user[128], password[128];
            const char *rest = quoted(line + 8, user, sizeof user);
            bool ok = rest && *rest == ' ' && quoted(rest + 1, password, sizeof password) &&
                      !strcmp(user, shared->user) && !strcmp(password, shared->password);
            say(p, ok ? "A OK LOGIN completed\r\n" : "A NO [AUTHENTICATIONFAILED] Invalid credentials\r\n");
        } else if (!strcmp(line, "A SELECT INBOX")) {
            say(p, "* FLAGS (\\Answered \\Flagged \\Seen)\r\n* %d EXISTS\r\n* 0 RECENT\r\n"
                   "* OK [UIDVALIDITY %u] UIDs valid\r\nA OK [READ-WRITE] SELECT completed\r\n",
                shared->messages, shared->validity);
        } else if (!strncmp(line, "A FETCH ", 8)) {
            int start = atoi(line + 8);
            for (int i = start > 0 ? start - 1 : 0; i < shared->messages; ++i) {
                const message_t *m = &shared->message[i];
                say(p, "* %d FETCH (UID %u FLAGS (%s) BODY[HEADER.FIELDS (FROM REPLY-TO SUBJECT DATE)] {%zu}\r\n",
                    i + 1, m->uid, m->flags, strlen(m->head));
                peer_write(p, m->head, strlen(m->head));
                say(p, ")\r\n");
            }
            say(p, "A OK FETCH completed\r\n");
        } else if (!strncmp(line, "A UID FETCH ", 12)) {
            int at = 0;
            const message_t *m = message((unsigned)strtoul(line + 12, NULL, 10), &at);
            if (m && strstr(line, "MESSAGE-ID")) {
                char id[192];
                snprintf(id, sizeof id, "Message-ID: %s\r\n\r\n", shared->message_id);
                say(p, "* %d FETCH (UID %u BODY[HEADER.FIELDS (MESSAGE-ID)] {%zu}\r\n%s)\r\n", at, m->uid,
                    strlen(id), id);
            } else if (m) {
                size_t n = shared->body_size < 12288 ? shared->body_size : 12288;
                say(p, "* %d FETCH (UID %u BODY[]<0> {%zu}\r\n", at, m->uid, n);
                peer_write(p, shared->body, n);
                say(p, ")\r\n");
            }
            say(p, "A OK UID FETCH completed\r\n");
        } else if (!strncmp(line, "A UID STORE ", 12)) {
            say(p, "A OK STORE completed\r\n");
        } else {
            say(p, "A BAD Unknown command\r\n");
        }
    }
    peer_close(p);
}

static size_t base64(const char *s, uint8_t *out, size_t cap)
{
    size_t n = strlen(s);
    if (!n || n % 4 || n / 4 * 3 >= cap)
        return 0;
    int k = EVP_DecodeBlock(out, (const unsigned char *)s, (int)n);
    if (k < 0)
        return 0;
    size_t pad = (s[n - 1] == '=') + (s[n - 2] == '=');
    out[(size_t)k - pad] = 0;
    return (size_t)k - pad;
}

static void smtp_session(peer_t *p)
{
    int f = fault(p, "*greeting*");
    if (f == 2)
        return;
    if (!f)
        say(p, "220 smtp.example.test ESMTP test\r\n");
    char line[1024];
    int step = 0; /* 1: the user comes next, 2: the password */
    bool user_ok = false;
    while (get_line(p, line, sizeof line) >= 0) {
        note(line);
        f = fault(p, line);
        if (f == 2)
            return;
        if (f)
            continue;
        uint8_t plain[256];
        if (step == 1) {
            user_ok = base64(line, plain, sizeof plain) && !strcmp((char *)plain, shared->user);
            step = 2;
            say(p, "334 UGFzc3dvcmQ6\r\n");
        } else if (step == 2) {
            bool ok = user_ok && base64(line, plain, sizeof plain) && !strcmp((char *)plain, shared->password);
            step = 0;
            say(p, ok ? "235 2.7.0 Accepted\r\n" : "535 5.7.8 Bad credentials\r\n");
        } else if (!strncmp(line, "EHLO ", 5)) {
            say(p, "250-smtp.example.test\r\n250-AUTH LOGIN PLAIN\r\n250 8BITMIME\r\n");
        } else if (!strcmp(line, "AUTH LOGIN")) {
            step = 1;
            say(p, "334 VXNlcm5hbWU6\r\n");
        } else if (!strncmp(line, "MAIL FROM:", 10) || !strncmp(line, "RCPT TO:", 8)) {
            say(p, "250 2.1.0 OK\r\n");
        } else if (!strcmp(line, "DATA")) {
            say(p, "354 End with .\r\n");
            shared->data_size = 0;
            while (get_line(p, line, sizeof line) >= 0 && strcmp(line, ".")) {
                size_t n = strlen(line);
                if (shared->data_size + n + 2 < sizeof shared->data) {
                    memcpy(shared->data + shared->data_size, line, n);
                    shared->data_size += n;
                    shared->data[shared->data_size++] = '\n';
                    shared->data[shared->data_size] = 0;
                }
            }
            note(".");
            f = fault(p, ".");
            if (f == 2)
                return;
            if (!f)
                say(p, "250 2.0.0 Queued\r\n");
        } else {
            say(p, "502 Not implemented\r\n");
        }
    }
    peer_close(p);
}

static void serve(int *listeners, SSL_CTX *ctx)
{
    signal(SIGPIPE, SIG_IGN);
    for (;;) {
        struct pollfd ready[4];
        for (int i = 0; i < 4; ++i)
            ready[i] = (struct pollfd){listeners[i], POLLIN, 0};
        if (lockstep_poll(ready, 4, -1) <= 0)
            continue;
        for (int i = 0; i < 4; ++i) {
            if (!(ready[i].revents & POLLIN))
                continue;
            int fd = accept(ready[i].fd, NULL, NULL);
            if (fd < 0)
                continue;
            lockstep_accepted(fd);
            hang_guard(fd);
            shared->connections++;
            peer_t p = {NULL, fd};
            if (i < 2)
                ftp_session(ctx, &p, i == 1);
            else if (tls_accept(ctx, &p) && i == 2)
                imap_session(&p);
            else if (p.ssl && SSL_is_init_finished(p.ssl))
                smtp_session(&p);
            tls_free(&p);
            lockstep_closing(fd);
            close(fd);
            data_drain();
        }
    }
}

static int listener(uint16_t *port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof a;
    REQUIRE(fd >= 0 && !bind(fd, (struct sockaddr *)&a, sizeof a) && !listen(fd, 8));
    REQUIRE(!getsockname(fd, (struct sockaddr *)&a, &size));
    *port = ntohs(a.sin_port);
    return fd;
}

static void stop_server(void)
{
    if (server_pid > 0) {
        kill(server_pid, SIGKILL);
        waitpid(server_pid, NULL, 0);
        server_pid = 0;
    }
}

static void start_server(const char *cert, const char *key)
{
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(ctx);
    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
    REQUIRE(SSL_CTX_set_ciphersuites(ctx, "TLS_CHACHA20_POLY1305_SHA256"));
    REQUIRE(SSL_CTX_set1_groups_list(ctx, "X25519"));
    /* No session tickets: the client never reads after an upload, and a
     * POSIX close with unread bytes resets the connection, which would cut
     * what the server has not read yet. The native stack sends FIN after
     * the queued bytes either way. */
    REQUIRE(SSL_CTX_set_num_tickets(ctx, 0));
    REQUIRE(SSL_CTX_use_certificate_chain_file(ctx, cert) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) == 1);
    int listeners[4] = {listener(&ftp_port), listener(&ftps_port), listener(&imap_port), listener(&smtp_port)};
    data_listener = listener(&data_port);
    /* A port that refuses: bound, then closed. */
    close(listener(&dead_port));
    fflush(stdout);
    int worker = lockstep_spawn();
    server_pid = fork();
    REQUIRE(server_pid >= 0);
    if (!server_pid) {
        lockstep_become(worker);
        serve(listeners, ctx);
        _exit(0);
    }
    atexit(stop_server);
    for (int i = 0; i < 4; ++i)
        close(listeners[i]);
    close(data_listener);
    SSL_CTX_free(ctx);
}

static void fault_raw(const char *on, const void *reply, size_t n, int after)
{
    snprintf(shared->fault.on, sizeof shared->fault.on, "%s", on);
    REQUIRE(n <= sizeof shared->fault.reply);
    if (n)
        memcpy(shared->fault.reply, reply, n);
    shared->fault.size = n;
    shared->fault.after = after;
    shared->fault.armed = true;
}

static void fault_set(const char *on, const char *reply, int after)
{
    fault_raw(on, reply, strlen(reply), after);
}

static void fresh(void)
{
    shared->fault.armed = false;
    shared->data_mode = DATA_OK;
    shared->connections = 0;
    shared->clean_data = 0;
    shared->log_size = 0;
    shared->log[0] = 0;
    shared->data_size = 0;
    shared->data[0] = 0;
    shared->stored_size = 0;
    shared->stored_name[0] = 0;
}

/* ---- Platform hooks ------------------------------------------------------ */

static bool stop_requested;
static int ready_result;

bool interrupted(void)
{
    return stop_requested;
}

int network_ready(void)
{
    return ready_result;
}

void svc_random(void *out_bytes, size_t size)
{
    REQUIRE(RAND_bytes(out_bytes, (int)size) == 1);
}

int64_t svc_utc(void)
{
    return time(NULL);
}

/* The clock directory.c stamps new entries with. */
bool os_time(os_time_t *t)
{
    *t = (os_time_t){.year = 2026, .month = 12, .day = 21, .hour = 10, .minute = 20, .second = 30};
    return true;
}

/* The accounts files the card would hold. Their loader stays a stand-in:
 * the native file calls keep /accounts hidden. */
static const char *mail_ini, *ftp_ini;

int profile_load(const char *file, char *out, size_t cap)
{
    const char *text = !strcmp(file, "mail.ini") ? mail_ini : !strcmp(file, "ftp.ini") ? ftp_ini : NULL;
    if (!text || strlen(text) >= cap)
        return -1;
    strcpy(out, text);
    return (int)strlen(text);
}

bool profile_store(const char *id, const char *contents)
{
    (void)id;
    (void)contents;
    return false;
}

/* Mail and FTP play nothing: the real music_command (svc/music.c) finds
 * the player stopped. */
bool play_nami(const os_track_t *tracks, int count, int first)
{
    (void)tracks;
    (void)count;
    (void)first;
    return false;
}

bool play_facts(play_facts_t *out)
{
    *out = (play_facts_t){.version = 1};
    return true;
}

void play_pause(bool pause)
{
    (void)pause;
}

void play_step(int by)
{
    (void)by;
}

void play_stop(void)
{
}

/* ---- Running fibers ------------------------------------------------------ */

static uint32_t real_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static uint32_t virtual_ms;
/* Cancel the request after this many virtual ms. */
static uint32_t cancel_after;
/* Ask the room for the lent page back after this many virtual ms, as the
 * app host does when the user leaves the app. Asked again until it is
 * back. */
static uint32_t recall_after;
static bool recalled;
/* Leases out when the recall was first asked, so a test knows it caught
 * the service holding its lease. */
static unsigned held_at_recall;

/* Step until done, on a virtual clock in lockstep with the server
 * (lockstep.h): the fiber runs only while the server owes it nothing, and
 * the clock moves 1 ms when the fiber waits for time, so a slow or busy
 * host runs the same request, only slower. */
static void drive(s3_fiber_t *f)
{
    uint32_t real = real_ms(), from = virtual_ms;
    unsigned steps = 0; /* at this virtual ms */
    for (;;) {
        if (real_ms() - real >= 60000) /* a hang, not a slow host */
            lockstep_report();
        REQUIRE(real_ms() - real < 60000);
        if (!lockstep_quiet()) {
            usleep(20);
            continue;
        }
        lockstep_set_now(virtual_ms);
        s3_fiber_state_t s = s3_fiber_step(f, virtual_ms);
        if (s != S3_FIBER_PARKED && s != S3_FIBER_READY)
            return;
        uint32_t ran = virtual_ms - from;
        if (recall_after && ran >= recall_after && !recalled && !held_at_recall)
            held_at_recall = svc_room_stats().leases;
        if (recall_after && ran >= recall_after && svc_room_recall()) {
            recall_after = 0;
            recalled = true;
        }
        if (cancel_after && ran >= cancel_after) {
            cancel_after = 0;
            /* As the job layer would: the flag, and the fiber's wait ends. */
            stop_requested = true;
            s3_fiber_cancel(f);
        }
        if (s3_fiber_due(f, virtual_ms) || ++steps >= 64) {
            ++virtual_ms;
            steps = 0;
        }
    }
}

static uint8_t stack[16384] __attribute__((aligned(16)));
static s3_fiber_t fiber;
static char out[OUT + 1];
static direct_t job;
static char input[1024];

static int run_direct(void *arg)
{
    (void)arg;
    return direct_run(&job);
}

/* As connect.c starts a job: input copied, a fresh output of `limit`. */
static int request(const char *app, const char *action, const char *text, size_t limit)
{
    REQUIRE(strlen(text) < sizeof input && limit <= OUT);
    strcpy(input, text);
    memset(out, 0, sizeof out);
    job = (direct_t){.app = app, .action = action, .input = input, .out = out, .limit = limit};
    REQUIRE(s3_fiber_start(&fiber, stack, sizeof stack, run_direct, NULL));
    drive(&fiber);
    stop_requested = false;
    /* What the client sent last, a DELE it does not wait on, is read
     * before the test looks at the server. */
    for (uint32_t real = real_ms(); !lockstep_settled();) {
        if (real_ms() - real >= 60000)
            lockstep_report();
        REQUIRE(real_ms() - real < 60000);
        usleep(20);
    }
    CHECK_EQ(fiber.state, S3_FIBER_DONE);
    CHECK_EQ(svc_posix_open_count(), 0);
    CHECK_EQ(svc_direct_used(), 0);
    svc_room_stats_t room = svc_room_stats();
    CHECK_EQ(room.leases, 0);
    CHECK_EQ(room.used, 0);
    return fiber.result;
}

/* ---- Mail ------------------------------------------------------------------ */

static const char *const mail_good = "[profile]\nname=Home\nhost=mail.example.test\nsmtp=smtp.example.test\n"
                                     "user=reader@example.test\npassword=pa \"ss\\word\nsend=1\n";

static void mailbox(void)
{
    shared->messages = 3;
    shared->validity = 777;
    snprintf(shared->user, sizeof shared->user, "reader@example.test");
    snprintf(shared->password, sizeof shared->password, "pa \"ss\\word");
    static const message_t m[3] = {
        {41, "\\Seen",
         "From: =?UTF-8?Q?Ola_Mazur?= <ola@example.test>\r\nSubject: =?UTF-8?B?Q3plxZvEhyE=?=\r\n"
         "Date: Fri, 18 Dec 2026 11:21:49 +0100\r\n\r\n"},
        {42, "",
         "From: \"Team\" <team@example.test>\r\nReply-To: <replies@example.test>\r\n"
         "Subject: Plan for\r\n the week\r\nDate: Sat, 19 Dec 2026 08:05:00 +0000\r\n\r\n"},
        {43, "\\Seen \\Flagged", "From: plain@example.test\r\nSubject: =?utf-8?q?a_b=3F?= tail\r\n\r\n"},
    };
    memcpy(shared->message, m, sizeof m);
    snprintf(shared->message_id, sizeof shared->message_id, "<m43@example.test>");
}

static void body(const char *text)
{
    size_t n = strlen(text);
    REQUIRE(n <= sizeof shared->body);
    memcpy(shared->body, text, n);
    shared->body_size = n;
}

static void mail_list(void)
{
    fresh();
    int n = request("mail", "list", "", 8191);
    CHECK_EQ(n, (int)strlen(out));
    /* Newest first, words decoded, Reply-To as the address, u for unseen and * for flagged. */
    CHECK(!strcmp(out, "plain@example.test\ta b? tail\t\t*\tplain@example.test\t777:43\n"
                       "Team\tPlan for the week\t08:05\tu\treplies@example.test\t777:42\n"
                       "Ola Mazur\tCze\xc5\x9b\xc4\x87!\t11:21\t\tola@example.test\t777:41\n"));
    if (strcmp(out, "plain@example.test\ta b? tail\t\t*\tplain@example.test\t777:43\n"
                    "Team\tPlan for the week\t08:05\tu\treplies@example.test\t777:42\n"
                    "Ola Mazur\tCze\xc5\x9b\xc4\x87!\t11:21\t\tola@example.test\t777:41\n"))
        printf("list: %s\n", out);
    CHECK(!strcmp(shared->log, "A LOGIN \"reader@example.test\" \"pa \\\"ss\\\\word\"\nA SELECT INBOX\n"
                               "A FETCH 1:* (UID FLAGS BODY.PEEK[HEADER.FIELDS (FROM REPLY-TO SUBJECT DATE)])\n"));
    CHECK_EQ(shared->connections, 1);
    /* An empty mailbox. */
    fresh();
    shared->messages = 0;
    CHECK_EQ(request("mail", "list", "", 8191), 0);
    CHECK(!out[0] && !strstr(shared->log, "FETCH"));
    shared->messages = 3;
    /* Only whole rows that fit: the oldest comes first from the server. */
    fresh();
    CHECK_EQ(request("mail", "list", "", 70), 50);
    CHECK(!strcmp(out, "Ola Mazur\tCze\xc5\x9b\xc4\x87!\t11:21\t\tola@example.test\t777:41\n"));
}

/* Nested multipart, one level deeper each time. mime() reads down to
 * depth 4, so the text at depth 5 is never shown. */
static void nested(char *s, size_t cap, int levels, const char *leaf)
{
    static char inner[4096], next[4096];
    snprintf(inner, sizeof inner, "Content-Type: text/plain\r\n\r\n%s\r\n", leaf);
    for (int i = levels; i > 0; --i) {
        int written = snprintf(
            next, sizeof next,
            "Content-Type: multipart/mixed; boundary=\"b%d\"\r\n\r\npreamble\r\n--b%d\r\n%s--b%d--\r\n", i,
            i, inner, i);
        CHECK(written > 0 && (size_t)written < sizeof next);
        memcpy(inner, next, sizeof inner);
    }
    snprintf(s, cap, "%s", inner);
}

static void mail_read(void)
{
    static const struct {
        const char *body, *want;
    } cases[] = {
        {"Content-Type: text/plain\r\n\r\nHello there.\r\n", "Hello there.\n"},
        {"Subject: x\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\nCze=C5=9B=c4=87 a=\r\nb =3D\r\n",
         "Cze\xc5\x9b\xc4\x87 ab =\n"},
        {"Content-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n"
         "WmHFvMOzxYLEhyBn\r\nxJnFm2zEhSBqYcW6\r\nxYQ=\r\n",
         "Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87 g\xc4\x99\xc5\x9bl\xc4\x85 ja\xc5\xba\xc5\x84"},
        /* Junk inside base64 is skipped, and a missing pad is fine. */
        {"Content-Transfer-Encoding: BASE64\r\n\r\nSGVs*bG8g!d29y\nbGQ\r\n", "Hello world"},
        {"Content-Type: text/html\r\n\r\n<p>One &amp; <b>two</b></p>", "One & two"},
        {"Content-Type: multipart/alternative; boundary=\"alt\"\r\n\r\n--alt\r\nContent-Type: text/plain\r\n"
         "Content-Transfer-Encoding: quoted-printable\r\n\r\nPlain =E2=9C=93\r\n--alt\r\nContent-Type: text/html\r\n\r\n"
         "<p>HTML</p>\r\n--alt--\r\n",
         "Plain \xe2\x9c\x93\n"},
        /* The attachment comes first and is skipped. */
        {"Content-Type: multipart/mixed; boundary=m\r\n\r\n--m\r\nContent-Type: text/plain\r\n"
         "Content-Disposition: attachment; filename=a.txt\r\n\r\nsecret\r\n--m\r\nContent-Type: text/plain\r\n\r\n"
         "Body\r\n--m--\r\n",
         "Body\n"},
        /* Images are never shown, and a part without a body is skipped. */
        {"Content-Type: multipart/mixed; boundary=m\r\n\r\n--m\r\nContent-Type: image/png\r\n\r\nPNG\r\n--m\r\n"
         "Content-Type: text/plain\r\n--m--\r\n",
         ""},
        {"Content-Type: multipart/mixed\r\n\r\nno boundary\r\n", ""},
        {"no header end", ""},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        fresh();
        body(cases[i].body);
        int n = request("mail", "read", "777:42", 8191);
        CHECK_EQ(n, (int)strlen(cases[i].want));
        if (strcmp(out, cases[i].want))
            printf("read case %zu: [%s]\n", i, out);
        CHECK(!strcmp(out, cases[i].want));
    }
    CHECK(strstr(shared->log, "A UID FETCH 42 (UID BODY[]<0.12288>)\n"));

    /* Depth 4 is read, depth 5 is not. */
    static char deep[8192];
    nested(deep, sizeof deep, 4, "four levels");
    fresh();
    body(deep);
    CHECK(request("mail", "read", "777:42", 8191) > 0);
    CHECK(!strcmp(out, "four levels\n"));
    nested(deep, sizeof deep, 5, "five levels");
    fresh();
    body(deep);
    CHECK_EQ(request("mail", "read", "777:42", 8191), 0);

    /* A literal longer than 12,288 bytes: the prefix is kept, the rest skipped. */
    static char big[FAULT_MAX];
    size_t total = 20000;
    size_t at = (size_t)snprintf(big, sizeof big, "* 2 FETCH (UID 42 BODY[]<0> {%zu}\r\n", total);
    size_t end = at + total;
    at += (size_t)snprintf(big + at, sizeof big - at, "Content-Type: text/plain\r\n\r\n");
    while (at < end)
        big[at++] = 'x';
    at += (size_t)snprintf(big + at, sizeof big - at, ")\r\nA OK done\r\n");
    fresh();
    fault_raw("A UID FETCH", big, at, GO_ON);
    CHECK_EQ(request("mail", "read", "777:42", OUT), 12288 - 28);

    /* Another UIDVALIDITY, a message that is gone, bad input. */
    CHECK_EQ(request("mail", "read", "776:42", 8191), OS_CHANGED);
    CHECK_EQ(request("mail", "read", "777:99", 8191), OS_CHANGED);
    CHECK_EQ(request("mail", "read", "777:x", 8191), OS_CHANGED);
    CHECK_EQ(request("mail", "read", "777:12345678901", 8191), OS_CHANGED);
}

/* Malformed literals and replies: each ends the request with an error. */
static void mail_malformed(void)
{
    static char long_line[1400];
    memset(long_line, 0, sizeof long_line);
    strcpy(long_line, "* OK [UIDVALIDITY 777] ");
    memset(long_line + strlen(long_line), 'x', 1200);
    strcat(long_line, "\r\nA OK\r\n");
    const struct {
        const char *on, *reply;
        int after, want;
    } cases[] = {
        {"A UID FETCH", "* 2 FETCH (UID 42 BODY[]<0> {abc}\r\nA OK\r\n", GO_ON, OS_FAILED_REQUEST},
        {"A UID FETCH", "* 2 FETCH (UID 42 BODY[]<0> {12\r\nA OK\r\n", GO_ON, OS_FAILED_REQUEST},
        {"A UID FETCH", "* 2 FETCH (UID 42 BODY[]<0> {200000}\r\nxx", GO_ON, OS_FAILED_REQUEST},
        {"A UID FETCH", "* 2 FETCH (UID 42 BODY[]<0> {-1}\r\nA OK\r\n", GO_ON, OS_FAILED_REQUEST},
        /* The literal ends early: the connection is cut. */
        {"A UID FETCH", "* 2 FETCH (UID 42 BODY[]<0> {500}\r\nContent-Type: text/plain\r\n\r\nshort", CUT,
         OS_FAILED_REQUEST},
        /* A tagged NO, or no literal at all. */
        {"A UID FETCH", "A NO no such message\r\n", GO_ON, OS_FAILED_REQUEST},
        {"A UID FETCH", "* 2 FETCH (UID 42 FLAGS (\\Seen))\r\nA OK\r\n", GO_ON, OS_CHANGED},
        {"*greeting*", "* BYE go away\r\n", GO_ON, OS_FAILED_REQUEST},
        {"*greeting*", "", CUT, OS_FAILED_REQUEST},
        {"A LOGIN", "A NO [AUTHENTICATIONFAILED] no\r\n", GO_ON, OS_DENIED},
        {"A LOGIN", "A BAD what\r\n", GO_ON, OS_DENIED},
        {"A SELECT", "A NO no mailbox\r\n", GO_ON, OS_FAILED_REQUEST},
        /* No UIDVALIDITY in a SELECT that worked, or one too long. */
        {"A SELECT", "* 3 EXISTS\r\nA OK done\r\n", GO_ON, OS_FAILED_REQUEST},
        {"A SELECT", "* 3 EXISTS\r\n* OK [UIDVALIDITY 12345678901] x\r\nA OK\r\n", GO_ON, OS_FAILED_REQUEST},
        {"A SELECT", "* 3 EXISTS\r\n", CUT, OS_FAILED_REQUEST},
        /* A line longer than mail.c's 1,024-byte buffer. */
        {"A SELECT", long_line, GO_ON, OS_FAILED_REQUEST},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        fresh();
        body("Content-Type: text/plain\r\n\r\nfine\r\n");
        fault_set(cases[i].on, cases[i].reply, cases[i].after);
        int r = request("mail", "read", "777:42", 8191);
        if (r != cases[i].want)
            printf("malformed case %zu\n", i);
        CHECK_EQ(r, cases[i].want);
    }
    /* A list whose second literal is malformed fails as a whole. */
    fresh();
    fault_set("A FETCH", "* 1 FETCH (UID 41 FLAGS () BODY[HEADER.FIELDS (FROM)] {24}\r\n"
                         "From: a@example.test\r\n\r\n)\r\n* 2 FETCH (UID 42 {x}\r\nA OK\r\n", GO_ON);
    CHECK_EQ(request("mail", "list", "", 8191), OS_FAILED_REQUEST);
}

static void mail_star(void)
{
    fresh();
    CHECK_EQ(request("mail", "star", "777:42\t1", 8191), 0);
    CHECK(strstr(shared->log, "A UID STORE 42 +FLAGS.SILENT (\\Flagged)\n"));
    fresh();
    CHECK_EQ(request("mail", "star", "777:42\t0", 8191), 0);
    CHECK(strstr(shared->log, "A UID STORE 42 -FLAGS.SILENT (\\Flagged)\n"));
    CHECK_EQ(request("mail", "star", "777:42\t2", 8191), OS_DENIED);
    CHECK_EQ(request("mail", "star", "770:42\t1", 8191), OS_CHANGED);
    fresh();
    fault_set("A UID STORE", "A NO read-only\r\n", GO_ON);
    CHECK_EQ(request("mail", "star", "777:42\t1", 8191), OS_FAILED_REQUEST);
}

/* The DATA lines after the header, base64 decoded. */
static void sent_body(char *to, size_t cap)
{
    const char *p = strstr(shared->data, "\n\n");
    size_t n = 0;
    to[0] = 0;
    for (p = p ? p + 2 : ""; *p;) {
        char line[128];
        size_t k = strcspn(p, "\n");
        if (k >= sizeof line)
            return;
        memcpy(line, p, k);
        line[k] = 0;
        uint8_t plain[128];
        size_t got = base64(line, plain, sizeof plain);
        if (n + got >= cap)
            return;
        memcpy(to + n, plain, got);
        n += got;
        to[n] = 0;
        p += k + (p[k] == '\n');
    }
}

/* The Subject field's encoded words, joined. */
static void sent_subject(char *to, size_t cap)
{
    size_t n = 0;
    to[0] = 0;
    const char *p = strstr(shared->data, "Subject:");
    while (p && (p = strstr(p, "=?UTF-8?B?"))) {
        p += 10;
        char word[128];
        size_t k = strcspn(p, "?");
        if (k >= sizeof word)
            return;
        memcpy(word, p, k);
        word[k] = 0;
        uint8_t plain[128];
        size_t got = base64(word, plain, sizeof plain);
        if (n + got >= cap)
            return;
        memcpy(to + n, plain, got);
        n += got;
        to[n] = 0;
        p += k;
        if (strncmp(p, "?=\n =?", 6))
            break;
    }
}

static void mail_send(void)
{
    const char *subject = "Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87 g\xc4\x99\xc5\x9bl\xc4\x85 ja\xc5\xba\xc5\x84, "
                          "i jeszcze raz za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87 g\xc4\x99\xc5\x9bl\xc4\x85";
    char text[512], got[512];
    snprintf(text, sizeof text, "friend@example.test\t%s\t\nFirst line\nSecond line, a bit longer than "
                                "fifty-seven bytes so it takes two base64 lines.",
             subject);
    fresh();
    CHECK_EQ(request("mail", "send", text, 8191), 0);
    CHECK_EQ(shared->connections, 1);
    CHECK(!strncmp(shared->log, "EHLO sumios.local\nAUTH LOGIN\ncmVhZGVyQGV4YW1wbGUudGVzdA==\n", 57));
    CHECK(strstr(shared->log, "\nMAIL FROM:<reader@example.test>\nRCPT TO:<friend@example.test>\nDATA\n.\n"));
    CHECK(!strncmp(shared->data, "From: reader@example.test\nTo: friend@example.test\nSubject: =?UTF-8?B?", 68));
    CHECK(strstr(shared->data, "\nMIME-Version: 1.0\nContent-Type: text/plain; charset=UTF-8\n"
                               "Content-Transfer-Encoding: base64\n\n"));
    CHECK(!strstr(shared->data, "In-Reply-To"));
    /* Split into several encoded words, never inside a character. */
    sent_subject(got, sizeof got);
    CHECK(!strcmp(got, subject));
    CHECK(strstr(shared->data, "?=\n =?UTF-8?B?"));
    sent_body(got, sizeof got);
    CHECK(!strcmp(got, strchr(text, '\n') + 1));

    /* A reply: the Message-ID from IMAP, then SMTP. */
    fresh();
    CHECK_EQ(request("mail", "send", "friend@example.test\tRe: Plan\t777:43\nYes.", 8191), 0);
    CHECK_EQ(shared->connections, 2);
    CHECK(strstr(shared->log, "A UID FETCH 43 (UID BODY.PEEK[HEADER.FIELDS (MESSAGE-ID)])\n"));
    CHECK(strstr(shared->data, "\nIn-Reply-To: <m43@example.test>\n"));
    /* A Message-ID that would break the header is left out. */
    snprintf(shared->message_id, sizeof shared->message_id, "<a b@example.test>");
    fresh();
    CHECK_EQ(request("mail", "send", "friend@example.test\tRe: Plan\t777:43\nYes.", 8191), 0);
    CHECK(!strstr(shared->data, "In-Reply-To"));
    snprintf(shared->message_id, sizeof shared->message_id, "<m43@example.test>");
    /* Replying to a message that is gone sends nothing. */
    fresh();
    CHECK_EQ(request("mail", "send", "friend@example.test\tRe\t777:99\nYes.", 8191), OS_CHANGED);
    CHECK_EQ(shared->connections, 1);

    /* Refused input, before any connection. */
    fresh();
    static const char *const refused[] = {
        "friend@example.test\tHi\nBody",
        "friend@example.test\tHi\t\n",
        "friend\tHi\t\nBody",
        "a@b@example.test\tHi\t\nBody",
        "friend@example.test>\r\nRCPT TO:<x@example.test\tHi\t\nBody",
        "friend@example.test\tHi\rBcc: x@example.test\t\nBody",
    };
    for (size_t i = 0; i < sizeof refused / sizeof *refused; ++i)
        CHECK_EQ(request("mail", "send", refused[i], 8191), OS_DENIED);
    CHECK_EQ(shared->connections, 0);
    /* Sending is off in the profile. */
    mail_ini = "[profile]\nname=Home\nhost=mail.example.test\nuser=reader@example.test\npassword=p\n";
    CHECK_EQ(request("mail", "send", "friend@example.test\tHi\t\nBody", 8191), OS_DENIED);
    mail_ini = mail_good;

    /* Server errors at each step. */
    static const struct {
        const char *on, *reply;
        int after, want;
    } cases[] = {
        {"*greeting*", "554 No service\r\n", GO_ON, OS_DENIED},
        {"EHLO", "502 No\r\n", GO_ON, OS_DENIED},
        {"AUTH LOGIN", "504 Unrecognized\r\n", GO_ON, OS_DENIED},
        {"MAIL FROM", "550 Not you\r\n", GO_ON, OS_FAILED_REQUEST},
        {"RCPT TO", "550 No such user\r\n", GO_ON, OS_FAILED_REQUEST},
        {"RCPT TO", "251 Forwarding\r\n", GO_ON, 0},
        {"DATA", "554 No\r\n", GO_ON, OS_FAILED_REQUEST},
        {".", "552 Too big\r\n", GO_ON, OS_FAILED_REQUEST},
        {".", "", CUT, OS_FAILED_REQUEST},
        {"RCPT TO", "", CUT, OS_FAILED_REQUEST},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        fresh();
        fault_set(cases[i].on, cases[i].reply, cases[i].after);
        int r = request("mail", "send", "friend@example.test\tHi\t\nBody", 8191);
        if (r != cases[i].want)
            printf("smtp case %zu\n", i);
        CHECK_EQ(r, cases[i].want);
    }
    /* A wrong password, for SMTP and IMAP. */
    fresh();
    snprintf(shared->password, sizeof shared->password, "other");
    CHECK_EQ(request("mail", "send", "friend@example.test\tHi\t\nBody", 8191), OS_DENIED);
    CHECK_EQ(request("mail", "list", "", 8191), OS_DENIED);
    snprintf(shared->password, sizeof shared->password, "pa \"ss\\word");
}

static void mail_waits(void)
{
    /* A server that stops answering: 9 s per wait, on virtual time. */
    fresh();
    fault_set("A SELECT", "* 3 EXISTS\r\n", STALL);
    uint32_t from = virtual_ms;
    CHECK_EQ(request("mail", "list", "", 8191), OS_FAILED_REQUEST);
    CHECK(virtual_ms - from >= 9000 && virtual_ms - from < 20000);
    /* In the middle of a literal. */
    fresh();
    fault_set("A UID FETCH", "* 2 FETCH (UID 42 BODY[]<0> {900}\r\nContent-Type: text/plain\r\n\r\npart", STALL);
    from = virtual_ms;
    CHECK_EQ(request("mail", "read", "777:42", 8191), OS_FAILED_REQUEST);
    CHECK(virtual_ms - from >= 9000 && virtual_ms - from < 20000);
    /* SMTP after DATA. */
    fresh();
    fault_set(".", "", STALL);
    from = virtual_ms;
    CHECK_EQ(request("mail", "send", "friend@example.test\tHi\t\nBody", 8191), OS_FAILED_REQUEST);
    CHECK(virtual_ms - from >= 9000 && virtual_ms - from < 20000);
    /* Cancelled while it waits: it ends at once. */
    fresh();
    fault_set("A FETCH", "* 1 FETCH (UID 41 FLAGS () BODY[HEADER.FIELDS (FROM)] {300}\r\nFrom: a", STALL);
    cancel_after = 300;
    from = virtual_ms;
    CHECK(request("mail", "list", "", 8191) < 0);
    CHECK(virtual_ms - from < 2000);
    fresh();
    fault_set("RCPT TO", "", STALL);
    cancel_after = 300;
    from = virtual_ms;
    CHECK(request("mail", "send", "friend@example.test\tHi\t\nBody", 8191) < 0);
    CHECK(virtual_ms - from < 2000);
    CHECK(!strstr(shared->log, "DATA"));
    /* The next request works. */
    fresh();
    CHECK(request("mail", "list", "", 8191) > 0);
    /* Offline, unconfigured and unknown actions. */
    ready_result = OS_OFFLINE;
    CHECK_EQ(request("mail", "list", "", 8191), OS_OFFLINE);
    ready_result = 0;
    CHECK_EQ(request("mail", "delete", "777:42", 8191), OS_DENIED);
    mail_ini = NULL;
    CHECK_EQ(request("mail", "list", "", 8191), OS_UNCONFIGURED);
    mail_ini = "[profile]\nname=Home\nhost=mail.example.test\nuser=u\npassword=p\nsend=1\n";
    CHECK_EQ(request("mail", "list", "", 8191), OS_UNCONFIGURED);
    mail_ini = mail_good;
}

/* ---- FTP ------------------------------------------------------------------- */

static const char *const ftp_good = "[profile]\nname=Files\nhost=ftp.example.test\nuser=files\npassword=secret 1\n"
                                    "root=/pub\nupload=1\n";

static uint8_t content[FILE_MAX];

static void remote(const char *name, size_t size)
{
    snprintf(shared->remote_name, sizeof shared->remote_name, "%s", name);
    for (size_t i = 0; i < size; ++i)
        content[i] = (uint8_t)(i * 7 + i / 251);
    memcpy(shared->remote, content, size);
    shared->remote_size = size;
}

static bool local(const char *path, const void *bytes, size_t size)
{
    os_file_t *f = os_open(path, OS_WRITE);
    bool ok = f && os_write(f, bytes, size);
    ok = f && os_close(f) && ok;
    s3_files_release();
    return ok;
}

/* The local copy is exactly the server's file, stamped with os_time. */
static bool same(const char *path, size_t size)
{
    os_entry_t e;
    if (!os_look(path, &e) || e.size != size || e.changed != STAMP) {
        s3_files_release();
        return false;
    }
    static uint8_t b[FILE_MAX];
    os_file_t *f = os_open(path, OS_READ);
    bool ok = f && os_read(f, b, sizeof b) == size && (!size || !memcmp(b, shared->remote, size));
    s3_files_release();
    return ok;
}

static bool gone(const char *path)
{
    os_entry_t e;
    bool missing = !os_look(path, &e) && os_error() == OS_NOT_FOUND;
    s3_files_release();
    return missing;
}

static uint32_t free_kb(void)
{
    uint32_t available = 0, total;
    REQUIRE(os_space(&available, &total));
    s3_files_release();
    return available;
}

/* The FTP server checks the same fields as the mail servers. */
static void as_ftp(void)
{
    snprintf(shared->user, sizeof shared->user, "files");
    snprintf(shared->password, sizeof shared->password, "secret 1");
}

static void ftp_list(void)
{
    as_ftp();
    char listing[4096];
    size_t n = (size_t)snprintf(listing, sizeof listing,
                                "type=cdir;perm=el; .\r\ntype=dir;modify=20261221; docs\r\n"
                                "type=file;size=5000; a.txt\r\nTYPE=File;Size=3; B.TXT\r\n"
                                "type=file; nosize\r\ntype=file;size=12x; bad\r\ntype=file;size=1; ../up\r\n"
                                "type=file;size=1; a/b\r\ntype=file;size=1; .hidden\r\ntype=OS.unix=slink; l\r\n"
                                "no facts\r\n");
    for (int i = 0; i < 45; ++i)
        n += (size_t)snprintf(listing + n, sizeof listing - n, "type=file;size=%d; f%02d\r\n", i, i);
    memcpy(shared->listing, listing, n + 1);
    fresh();
    int got = request("ftp", "list", "0\n", 8191);
    CHECK_EQ(got, (int)strlen(out));
    CHECK(!strncmp(out, "docs\tdir\t0\na.txt\tfile\t5000\nB.TXT\tfile\t3\nnosize\tfile\t0\nf00\tfile\t0\n", 64));
    /* At most 40 rows. */
    int rows = 0;
    for (const char *p = out; (p = strchr(p, '\n')); ++p)
        ++rows;
    CHECK_EQ(rows, 40);
    CHECK(strstr(out, "f35\tfile\t35\n") && !strstr(out, "f36"));
    CHECK(!strcmp(shared->log, "AUTH TLS\nUSER files\nPASS secret 1\nPBSZ 0\nPROT P\nTYPE I\nCWD /pub\nEPSV\nMLSD\n"));
    CHECK_EQ(shared->clean_data, 1);
    /* A folder inside the root. */
    fresh();
    CHECK(request("ftp", "list", "0\ndocs/deep", 8191) > 0);
    CHECK(strstr(shared->log, "CWD /pub\nCWD docs/deep\nEPSV\n"));
    fresh();
    CHECK_EQ(request("ftp", "list", "0\nmissing", 8191), OS_CHANGED);
    /* Implicit TLS on 990. */
    ftp_ini = "[profile]\nname=Files\nhost=ftp.example.test\nuser=files\npassword=secret 1\nimplicit=1\n";
    fresh();
    CHECK(request("ftp", "list", "0\n", 8191) > 0);
    CHECK(!strncmp(shared->log, "USER files\n", 11) && strstr(shared->log, "CWD /\n"));
    ftp_ini = ftp_good;
    /* Too small an output keeps the rows that fit. */
    fresh();
    CHECK_EQ(request("ftp", "list", "0\n", 30), 27);
}

static void ftp_get(void)
{
    ram_card_format();
    uint32_t empty = free_kb();
    remote("a.txt", 5000);
    fresh();
    CHECK_EQ(request("ftp", "get", "0\na.txt\n5000", 8191), 0);
    CHECK(same("/ftp/a.txt", 5000));
    CHECK(!strcmp(shared->log, "AUTH TLS\nUSER files\nPASS secret 1\nPBSZ 0\nPROT P\nTYPE I\nCWD /pub\n"
                               "SIZE a.txt\nEPSV\nRETR a.txt\n"));
    CHECK_EQ(shared->clean_data, 1);
    /* The /ftp folder takes a cluster, the file ten. */
    CHECK_EQ(free_kb(), empty - 5 - 1);
    /* A file that is already there is never replaced, and nothing is fetched. */
    fresh();
    CHECK_EQ(request("ftp", "get", "0\na.txt\n5000", 8191), OS_CHANGED);
    CHECK(!strstr(shared->log, "RETR"));
    /* From a folder, and an empty file. */
    remote("e.bin", 0);
    fresh();
    CHECK_EQ(request("ftp", "get", "0\ndocs/e.bin\n0", 8191), 0);
    CHECK(strstr(shared->log, "CWD /pub\nCWD docs\nSIZE e.bin\n"));
    CHECK(same("/ftp/e.bin", 0));

    /* The size the app expected is not the server's. */
    remote("a2.txt", 5000);
    fresh();
    CHECK_EQ(request("ftp", "get", "0\nb.txt\n5000", 8191), OS_CHANGED);
    fresh();
    CHECK_EQ(request("ftp", "get", "0\na2.txt\n4999", 8191), OS_CHANGED);

    /* Data that is cut, too long, too short or not TLS: nothing is
     * published and the card has its space back. */
    static const int modes[] = {DATA_CUT, DATA_EXTRA, DATA_SHORT, DATA_PLAIN};
    uint32_t before = free_kb();
    remote("c.txt", 5000);
    for (size_t i = 0; i < sizeof modes / sizeof *modes; ++i) {
        fresh();
        shared->data_mode = modes[i];
        int r = request("ftp", "get", "0\nc.txt\n5000", 8191);
        if (r != OS_FAILED_REQUEST)
            printf("data mode %d\n", modes[i]);
        CHECK_EQ(r, OS_FAILED_REQUEST);
        CHECK(gone("/ftp/c.txt"));
        CHECK_EQ(free_kb(), before);
    }
    /* No data connection, or a failure where 226 should be. */
    static const char *const refusals[] = {"425 Can't open data connection\r\n", "550 Permission denied\r\n",
                                           "150 Opening\r\n451 Local error\r\n"};
    for (size_t i = 0; i < sizeof refusals / sizeof *refusals; ++i) {
        fresh();
        fault_set("RETR", refusals[i], GO_ON);
        CHECK_EQ(request("ftp", "get", "0\nc.txt\n5000", 8191), OS_FAILED_REQUEST);
        CHECK(gone("/ftp/c.txt"));
    }
    CHECK_EQ(free_kb(), before);
}

/* EPSV replies the client must refuse, and a port that refuses. */
static void ftp_passive(void)
{
    ram_card_format();
    remote("c.txt", 100);
    static const struct {
        const char *reply;
        int want;
    } cases[] = {
        {"229 Entering Extended Passive Mode (|||1023|)\r\n", OS_DENIED},
        {"229 Entering Extended Passive Mode (|||0|)\r\n", OS_DENIED},
        {"229 Entering Extended Passive Mode (|||65536|)\r\n", OS_DENIED},
        {"229 Entering Extended Passive Mode (|||5x0|)\r\n", OS_DENIED},
        {"229 Entering Extended Passive Mode (|||50000)\r\n", OS_FAILED_REQUEST},
        {"229 Entering Extended Passive Mode\r\n", OS_FAILED_REQUEST},
        {"229 Entering Extended Passive Mode (|1|127.0.0.1|50000|)\r\n", OS_FAILED_REQUEST},
        {"227 Entering Passive Mode (127,0,0,1,195,80)\r\n", OS_FAILED_REQUEST},
        {"500 EPSV not understood\r\n", OS_FAILED_REQUEST},
        {"229-Entering\r\n229 Extended Passive Mode (|||50000|)\r\n", 0},
        {"229 Entering Extended Passive Mode (|||50001|)\r\n", OS_FAILED_REQUEST},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        fresh();
        fault_set("EPSV", cases[i].reply, GO_ON);
        int r = request("ftp", "get", "0\nc.txt\n100", 8191);
        if (r != cases[i].want)
            printf("passive case %zu\n", i);
        CHECK_EQ(r, cases[i].want);
        if (!r) {
            CHECK(same("/ftp/c.txt", 100));
            REQUIRE(os_remove("/ftp/c.txt"));
            s3_files_release();
        } else {
            CHECK(gone("/ftp/c.txt"));
        }
    }
}

static void ftp_put(void)
{
    ram_card_format();
    for (size_t i = 0; i < 7000; ++i)
        content[i] = (uint8_t)(i * 13 + 5);
    REQUIRE(os_make_folder("/ftp"));
    s3_files_release();
    REQUIRE(local("/ftp/up.bin", content, 7000));
    shared->remote_name[0] = 0;
    fresh();
    CHECK_EQ(request("ftp", "put", "0\nup.bin\n7000", 8191), 0);
    CHECK_EQ(shared->stored_size, 7000);
    CHECK(!memcmp(shared->stored, content, 7000));
    CHECK(shared->stored_cleanly);
    /* Sent under a temporary name, then renamed once it was whole. */
    char want[256];
    int written = snprintf(want, sizeof want,
                           "SIZE up.bin\nEPSV\nSTOR %s\nSIZE up.bin\nRNFR %s\nRNTO up.bin\n",
                           shared->stored_name, shared->stored_name);
    CHECK(written > 0 && (size_t)written < sizeof want);
    CHECK(strstr(shared->log, want));
    CHECK(!strncmp(shared->stored_name, ".sumi-", 6) && strlen(shared->stored_name) == 19 &&
          !strcmp(shared->stored_name + 14, ".part"));
    /* Now it is there: a second put is refused before any data. */
    fresh();
    CHECK_EQ(request("ftp", "put", "0\nup.bin\n7000", 8191), OS_CHANGED);
    CHECK(!strstr(shared->log, "STOR"));
    shared->remote_name[0] = 0;

    /* Only the exact name and size on the card. */
    fresh();
    CHECK_EQ(request("ftp", "put", "0\nUP.BIN\n7000", 8191), OS_CHANGED);
    CHECK_EQ(request("ftp", "put", "0\nup.bin\n6999", 8191), OS_CHANGED);
    CHECK_EQ(request("ftp", "put", "0\nnone.bin\n10", 8191), OS_CHANGED);
    CHECK(!strstr(shared->log, "STOR"));
    /* Uploads are off in the profile. */
    ftp_ini = "[profile]\nname=Files\nhost=ftp.example.test\nuser=files\npassword=secret 1\n";
    CHECK_EQ(request("ftp", "put", "0\nup.bin\n7000", 8191), OS_DENIED);
    ftp_ini = ftp_good;

    /* The data connection cut by the server: the partial file is deleted. */
    fresh();
    shared->data_mode = DATA_CUT;
    CHECK_EQ(request("ftp", "put", "0\nup.bin\n7000", 8191), OS_FAILED_REQUEST);
    snprintf(want, sizeof want, "DELE %s\n", shared->stored_name);
    CHECK(strstr(shared->log, want) && !strstr(shared->log, "RNFR"));
    /* A name that appeared on the server meanwhile is not replaced. */
    fresh();
    fault_set("SIZE up.bin", "550 No such file\r\n", GO_ON);
    snprintf(shared->remote_name, sizeof shared->remote_name, "up.bin");
    shared->remote_size = 1;
    CHECK_EQ(request("ftp", "put", "0\nup.bin\n7000", 8191), OS_FAILED_REQUEST);
    CHECK(strstr(shared->log, "\nDELE .sumi-") && !strstr(shared->log, "RNTO"));
    shared->remote_name[0] = 0;
    /* A rename the server refuses. */
    fresh();
    fault_set("RNTO", "553 Not allowed\r\n", GO_ON);
    CHECK_EQ(request("ftp", "put", "0\nup.bin\n7000", 8191), OS_FAILED_REQUEST);
    CHECK(strstr(shared->log, "\nDELE .sumi-"));
    shared->remote_name[0] = 0;
    /* The local file is untouched. */
    os_entry_t e;
    CHECK(os_look("/ftp/up.bin", &e) && e.size == 7000);
    s3_files_release();
}

static void ftp_failures(void)
{
    remote("a.txt", 100);
    static const struct {
        const char *on, *reply;
        int after, want;
    } cases[] = {
        {"*greeting*", "421 Too many users\r\n", GO_ON, OS_FAILED_REQUEST},
        {"*greeting*", "", CUT, OS_FAILED_REQUEST},
        {"*greeting*", "22", CUT, OS_FAILED_REQUEST},
        {"AUTH TLS", "502 No TLS here\r\n", GO_ON, OS_DENIED},
        {"AUTH TLS", "234 Go\r\nplain text\r\n", CUT, OS_DENIED},
        {"USER", "530 No\r\n", GO_ON, OS_DENIED},
        {"USER", "230 Welcome\r\n", GO_ON, 0},
        {"PASS", "530 Login incorrect\r\n", GO_ON, OS_DENIED},
        {"PBSZ", "500 What\r\n", GO_ON, OS_FAILED_REQUEST},
        {"PROT", "536 No protection\r\n", GO_ON, OS_FAILED_REQUEST},
        {"TYPE", "504 No\r\n", GO_ON, OS_FAILED_REQUEST},
        {"CWD /pub", "550 No\r\n", GO_ON, OS_CHANGED},
        /* Multi-line replies and their end. */
        {"PASS", "230-Welcome\r\n230-to the server\r\n230 Logged in\r\n", GO_ON, 0},
        {"PASS", "230-Welcome\r\n231 not the end\r\n", CUT, OS_DENIED},
        {"SIZE", "2x3 What\r\n", GO_ON, OS_CHANGED},
        {"SIZE", "213 1e2\r\n", GO_ON, OS_CHANGED},
        {"SIZE", "", CUT, OS_CHANGED},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        ram_card_format();
        fresh();
        fault_set(cases[i].on, cases[i].reply, cases[i].after);
        int r = request("ftp", "get", "0\na.txt\n100", 8191);
        if (r != cases[i].want)
            printf("ftp case %zu\n", i);
        CHECK_EQ(r, cases[i].want);
        CHECK(r ? gone("/ftp/a.txt") : same("/ftp/a.txt", 100));
    }
    /* Bad paths never reach the server. */
    fresh();
    static const char *const paths[] = {"0\n../accounts/mail.ini\n3", "0\n\n3", "0\na.txt\n-1",
                                        "0\na.txt\n16777217", "0\ndocs/\n3", "0\na:b\n3", "0\n.part\n3",
                                        "0\na.txt.\n3", "1\na.txt\n3", "0\na\tb\n3"};
    for (size_t i = 0; i < sizeof paths / sizeof *paths; ++i) {
        int r = request("ftp", "get", paths[i], 8191);
        if (r != OS_DENIED)
            printf("path case %zu\n", i);
        CHECK_EQ(r, OS_DENIED);
    }
    CHECK_EQ(request("ftp", "list", "0\ndocs\nmore", 8191), OS_DENIED);
    CHECK_EQ(request("ftp", "delete", "0\na.txt", 8191), OS_DENIED);
    CHECK_EQ(shared->connections, 0);
    /* A wrong password, and offline. */
    fresh();
    snprintf(shared->password, sizeof shared->password, "other");
    CHECK_EQ(request("ftp", "list", "0\n", 8191), OS_DENIED);
    snprintf(shared->password, sizeof shared->password, "secret 1");
    ready_result = OS_OFFLINE;
    CHECK_EQ(request("ftp", "list", "0\n", 8191), OS_OFFLINE);
    ready_result = 0;
}

static void ftp_waits(void)
{
    ram_card_format();
    remote("a.txt", 5000);
    REQUIRE(os_make_folder("/ftp"));
    s3_files_release();
    uint32_t before = free_kb();
    /* A data connection that never handshakes: 9 s, on virtual time. */
    fresh();
    shared->data_mode = DATA_STALL;
    uint32_t from = virtual_ms;
    CHECK_EQ(request("ftp", "get", "0\na.txt\n5000", 8191), OS_FAILED_REQUEST);
    CHECK(virtual_ms - from >= 9000 && virtual_ms - from < 30000);
    CHECK(gone("/ftp/a.txt") && free_kb() == before);
    /* A control connection that stops answering. */
    fresh();
    fault_set("PROT", "", STALL);
    from = virtual_ms;
    CHECK_EQ(request("ftp", "get", "0\na.txt\n5000", 8191), OS_FAILED_REQUEST);
    CHECK(virtual_ms - from >= 9000 && virtual_ms - from < 20000);
    /* Cancelled during the stalled transfer, and the next one works. */
    fresh();
    shared->data_mode = DATA_STALL;
    cancel_after = 300;
    from = virtual_ms;
    CHECK(request("ftp", "get", "0\na.txt\n5000", 8191) < 0);
    CHECK(virtual_ms - from < 2000);
    CHECK(gone("/ftp/a.txt") && free_kb() == before);
    fresh();
    CHECK_EQ(request("ftp", "get", "0\na.txt\n5000", 8191), 0);
    CHECK(same("/ftp/a.txt", 5000));
}

/* The page above the Mail app's memory (13,928 bytes on the Cardputer),
 * which the app host lends to the service room while the app is open.
 * Above the FTP app (10,140) it is 3,792 bytes larger. */
enum { LENT = 65536 - 13936 };
static _Alignas(16) uint8_t page[LENT];

static void lend(void)
{
    svc_room_lend(page, sizeof page);
    REQUIRE(svc_room_stats().lent == sizeof page);
}

/* The direct service's blocks, Mail's block and FTP's data connection
 * are leases on the lent page. With nothing lent a request fails at once,
 * before any connection, and a recall in the middle of a transfer ends it
 * cleanly. */
static unsigned refused;

static void room_rules(void)
{
    ram_card_format();
    remote("a.txt", 5000);
    REQUIRE(os_make_folder("/ftp"));
    s3_files_release();
    uint32_t before = free_kb();
    /* What one FTP transfer and one message take of the page. */
    CHECK(sizeof(svc_conn_t) + 13569 + 16 <= LENT);

    /* Nothing lent: no app is open. */
    REQUIRE(svc_room_recall());
    mailbox();
    fresh();
    uint32_t started = virtual_ms;
    unsigned failures = svc_direct_failures();
    CHECK_EQ(request("mail", "read", "777:42", 8191), OS_FAILED_REQUEST);
    CHECK_EQ(request("mail", "list", "", 8191), OS_FAILED_REQUEST);
    as_ftp();
    fresh();
    CHECK_EQ(request("ftp", "list", "0\n", 8191), OS_FAILED_REQUEST);
    CHECK(!strstr(shared->log, "USER"));
    fresh();
    CHECK_EQ(request("ftp", "get", "0\na.txt\n5000", 8191), OS_FAILED_REQUEST);
    CHECK(!strstr(shared->log, "RETR"));
    CHECK(gone("/ftp/a.txt") && free_kb() == before);
    CHECK(virtual_ms - started < 3000);
    CHECK_EQ(svc_room_stats().waited, 0);
    /* Each of the four was refused its first block. */
    refused = svc_direct_failures() - failures;
    CHECK_EQ(refused, 4);

    /* Recalled in the middle of a download: half the file has come. */
    lend();
    fresh();
    shared->data_mode = DATA_HALT;
    recall_after = 300;
    recalled = false;
    held_at_recall = 0;
    started = virtual_ms;
    CHECK(request("ftp", "get", "0\na.txt\n5000", 8191) != 0);
    CHECK(recalled && !svc_room_stats().lent);
    CHECK_EQ(held_at_recall, 2);
    CHECK(virtual_ms - started < 2000);
    CHECK(strstr(shared->log, "RETR"));
    CHECK(gone("/ftp/a.txt") && free_kb() == before);
    /* During an upload, while its data connection waits for the server. */
    lend();
    for (size_t i = 0; i < 4000; ++i)
        content[i] = (uint8_t)i;
    REQUIRE(local("/ftp/b.bin", content, 4000));
    fresh();
    shared->data_mode = DATA_STALL;
    recall_after = 300;
    recalled = false;
    held_at_recall = 0;
    started = virtual_ms;
    CHECK(request("ftp", "put", "0\nb.bin\n4000", 8191) != 0);
    CHECK(recalled);
    CHECK_EQ(held_at_recall, 2);
    CHECK(virtual_ms - started < 2000);
    CHECK(!strstr(shared->log, "RNTO"));
    /* While a message is read, with the block in use. */
    mailbox();
    lend();
    fresh();
    fault_set("A UID FETCH", "* 2 FETCH (UID 42 BODY[]<0> {900}\r\nContent-Type: text/plain\r\n\r\npart", STALL);
    recall_after = 300;
    recalled = false;
    held_at_recall = 0;
    started = virtual_ms;
    CHECK_EQ(request("mail", "read", "777:42", 8191), OS_FAILED_REQUEST);
    CHECK(recalled);
    CHECK_EQ(held_at_recall, 2);
    CHECK(virtual_ms - started < 2000);
    /* The page comes back with the next app, and both work again. */
    as_ftp();
    lend();
    fresh();
    CHECK_EQ(request("ftp", "get", "0\na.txt\n5000", 8191), 0);
    CHECK(same("/ftp/a.txt", 5000));
    mailbox();
    fresh();
    CHECK(request("mail", "read", "777:42", 8191) > 0);
    CHECK_EQ(svc_room_stats().waited, 0);
}

/* The card: full, missing, its folder taken by a file, and an app that
 * holds every handle. */
static void ftp_card(void)
{
    /* 80 clusters of 512 bytes: 50,000 bytes do not fit. */
    ram_card_format();
    REQUIRE(os_make_folder("/ftp"));
    s3_files_release();
    remote("big.bin", 50000);
    uint32_t before = free_kb();
    fresh();
    CHECK_EQ(request("ftp", "get", "0\nbig.bin\n50000", 8191), OS_FAILED_REQUEST);
    CHECK(gone("/ftp/big.bin"));
    CHECK_EQ(free_kb(), before);
    /* A smaller file still fits afterwards. */
    remote("a.txt", 30000);
    fresh();
    CHECK_EQ(request("ftp", "get", "0\na.txt\n30000", 8191), 0);
    CHECK(same("/ftp/a.txt", 30000));
    /* No card. */
    ram_card.removed = true;
    remote("c.txt", 10);
    fresh();
    CHECK_EQ(request("ftp", "get", "0\nc.txt\n10", 8191), OS_CHANGED);
    CHECK(!strstr(shared->log, "RETR"));
    ram_card.removed = false;
    s3_files_release();
    /* /ftp is a file. */
    ram_card_format();
    REQUIRE(local("/ftp", "x", 1));
    fresh();
    CHECK_EQ(request("ftp", "get", "0\nc.txt\n10", 8191), OS_CHANGED);
    /* An app holds all four handles. */
    ram_card_format();
    os_file_t *held[4];
    for (int i = 0; i < 4; ++i) {
        char path[16];
        snprintf(path, sizeof path, "/h%d", i);
        held[i] = os_open(path, OS_WRITE);
        REQUIRE(held[i]);
    }
    fresh();
    CHECK_EQ(request("ftp", "get", "0\nc.txt\n10", 8191), OS_CHANGED);
    for (int i = 0; i < 4; ++i)
        CHECK(os_close(held[i]));
    s3_files_release();
    fresh();
    CHECK_EQ(request("ftp", "get", "0\nc.txt\n10", 8191), 0);
    CHECK(same("/ftp/c.txt", 10));
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    REQUIRE(shared != MAP_FAILED);
    lockstep_init();
    int64_t now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS mail and FTP test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
    chain_spec_t service = {
        .name = "mail.example.test",
        .san = "DNS:mail.example.test,DNS:smtp.example.test,DNS:ftp.example.test",
        .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature,keyEncipherment",
        .purpose = "serverAuth", .from = now - DAY, .until = now + 90 * DAY, .bits = 2048,
    };
    chain_cert_t ca, leaf;
    REQUIRE(chain_make(&ca, &authority, NULL) && chain_make(&leaf, &service, &ca));
    svc_trust_test_ca(ca.der, ca.size);
    char dir[] = "/tmp/sumios-mail-XXXXXX", cert[64], key[64], issuer[64];
    REQUIRE(mkdtemp(dir));
    snprintf(cert, sizeof cert, "%s/leaf.pem", dir);
    snprintf(key, sizeof key, "%s/leaf.key", dir);
    snprintf(issuer, sizeof issuer, "%s/ca.pem", dir);
    REQUIRE(chain_write(&leaf, cert, key) && chain_write(&ca, issuer, NULL));
    FILE *chain = fopen(cert, "a"), *from = fopen(issuer, "r");
    REQUIRE(chain && from);
    for (int c; (c = fgetc(from)) != EOF;)
        fputc(c, chain);
    fclose(from);
    fclose(chain);
    start_server(cert, key);
    unlink(cert);
    unlink(key);
    unlink(issuer);
    rmdir(dir);
    svc_posix_route("mail.example.test", 993, imap_port);
    svc_posix_route("smtp.example.test", 465, smtp_port);
    svc_posix_route("ftp.example.test", 21, ftp_port);
    svc_posix_route("ftp.example.test", 990, ftps_port);
    svc_posix_route("ftp.example.test", DATA_PORT, data_port);
    svc_posix_route("ftp.example.test", DEAD_PORT, dead_port);
    ram_card_format();
    lend();

    mail_ini = mail_good;
    mailbox();
    mail_list();
    mail_read();
    mail_malformed();
    mail_star();
    mail_send();
    mail_waits();
    ftp_ini = ftp_good;
    ftp_list();
    ftp_get();
    ftp_passive();
    ftp_put();
    ftp_failures();
    ftp_waits();
    ftp_card();
    room_rules();
    CHECK_EQ(svc_direct_failures(), refused);
    printf("connections made %u\n", svc_posix_connections());

    stop_server();
    chain_free(&ca);
    chain_free(&leaf);
    if (!test_failures)
        puts("Mail and FTP on fibers pass");
    TEST_END();
}
