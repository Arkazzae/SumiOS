/* An SSH client for one command: RFC 4253, 4252 and 4254. It connects,
 * checks the server's signature on the exchange hash and the host key's
 * SHA256 fingerprint before it sends any credential, logs in with an
 * Ed25519 key or a password, runs one exec channel and keeps its output. No agent, no
 * forwarding, no shell, no rekeying.
 *
 * Offered, in order of preference:
 *   kex        curve25519-sha256, curve25519-sha256@libssh.org, ecdh-sha2-nistp256
 *   host keys  ssh-ed25519, ecdsa-sha2-nistp256, rsa-sha2-512, rsa-sha2-256
 *   ciphers    chacha20-poly1305@openssh.com, aes128-gcm@openssh.com, aes256-gcm@openssh.com
 * with ext-info-c and kex-strict-c-v00@openssh.com. A server without
 * strict key exchange, or with only other algorithms, is refused.
 *
 * All state is one ssh_t, which the caller places (a room lease on the
 * board). The transport is the caller's: blocking reads and writes. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "packet.h"
#include "ed25519.h"
#include "../boot/loader/sha256.h"
#include "../crypto/ec.h"
#include "../tls/crypto.h"

enum {
    /* The largest packet accepted, length and tag included. OpenSSH's
     * largest before the channel is its KEXINIT, about 1,700 bytes; a
     * KEX reply with a 4096-bit RSA key is about 1,150; channel data is
     * bounded by SSH_DATA_MAX below. RFC 4253 asks for 35,000; a server
     * sending more than this, such as a long login banner, is refused. */
    SSH_PACKET_MAX = 4096,
    SSH_SEND_MAX = 1536, /* the largest packet sent: user, password and command fit */
    SSH_DATA_MAX = 2048, /* the channel's maximum packet, advertised */
    SSH_LINE_MAX = 255,  /* the server's version line, RFC 4253 section 4.2 */
    SSH_FINGERPRINT = 50 /* "SHA256:" and 43 base64 characters */
};

enum { SSH_OK = 0, SSH_FAILED = -1, SSH_DENIED = -2 };

/* Why a run ended. */
enum {
    SSH_E_NONE,
    SSH_E_IO,        /* the transport failed, ended or timed out */
    SSH_E_VERSION,   /* no SSH-2.0 version line */
    SSH_E_PACKET,    /* a length or padding out of bounds */
    SSH_E_MAC,       /* a packet failed its tag */
    SSH_E_PROTOCOL,  /* a malformed or unexpected message */
    SSH_E_ALGORITHM, /* nothing in common, or a guessed kex packet */
    SSH_E_STRICT,    /* no strict kex, or another message inside it */
    SSH_E_KEX,       /* a bad public value or shared secret */
    SSH_E_HOST_KEY,  /* a host key that is malformed or weak */
    SSH_E_SIGNATURE, /* the exchange hash's signature failed */
    SSH_E_PIN,       /* the host key's fingerprint is not the pinned one */
    SSH_E_AUTH,      /* the login was refused */
    SSH_E_CHANNEL,   /* the channel or the command was refused */
    SSH_E_STOPPED,   /* the caller stopped it */
    SSH_E_KEY,       /* the key's halves do not belong together */
    SSH_E_TOO_LONG,  /* the user, password or command does not fit a packet */
};

/* Offered algorithms. Zero offers them all; tests force one. */
enum { SSH_KEX_X25519 = 1, SSH_KEX_X25519_LIBSSH = 2, SSH_KEX_P256 = 4 };
enum { SSH_HOST_ED25519 = 1, SSH_HOST_P256 = 2, SSH_HOST_RSA512 = 4, SSH_HOST_RSA256 = 8 };
enum { SSH_CIPHER_CHACHA = 1, SSH_CIPHER_AES128 = 2, SSH_CIPHER_AES256 = 4 };

typedef struct {
    /* Bytes read, 0 at the end, negative on an error, a timeout or a stop. */
    int (*read)(void *context, void *data, size_t size);
    bool (*write)(void *context, const void *data, size_t size);
    /* Between budgets of a long computation. False stops the run. */
    bool (*yield)(void *context);
    void (*random)(void *data, size_t size);
    void *context;
} ssh_io_t;

typedef struct {
    const char *user, *password, *pin, *command;
    char *out; /* stdout and stderr as they come, not terminated */
    size_t limit, used;
    /* An Ed25519 seed and its public key, or NULL. With one the password is
     * never sent, also when the server refuses the key. */
    const uint8_t *key;
    uint8_t kex, host, cipher; /* offered algorithms, 0 for all */
    /* Set: the command runs and only its output is awaited. */
    bool running;
    /* Results: the error, exit-status (-1 without one) and what was used. */
    uint8_t error;
    int status;
    uint8_t chosen_kex, chosen_host, chosen_cipher;
    char fingerprint[SSH_FINGERPRINT + 1];
} ssh_job_t;

typedef struct {
    const ssh_io_t *io;
    ssh_job_t *job;
    ssh_keys_t in, out, next_in, next_out;
    s3_sha256_t exchange;
    uint8_t session[32], hash[32];
    uint8_t secret[4 + 33]; /* K as an mpint */
    uint8_t scalar[32], share[65];
    uint8_t kex, host, cipher_out, cipher_in, share_size, secret_size;
    bool encrypted, authenticated, open;
    uint32_t peer; /* the server's channel number */
    size_t at, size; /* the payload being read, in rx */
    union {
        tls_ladder_t x;
        ec_job_t ec;
        tls_rsa_job_t rsa;
        ed_verify_t ed;
        ed_sign_t sign;
    } work;
    uint8_t rx[SSH_PACKET_MAX];
    uint8_t tx[SSH_SEND_MAX];
} ssh_t;

/* Runs the job. SSH_OK when the command ran and its output is in, or the
 * answer is full; SSH_DENIED when the host key is not the pinned one or
 * the login fails; SSH_FAILED otherwise. Wipes s before it returns. */
int ssh_run(ssh_t *s, const ssh_io_t *io, ssh_job_t *job);

/* The OpenSSH SHA256 fingerprint of a host key blob. */
void ssh_fingerprint(const uint8_t *blob, size_t size, char out[SSH_FINGERPRINT + 1]);
