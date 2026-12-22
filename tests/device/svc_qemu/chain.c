/* Host tool: a disposable CA and a server certificate for the Weather
 * host and the News, Nami, chat and GitHub test hosts, made fresh for each build. The image trusts the CA only through
 * SVC_TEST_TRUST, so ca.h carries its DER. Usage: chain DIR
 *
 * Docker gets a CA of its own, as dockerd's --tlscacert: the daemon's
 * certificate for the forward address and a client certificate with an
 * RSA-3072 key. docker.h carries the three files the Docker app keeps on
 * the card (dockN.ca, .crt and .key), as PEM text, for this build only. */
#include "tls_chain.h"
#include <stdio.h>
#include <stdbool.h>
#include <time.h>

/* The file at `path` as a C string named `name`. */
static bool embed(FILE *out, const char *name, const char *path)
{
    FILE *in = fopen(path, "r");
    if (!in)
        return false;
    fprintf(out, "static const char %s[] =\n    \"", name);
    for (int c; (c = fgetc(in)) != EOF;)
        fputs(c == '\n' ? "\\n\"\n    \"" : (char[2]){(char)c, 0}, out);
    fprintf(out, "\";\n");
    return !fclose(in);
}

static bool docker(const char *dir, int64_t now)
{
    enum { DAY = 86400 };
    chain_spec_t authority = {
        .name = "SumiOS QEMU Docker CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth,clientAuth",
        .from = now - 30 * DAY, .until = now + 30 * DAY, .bits = 2048,
    };
    chain_spec_t daemon = {
        .name = "10.0.2.100", .san = "IP:10.0.2.100", .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature,keyEncipherment", .purpose = "serverAuth",
        .from = now - DAY, .until = now + 30 * DAY, .bits = 2048,
    };
    chain_spec_t client = {
        .name = "sumi docker client", .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature",
        .purpose = "clientAuth", .from = now - DAY, .until = now + 30 * DAY, .bits = 3072,
    };
    chain_cert_t ca, server, user;
    char a[1024], b[1024], c[1024], d[1024];
    if (snprintf(a, sizeof a, "%s/docker-ca.pem", dir) >= (int)sizeof a)
        return false;
    if (snprintf(b, sizeof b, "%s/docker-leaf.pem", dir) >= (int)sizeof b)
        return false;
    if (snprintf(c, sizeof c, "%s/docker-leaf.key", dir) >= (int)sizeof c)
        return false;
    if (!chain_make(&ca, &authority, NULL) || !chain_make(&server, &daemon, &ca) ||
        !chain_make(&user, &client, &ca) || !chain_write(&ca, a, NULL) || !chain_write(&server, b, c))
        return false;
    if (snprintf(b, sizeof b, "%s/docker-client.pem", dir) >= (int)sizeof b)
        return false;
    if (snprintf(c, sizeof c, "%s/docker-client.key", dir) >= (int)sizeof c)
        return false;
    if (snprintf(d, sizeof d, "%s/docker.h", dir) >= (int)sizeof d)
        return false;
    FILE *f = NULL;
    bool ok = chain_write(&user, b, c) && (f = fopen(d, "w"));
    if (f) {
        fprintf(f, "/* Made by chain.c for one build. */\n");
        ok = embed(f, "dock_ca", a) && embed(f, "dock_crt", b) && embed(f, "dock_key", c);
        ok = !fclose(f) && ok;
    }
    chain_free(&ca);
    chain_free(&server);
    chain_free(&user);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    enum { DAY = 86400 };
    int64_t now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS QEMU service CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 30 * DAY, .bits = 2048,
    };
    chain_spec_t service = {
        .name = "api.open-meteo.com",
        .san = "DNS:api.open-meteo.com,DNS:news.example.test,DNS:music.example.test,DNS:chat.example.test,"
               "DNS:mail.example.test,DNS:smtp.example.test,DNS:ftp.example.test,DNS:api.github.com,"
               "DNS:app.example.test,DNS:cdn.example.test",
        .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature,keyEncipherment", .purpose = "serverAuth",
        .from = now - DAY, .until = now + 30 * DAY, .bits = 2048,
    };
    chain_cert_t ca, leaf;
    char a[1024], b[1024], c[1024];
    snprintf(a, sizeof a, "%s/ca.pem", argv[1]);
    snprintf(b, sizeof b, "%s/leaf.pem", argv[1]);
    snprintf(c, sizeof c, "%s/leaf.key", argv[1]);
    if (!chain_make(&ca, &authority, NULL) || !chain_make(&leaf, &service, &ca) ||
        !chain_write(&ca, a, NULL) || !chain_write(&leaf, b, c))
        return 1;
    snprintf(a, sizeof a, "%s/ca.h", argv[1]);
    FILE *f = fopen(a, "w");
    if (!f)
        return 1;
    fprintf(f, "/* Made by chain.c for one build. */\nstatic const uint8_t test_ca[%zu] = {", ca.size);
    for (size_t i = 0; i < ca.size; ++i)
        fprintf(f, "%s%s%d", i ? "," : "", i % 24 ? "" : "\n", ca.der[i]);
    fprintf(f, "};\n");
    chain_free(&ca);
    chain_free(&leaf);
    return fclose(f) || !docker(argv[1], now) ? 1 : 0;
}
