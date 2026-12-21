/* The WireGuard engine in ../wg behind one UDP socket on 127.0.0.1, for
 * the interop test with a real peer (wg_interop.py). It reads commands
 * from its input, one a line, and answers each with one line. Keys come
 * only that way, never as arguments, and are never written back.
 *
 *   secret KEY               our key: "public KEY port N"
 *   peer PORT                where the peer listens
 *   start PEER PSK OWN THEIRS   its key, a pre-shared key or "-", and the
 *                            two tunnel addresses. The engine sends its
 *                            first initiation as soon as it is computed
 *   up MS                    wait for a session: "up" or "down"
 *   echo icmp|udp SIZE MS    send SIZE bytes through the tunnel and wait
 *                            for them: "back", "lost" or "none" (no session)
 *   drop in|out TYPE COUNT   lose the next COUNT messages of a type
 *   mangle in|out dup|cut|flip AT   the next data message with a payload
 *                            twice, AT bytes shorter, or with a bit of
 *                            byte AT changed (from the end when negative)
 *   rebind                   go on from a new UDP port: "port N"
 *   flood PEER COUNT         junk initiations with a mac1 valid for the
 *                            key PEER, from another port: load for the peer
 *   stat                     what the engine did so far
 *
 * Inside the tunnel it speaks IPv4 for ICMP echo and UDP echo (port 7),
 * as the asking and the answering side. */
#include "../tls/crypto.h"
#include "../wg/blake2s.h"
#include "../wg/wg.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

enum {
    MTU = 1420,
    HEADERS = 28,  /* IPv4 and ICMP or UDP */
    BUDGET = 32,   /* ladder steps a turn, as on the device */
    ECHO_PORT = 7,
    WRAP = 60000,  /* the engine's clock wraps this long after the start */
};

typedef struct {
    int drop[5]; /* by message type */
    char mangle; /* 'd', 'c', 'f' or 0 */
    int at;
} fault_t;

static wg_t w;
static int fd = -1;
static struct sockaddr_in peer;
static uint8_t secret[32];
static uint32_t own, theirs, seq;
static bool started;
static fault_t in, out;
/* What the script asks for with stat. */
static unsigned got[5], sent[5], refused[16], mac2, asked, extra, bad;
/* The one question that waits for its answer. */
static enum { NOTHING, WAIT_UP, WAIT_ECHO } waiting;
static uint32_t deadline;
static uint8_t question[MTU];
static size_t question_size;
static bool answered;

