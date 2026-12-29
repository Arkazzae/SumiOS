/* Runs the SSH client once against a server on 127.0.0.1, for the
 * interop test with OpenSSH (ssh_interop.py).
 *
 *   ssh_try public KEY           the authorized_keys line of a key
 *   ssh_try PORT PIN USER SECRET KEX HOST CIPHER LIMIT COMMAND
 *
 * KEY is a private key file, or the 64 hex digits of a seed. A file that is
 * refused prints "refused" and the reason of ssh_key_read(). SECRET is
 * "password:TEXT" or "key:KEY". With a key the job has a password too, which
 * the server must never see.
 * KEX, HOST and CIPHER are the client's masks, 0 for all. Prints the
 * result, the error, the algorithms used, the bytes and the output. */
#include "../ssh/ed25519.h"
#include "../ssh/key.h"
#include "../ssh/ssh.h"
#include <arpa/inet.h>
#include <netinet/in.h>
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

/* 0, the reason, or -1 for a file that cannot be read. */
static int load(const char *name, uint8_t key[SSH_KEY])
{
    unsigned v;
    int i = 0;
    while (i < 32 && strlen(name) == 64 && sscanf(name + 2 * i, "%2x", &v) == 1)
        key[i++] = (uint8_t)v;
    if (i == 32) {
        ed_public(key, key + 32);
        return 0;
    }
    static uint8_t text[8192];
    FILE *f = fopen(name, "rb");
    if (!f)
        return -1;
    size_t n = fread(text, 1, sizeof text, f);
    fclose(f);
    return ssh_key_read(text, n, key);
}

static ssh_t session;
static char answer[65536];

int main(int argc, char **argv)
{
    uint8_t key[SSH_KEY];
    if (argc == 3 && !strcmp(argv[1], "public")) {
        int why = load(argv[2], key);
        char tail[SSH_KEY_TAIL + 1];
        if (why)
            return printf("refused %d\n", why) < 0;
        ssh_key_tail(key + 32, tail);
        printf(SSH_KEY_LINE "%s" SSH_KEY_COMMENT "\n", tail);
        return 0;
    }
    if (argc != 10)
        return 2;
    ssh_job_t job = {.pin = argv[2], .user = argv[3], .command = argv[9], .out = answer};
    if (!strncmp(argv[4], "password:", 9))
        job.password = argv[4] + 9;
    else if (!strncmp(argv[4], "key:", 4) && !load(argv[4] + 4, key))
        job.key = key, job.password = "never sent";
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
