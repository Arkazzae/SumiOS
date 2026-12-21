/* Host tool: a disposable CA and a server certificate for the Weather
 * host and the News, Nami and chat test hosts, made fresh for each build. The image trusts the CA only through
 * SVC_TEST_TRUST, so ca.h carries its DER. Usage: chain DIR */
#include "tls_chain.h"
#include <stdio.h>
#include <time.h>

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
               "DNS:mail.example.test,DNS:smtp.example.test,DNS:ftp.example.test",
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
    return fclose(f) ? 1 : 0;
}
