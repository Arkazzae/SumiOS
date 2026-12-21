/* Runs the SSH client once against a server on 127.0.0.1, for the
 * interop test with OpenSSH (ssh_interop.py).
 *
 *   ssh_try public SEED          the OpenSSH public key line of an Ed25519 seed
 *   ssh_try PORT PIN USER SECRET KEX HOST CIPHER LIMIT COMMAND
 *
 * SECRET is "password:TEXT" or "key:SEED", the test-only public key login.
 * KEX, HOST and CIPHER are the client's masks, 0 for all. Prints the
 * result, the error, the algorithms used, the bytes and the output. */
#include "../ssh/ssh.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static unsigned yields;

static int io_read(void *context, void *data, size_t size)
{
    ssize_t n = read(*(int *)context, data, size);
    return n > 0 ? (int)n : n == 0 ? 0 : -1;
}

static bool io_write(void *context, const void *data, size_t size)
{
    const uint8_t *p = data;
    while (size) {
        ssize_t n = write(*(int *)context, p, size);
        if (n <= 0)
            return false;
        p += n;
        size -= (size_t)n;
    }
    return true;
}

static bool io_yield(void *context)
{
    (void)context;
    ++yields;
    return true;
}

static void io_random(void *data, size_t size)
{
    if (RAND_bytes(data, (int)size) != 1)
        exit(2);
}

static bool seed(const char *hex, uint8_t out[32])
{
    if (strlen(hex) != 64)
        return false;
    for (int i = 0; i < 32; ++i) {
        unsigned v;
        if (sscanf(hex + 2 * i, "%2x", &v) != 1)
            return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

static ssh_t session;
static char answer[65536];

int main(int argc, char **argv)
{
    uint8_t key[32];
    if (argc == 3 && !strcmp(argv[1], "public") && seed(argv[2], key)) {
        uint8_t pub[32], blob[51] = {0, 0, 0, 11, 's', 's', 'h', '-', 'e', 'd', '2', '5', '5', '1', '9', 0, 0, 0, 32};
        char text[80];
        ed_public(key, pub);
        memcpy(blob + 19, pub, 32);
        EVP_EncodeBlock((unsigned char *)text, blob, sizeof blob);
        printf("ssh-ed25519 %s test\n", text);
        return 0;
    }
    if (argc != 10)
        return 2;
    ssh_job_t job = {.pin = argv[2], .user = argv[3], .command = argv[9], .out = answer};
    if (!strncmp(argv[4], "password:", 9))
        job.password = argv[4] + 9;
    else if (!strncmp(argv[4], "key:", 4) && seed(argv[4] + 4, key))
        job.test_key = key, job.password = "";
    else
        return 2;
    job.kex = (uint8_t)atoi(argv[5]);
    job.host = (uint8_t)atoi(argv[6]);
    job.cipher = (uint8_t)atoi(argv[7]);
    job.limit = (size_t)atoi(argv[8]);
    if (!job.limit || job.limit > sizeof answer)
        return 2;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(argv[1]))};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    struct timeval limit = {9, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof a))
        return 2;
    ssh_io_t io = {io_read, io_write, io_yield, io_random, &fd};
    int r = ssh_run(&session, &io, &job);
    close(fd);
    printf("result %d error %d kex %d host %d cipher %d used %zu yields %u fingerprint %s\n", r, job.error,
           job.chosen_kex, job.chosen_host, job.chosen_cipher, job.used, yields, job.fingerprint);
    fwrite(answer, 1, job.used, stdout);
    return 0;
}
