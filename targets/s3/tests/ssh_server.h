/* A scripted SSH server for the host tests, on OpenSSL for its key
 * exchange, host keys, signatures, hashes and key derivation, and on the
 * client's packet layer. It serves one connection on a socket and can be
 * told to break the protocol in one place. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SERVER_ED25519, SERVER_ECDSA, SERVER_RSA, SERVER_RSA1024 };

typedef struct {
    /* Setup. Lists are name-lists; NULL takes a default. */
    int host;
    const char *kex, *ciphers;
    const char *password;    /* the one accepted */
    const uint8_t *user_key; /* an Ed25519 public key accepted for publickey */
    const char *output;      /* stdout of the command */
    size_t output_size;
    const char *errors;      /* stderr, sent after stdout */
    int status;              /* exit-status, -1 for exit-signal */
    bool chatty;             /* a line before the version, a banner, IGNORE, DEBUG, ext-info,
                                a global and a channel request with want_reply */
    /* One break. */
    bool no_strict, guess, ignore_in_kex, ignore_first, no_seq_reset, skip_gcm_nonce;
    int flip_signature;      /* 1 + the index of a signature byte to flip */
    bool wrong_hash;         /* sign H with its first byte changed */
    bool ssh_rsa_signature;  /* name the RSA signature ssh-rsa */
    bool flip_packet;        /* flip a byte of the first encrypted packet */
    bool big_packet;         /* an IGNORE larger than the client accepts */
    bool rekey;              /* KEXINIT after the login */
    bool unknown;            /* message 192 after the login */
    bool over_window;        /* one byte more than the window */
    bool cut;                /* close after half the output */
    bool refuse_exec, refuse_open, change_password;
    unsigned pause_ms;       /* silence before the output */
    bool stall;              /* half the output, then nothing until the client leaves */
    /* What it saw. */
    bool authenticated, password_seen, eof_seen, close_seen, disconnect_seen;
    bool request_refused, channel_request_refused;
    unsigned logins;
    char user[64], command[600];
    uint32_t window, max_packet;
    char fingerprint[64];
    char kex_used[64], cipher_used[64];
} server_t;

/* The host keys, made once. */
void server_keys(void);
/* The OpenSSH fingerprint of the host key in use, from OpenSSL's base64. */
void server_fingerprint(int host, char *out);
/* Serves one connection on fd in a new thread, which closes fd. */
void server_start(server_t *s, int fd);
/* The same for the next connection on a listening socket. */
void server_accept(server_t *s, int listener);
void server_wait(void);
