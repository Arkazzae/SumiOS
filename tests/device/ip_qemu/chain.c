/* Host tool: a disposable CA and server certificate for the QEMU TLS
 * test, plus a header with the CA pin and the time the image checks
 * against. Usage: chain DIR */
#include "tls_chain.h"
#include <openssl/sha.h>
#include <stdio.h>
#include <time.h>

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    enum { DAY = 86400 };
    int64_t now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS QEMU test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
    chain_spec_t service = {
        .name = "tls.example.test", .san = "DNS:tls.example.test", .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature,keyEncipherment", .purpose = "serverAuth",
        .from = now - DAY, .until = now + 365 * DAY, .bits = 2048,
    };
    chain_cert_t ca, leaf;
    char a[1024], b[1024], c[1024];
    snprintf(a, sizeof a, "%s/ca.pem", argv[1]);
    snprintf(b, sizeof b, "%s/leaf.pem", argv[1]);
    snprintf(c, sizeof c, "%s/leaf.key", argv[1]);
    if (!chain_make(&ca, &authority, NULL) || !chain_make(&leaf, &service, &ca) ||
        !chain_write(&ca, a, NULL) || !chain_write(&leaf, b, c))
        return 1;
    uint8_t pin[32];
    SHA256(ca.der, ca.size, pin);
    snprintf(a, sizeof a, "%s/chain.h", argv[1]);
    FILE *f = fopen(a, "w");
    if (!f)
        return 1;
    fprintf(f, "/* Made by chain.c for one build. */\nstatic const uint8_t pin[32] = {");
    for (int i = 0; i < 32; ++i)
        fprintf(f, "%s%d", i ? "," : "", pin[i]);
    fprintf(f, "};\n#define CHAIN_NOW INT64_C(%lld)\n", (long long)now);
    chain_free(&ca);
    chain_free(&leaf);
    return fclose(f) ? 1 : 0;
}