static uint32_t clock_ms(void)
{
    static int64_t start;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    int64_t ms = (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
    if (!start)
        start = ms;
    return (uint32_t)(ms - start) - WRAP;
}

static void random_bytes(void *p, size_t size)
{
    if (getentropy(p, size))
        abort();
}

static int64_t utc_us(void)
{
    struct timeval t;
    gettimeofday(&t, NULL);
    return (int64_t)t.tv_sec * 1000000 + t.tv_usec;
}

/* A port on 127.0.0.1. The old socket closes after the new one is
 * bound, so the port changes. */
static unsigned bind_port(void)
{
    int next = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t size = sizeof a;
    if (next < 0 || bind(next, (struct sockaddr *)&a, sizeof a) || getsockname(next, (struct sockaddr *)&a, &size)) {
        fputs("wg_try: no UDP socket\n", stderr);
        exit(2);
    }
    if (fd >= 0)
        close(fd);
    fd = next;
    return ntohs(a.sin_port);
}

static void put(const uint8_t *data, size_t size)
{
    sendto(fd, data, size, 0, (struct sockaddr *)&peer, sizeof peer);
}

/* True when the fault takes the message. */
static bool lose(fault_t *f, unsigned type)
{
    if (f->drop[type] <= 0)
        return false;
    --f->drop[type];
    return true;
}

/* A fault for a data message that carries something: the new size, and
 * twice set for a message to pass on two times. */
static size_t mangle(fault_t *f, uint8_t *data, size_t size, bool *twice)
{
    *twice = false;
    if (!f->mangle || data[0] != WG_DATA || size <= WG_HEAD + 16)
        return size;
    size_t at = f->at < 0 ? size - (size_t)-f->at : (size_t)f->at;
    if (f->mangle == 'd')
        *twice = true;
    else if (f->mangle == 'c')
        size -= (size_t)f->at;
    else
        data[at] ^= 0x10;
    f->mangle = 0;
    return size;
}

static void transmit(void *context, const uint8_t *data, size_t size)
{
    (void)context;
    static const uint8_t none[16];
    static uint8_t copy[WG_HEAD + MTU + WG_TAIL];
    bool twice;
    unsigned type = data[0];
    ++sent[type];
    if (type == WG_INITIATION && memcmp(data + size - 16, none, 16))
        ++mac2;
    if (lose(&out, type))
        return;
    memcpy(copy, data, size);
    size = mangle(&out, copy, size, &twice);
    put(copy, size);
    if (twice)
        put(copy, size);
}

static const wg_ops_t ops = {transmit, random_bytes, utc_us, NULL};

static uint32_t sum(uint32_t s, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        s += i & 1 ? p[i] : (uint32_t)p[i] << 8;
    return s;
}

static uint16_t fold(uint32_t s)
{
    while (s >> 16)
        s = (s & 0xffff) + (s >> 16);
    return (uint16_t)~s;
}

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

/* The checksum of an ICMP message, or of UDP with its pseudo header. */
static uint16_t inner_sum(const uint8_t *ip, size_t size)
{
    uint32_t s = ip[9] == 17 ? sum(17 + (uint32_t)(size - 20), ip + 12, 8) : 0;
    return fold(sum(s, ip + 20, size - 20));
}

/* Fill in the IPv4 header and both checksums, then seal and send. */
static bool send_ip(uint8_t *frame, unsigned protocol, size_t size)
{
    uint8_t *ip = frame + WG_HEAD;
    uint32_t from = htonl(own), to = htonl(theirs);
    memset(ip, 0, 20);
    ip[0] = 0x45;
    put16(ip + 2, (uint32_t)size);
    ip[6] = 0x40; /* do not fragment */
    ip[8] = 64;
    ip[9] = (uint8_t)protocol;
    memcpy(ip + 12, &from, 4);
    memcpy(ip + 16, &to, 4);
    put16(ip + 10, fold(sum(0, ip, 20)));
    uint8_t *check = ip + (protocol == 17 ? 26 : 22);
    put16(check, 0);
    uint16_t c = inner_sum(ip, size);
    put16(check, c || protocol != 17 ? c : 0xffff);
    size_t n = wg_seal(&w, clock_ms(), frame, size);
    if (n)
        transmit(NULL, frame, n);
    return n > 0;
}

static bool ask(bool udp, size_t size)
{
    static uint8_t frame[WG_HEAD + MTU + WG_TAIL];
    uint8_t *p = frame + WG_HEAD + 20;
    ++seq;
    if (udp) {
        put16(p, 40000 + seq % 20000);
        put16(p + 2, ECHO_PORT);
        put16(p + 4, (uint32_t)size + 8);
    } else {
        p[0] = 8;
        p[1] = 0;
        put16(p + 4, 0x5347);
        put16(p + 6, seq);
    }
    for (size_t i = 0; i < size; ++i)
        p[8 + i] = (uint8_t)(seq * 31 + i);
    question_size = size;
    memcpy(question, p + 8, size);
    return send_ip(frame, udp ? 17 : 1, HEADERS + size);
}

/* A packet out of the tunnel, padded to 16 bytes. */
static void inside(const uint8_t *ip, size_t n)
{
    size_t size = n >= HEADERS ? be16(ip + 2) : 0;
    uint32_t from, to;
    if (size < HEADERS || size > n || size > MTU || ip[0] != 0x45 || fold(sum(0, ip, 20)) || inner_sum(ip, size)) {
        ++bad;
        return;
    }
    memcpy(&from, ip + 12, 4);
    memcpy(&to, ip + 16, 4);
    const uint8_t *p = ip + 20;
    bool udp = ip[9] == 17;
    if (ntohl(from) != theirs || ntohl(to) != own || (!udp && ip[9] != 1)) {
        ++bad;
        return;
    }
    if (udp ? be16(p + 2) == ECHO_PORT : p[0] == 8) {
        static uint8_t frame[WG_HEAD + MTU + WG_TAIL];
        uint8_t *r = frame + WG_HEAD + 20;
        memcpy(r, p, size - 20);
        if (udp) {
            memcpy(r, p + 2, 2);
            memcpy(r + 2, p, 2);
        } else {
            r[0] = 0;
        }
        ++asked;
        send_ip(frame, ip[9], size);
        return;
    }
    bool mine = udp ? be16(p) == ECHO_PORT && be16(p + 2) == 40000 + seq % 20000
                    : p[0] == 0 && be16(p + 4) == 0x5347 && be16(p + 6) == (seq & 0xffff);
    if (waiting == WAIT_ECHO && !answered && mine && size == HEADERS + question_size &&
        !memcmp(p + 8, question, question_size))
        answered = true;
    else
        ++extra;
}

static void receive(uint8_t *data, size_t size)
{
    unsigned type = size >= 4 && data[0] <= WG_DATA ? data[0] : 0;
    ++got[type];
    if (lose(&in, type))
        return;
    bool twice;
    size = mangle(&in, data, size, &twice);
    static uint8_t copy[2048];
    memcpy(copy, data, size);
    for (int i = 0; i <= twice; ++i) {
        uint8_t *plain;
        int n = wg_receive(&w, clock_ms(), i ? copy : data, size, &plain);
        if (n < 0)
            ++refused[-n];
        else if (n)
            inside(plain, (size_t)n);
    }
}

static void base64(const uint8_t key[32], char text[45])
{
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (unsigned i = 0; i < 43; ++i) {
        unsigned bit = 6 * i, v = (unsigned)key[bit / 8] << 8 | (bit / 8 < 31 ? key[bit / 8 + 1] : 0);
        text[i] = alphabet[v >> (10 - bit % 8) & 63];
    }
    memcpy(text + 43, "=", 2);
}

static void flood(const uint8_t to[32], int count)
{
    static const char label[] = "mac1----";
    uint8_t junk[WG_INITIATION_SIZE], key[32];
    random_bytes(junk, sizeof junk);
    memset(junk + 1, 0, 3);
    junk[0] = WG_INITIATION;
    blake2s_hash2(key, label, 8, to, 32);
    blake2s_mac(junk + 116, key, 32, junk, 116);
    memset(junk + 132, 0, 16);
    int from = socket(AF_INET, SOCK_DGRAM, 0);
    while (count-- > 0)
        sendto(from, junk, sizeof junk, 0, (struct sockaddr *)&peer, sizeof peer);
    close(from);
}

static bool address(const char *text, uint32_t *to)
{
    struct in_addr a;
    if (inet_pton(AF_INET, text, &a) != 1)
        return false;
    *to = ntohl(a.s_addr);
    return true;
}

/* One command. False for one it does not know: the line itself may hold
 * a key, so it is not repeated. */
static bool command(char *line)
{
    char *word[6] = {0};
    unsigned n = 0;
    for (char *p = strtok(line, " "); p && n < 6; p = strtok(NULL, " "))
        word[n++] = p;
    if (!n)
        return false;
    if (!strcmp(word[0], "secret") && n == 2 && wg_key_decode(word[1], secret)) {
        static const uint8_t base[32] = {9};
        tls_ladder_t job;
        uint8_t public_key[32];
        char text[45];
        tls_x_start(&job, secret, base);
        while (!tls_x_step(&job, 510)) {}
        if (!tls_x_finish(&job, public_key))
            return false;
        base64(public_key, text);
        printf("public %s port %u\n", text, bind_port());
        return true;
    }
    if (!strcmp(word[0], "peer") && n == 2) {
        peer.sin_family = AF_INET;
        peer.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        peer.sin_port = htons((uint16_t)atoi(word[1]));
        puts("ok");
        return true;
    }
    if (!strcmp(word[0], "start") && n == 5 && fd >= 0 && peer.sin_port) {
        uint8_t peer_key[32], psk[32];
        bool with = strcmp(word[2], "-") != 0;
        if (!wg_key_decode(word[1], peer_key) || (with && !wg_key_decode(word[2], psk)) ||
            !address(word[3], &own) || !address(word[4], &theirs))
            return false;
        wg_start(&w, &ops, secret, peer_key, with ? psk : NULL, 0, clock_ms());
        wg_wipe(psk, sizeof psk);
        wg_wipe(secret, sizeof secret);
        started = true;
        puts("ok");
        return true;
    }
    fault_t *f = n > 1 && !strcmp(word[1], "in") ? &in : &out;
    if (!strcmp(word[0], "drop") && n == 4 && atoi(word[2]) >= 1 && atoi(word[2]) <= 4) {
        f->drop[atoi(word[2])] = atoi(word[3]);
        puts("ok");
        return true;
    }
    if (!strcmp(word[0], "mangle") && n == 4) {
        f->mangle = word[2][0];
        f->at = atoi(word[3]);
        puts("ok");
        return true;
    }
    uint8_t key[32];
    if (!strcmp(word[0], "flood") && n == 3 && peer.sin_port && wg_key_decode(word[1], key)) {
        flood(key, atoi(word[2]));
        puts("ok");
        return true;
    }
    if (!started)
        return false;
    if (!strcmp(word[0], "up") && n == 2) {
        waiting = WAIT_UP;
        deadline = clock_ms() + (uint32_t)atoi(word[1]);
        wg_want(&w, clock_ms());
        return true;
    }
    if (!strcmp(word[0], "echo") && n == 4) {
        size_t size = (size_t)atoi(word[2]);
        if (size > MTU - HEADERS)
            return false;
        answered = false;
        if (!ask(!strcmp(word[1], "udp"), size)) {
            puts("none");
            return true;
        }
        waiting = WAIT_ECHO;
        deadline = clock_ms() + (uint32_t)atoi(word[3]);
        return true;
    }
    if (!strcmp(word[0], "rebind") && n == 1) {
        printf("port %u\n", bind_port());
        return true;
    }
    if (!strcmp(word[0], "stat") && n == 1) {
        printf("up %d initiator %d handshakes %u mac2 %u asked %u extra %u bad %u", wg_up(&w, clock_ms()),
               w.current.valid && w.current.initiator, (unsigned)w.handshakes, mac2, asked, extra, bad);
        for (unsigned i = 0; i < 5; ++i)
            printf(" in%u %u out%u %u", i, got[i], i, sent[i]);
        for (unsigned i = 1; i <= -WG_DROP_POINT; ++i)
            printf(" refused%u %u", i, refused[i]);
        puts("");
        return true;
    }
    return false;
}

int main(void)
{
    static char line[256];
    size_t used = 0;
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (;;) {
        uint32_t now = clock_ms();
        if (started) {
            wg_tick(&w, now, BUDGET);
            /* The end of a stepped check, counted once. */
            if (w.last_result < 0) {
                ++refused[-w.last_result];
                w.last_result = WG_OK;
            }
        }
        bool late = (int32_t)(now - deadline) >= 0;
        if (waiting == WAIT_UP && (wg_up(&w, now) || late)) {
            puts(wg_up(&w, now) ? "up" : "down");
            waiting = NOTHING;
        } else if (waiting == WAIT_ECHO && (answered || late)) {
            puts(answered ? "back" : "lost");
            waiting = NOTHING;
        }
        uint32_t wait = started ? wg_due(&w, now) : 1000;
        if (waiting && deadline - now < wait)
            wait = deadline - now;
        struct pollfd p[2] = {{fd, POLLIN, 0}, {0, POLLIN, 0}};
        if (poll(p, 2, wait > 1000 ? 1000 : (int)wait) < 0)
            return 2;
        if (p[0].revents) {
            static uint8_t data[2048];
            ssize_t n = recv(fd, data, sizeof data, 0);
            if (n > 0 && started)
                receive(data, (size_t)n);
        }
        if (waiting && p[1].revents)
            break; /* the script waits too, so it is gone */
        if (!p[1].revents)
            continue;
        ssize_t n = read(0, line + used, 1);
        if (n <= 0)
            break;
        if (line[used] != '\n') {
            if (++used == sizeof line)
                break;
            continue;
        }
        line[used] = 0;
        if (!command(line))
            puts("what");
        wg_wipe(line, sizeof line);
        used = 0;
    }
    wg_stop(&w);
    wg_wipe(secret, sizeof secret);
    wg_wipe(line, sizeof line);
    return 0;
}
