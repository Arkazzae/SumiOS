/* The QEMU service test's WireGuard server, on the scripted peer
 * (targets/s3/tests/wg_peer.c, OpenSSL alone).
 *
 *   wg_peer keys DIR   makes the client's and the server's keys and a
 *                      pre-shared key for this build: DIR/wg_test.h holds
 *                      the image's /vpn/wg0.conf, DIR/wg_peer.txt the
 *                      server's side.
 *   wg_peer serve DIR  answers on a UDP port of 127.0.0.1, printed first.
 *
 * Inside the tunnel the server is 10.9.0.1 and the client 10.9.0.2. It
 * echoes UDP to port 7, pings the client once after each handshake and
 * reports on stdout: handshake, keepalive, udp <size>, ping-reply. */
#include "wg_peer.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define SERVER 0x0a090001u
#define CLIENT 0x0a090002u

static void put16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v >> 16);
    put16(p + 2, v & 0xffff);
}

static unsigned get16(const uint8_t *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)get16(p) << 16 | get16(p + 2);
}

static unsigned sum(const uint8_t *p, size_t n, uint32_t s)
{
    for (; n > 1; p += 2, n -= 2)
        s += get16(p);
    if (n)
        s += (uint32_t)p[0] << 8;
    while (s >> 16)
        s = (s & 0xffff) + (s >> 16);
    return s;
}

static size_t ipv4(uint8_t *p, uint32_t from, uint32_t to, unsigned proto, const uint8_t *body, size_t n)
{
    memset(p, 0, 20);
    p[0] = 0x45;
    put16(p + 2, (unsigned)(20 + n));
    put16(p + 6, 0x4000);
    p[8] = 64;
    p[9] = (uint8_t)proto;
    put32(p + 12, from);
    put32(p + 16, to);
    put16(p + 10, ~sum(p, 20, 0) & 0xffff);
    memcpy(p + 20, body, n);
    return 20 + n;
}

static void hexout(FILE *f, const uint8_t *k)
{
    for (int i = 0; i < 32; ++i)
        fprintf(f, "%02x", k[i]);
    fputc('\n', f);
}

static void hexin(FILE *f, uint8_t *k)
{
    char line[80];
    if (!fgets(line, sizeof line, f))
        exit(1);
    for (int i = 0; i < 32; ++i) {
        unsigned v;
        if (sscanf(line + 2 * i, "%2x", &v) != 1)
            exit(1);
        k[i] = (uint8_t)v;
    }
}

static int keys(const char *dir)
{
    uint8_t client[32], client_public[32], server[32], server_public[32], psk[32], unused[32];
    peer_keys(client, client_public);
    peer_keys(server, server_public);
    peer_keys(psk, unused); /* 32 random bytes */
    char a[45], b[45], c[45], path[512];
    peer_base64(client, a);
    peer_base64(server_public, b);
    peer_base64(psk, c);
    snprintf(path, sizeof path, "%s/wg_test.h", dir);
    FILE *h = fopen(path, "w");
    if (!h)
        return 1;
    fprintf(h, "/* Made by wg_peer for this build. */\n"
               "#define WG_TEST_CONF \"# test tunnel\\n[Interface]\\nPrivateKey = %s\\n"
               "Address = 10.9.0.2/24\\n\\n[Peer]\\nPublicKey = %s\\nPresharedKey = %s\\n"
               "Endpoint = vpn.example.test:51820\\nAllowedIPs = 10.9.0.0/24\\n"
               "PersistentKeepalive = 25\\n\"\n", a, b, c);
    fclose(h);
    snprintf(path, sizeof path, "%s/wg_peer.txt", dir);
    FILE *f = fopen(path, "w");
    if (!f)
        return 1;
    hexout(f, server);
    hexout(f, client_public);
    hexout(f, psk);
    fclose(f);
    return 0;
}

static int serve(const char *dir)
{
    static peer_t p;
    char path[512];
    snprintf(path, sizeof path, "%s/wg_peer.txt", dir);
    FILE *f = fopen(path, "r");
    if (!f)
        return 1;
    hexin(f, p.secret);
    hexin(f, p.peer);
    hexin(f, p.psk);
    fclose(f);
    peer_public(p.secret, p.public_key);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in me = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t size = sizeof me;
    if (s < 0 || bind(s, (struct sockaddr *)&me, sizeof me) || getsockname(s, (struct sockaddr *)&me, &size))
        return 1;
    printf("port %u\n", ntohs(me.sin_port));
    fflush(stdout);
    for (;;) {
        uint8_t in[2048], out[2048], plain[2048];
        struct sockaddr_in from;
        socklen_t fn = sizeof from;
        ssize_t n = recvfrom(s, in, sizeof in, 0, (struct sockaddr *)&from, &fn);
        if (n <= 0)
            continue;
        if (in[0] == 1) {
            int r = peer_respond(&p, in, (size_t)n, out);
            if (r < 0) {
                printf("refused\n");
            } else {
                sendto(s, out, (size_t)r, 0, (struct sockaddr *)&from, fn);
                printf(r == 92 ? "handshake\n" : "cookie\n");
            }
        } else if (in[0] == 4) {
            int m = peer_open(&p, in, (size_t)n, plain);
            if (m < 0) {
                printf("bad-data\n");
            } else if (m == 0) {
                printf("keepalive\n");
                /* The first message on a new session: ping the client. */
                if (p.opened == 1) {
                    uint8_t icmp[24] = {8, 0, 0, 0, 0x51, 0x57, 0, 1};
                    memcpy(icmp + 8, "tunnel ping!", 12);
                    put16(icmp + 2, ~sum(icmp, sizeof icmp, 0) & 0xffff);
                    size_t len = ipv4(out + 1024, SERVER, CLIENT, 1, icmp, sizeof icmp);
                    size_t sealed = peer_seal(&p, out + 1024, len, out);
                    sendto(s, out, sealed, 0, (struct sockaddr *)&from, fn);
                }
            } else if (m >= 28 && plain[0] == 0x45 && get32(plain + 16) == SERVER) {
                size_t total = get16(plain + 2);
                if (total > (size_t)m || total < 28 || sum(plain, 20, 0) != 0xffff) {
                    printf("bad-ip\n");
                } else if (plain[9] == 17 && get16(plain + 22) == 7) {
                    /* Echo: swap the addresses and ports, no UDP checksum. */
                    uint8_t udp[1500];
                    size_t body = total - 20;
                    memcpy(udp, plain + 20, body);
                    put16(udp, 7);
                    put16(udp + 2, get16(plain + 20));
                    put16(udp + 6, 0);
                    size_t len = ipv4(out + 1024, SERVER, get32(plain + 12), 17, udp, body);
                    size_t sealed = peer_seal(&p, out + 1024, len, out);
                    sendto(s, out, sealed, 0, (struct sockaddr *)&from, fn);
                    printf("udp %zu\n", body - 8);
                } else if (plain[9] == 1 && plain[20] == 0 && get16(plain + 24) == 0x5157 &&
                           sum(plain + 20, total - 20, 0) == 0xffff &&
                           !memcmp(plain + 28, "tunnel ping!", 12)) {
                    printf("ping-reply\n");
                } else {
                    printf("other %u\n", plain[9]);
                }
            } else {
                printf("other-data %d\n", m);
            }
        } else {
            printf("unknown %u\n", in[0]);
        }
        fflush(stdout);
    }
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "keys"))
        return keys(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "serve"))
        return serve(argv[2]);
    fprintf(stderr, "usage: wg_peer keys|serve DIR\n");
    return 2;
}
