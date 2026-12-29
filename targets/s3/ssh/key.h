/* The keys for SSH logins: how one is named in an account, and the private
 * key files of OpenSSH. Only Ed25519.
 *
 * An authorized_keys line is "ssh-ed25519 AAAA... comment". The first 25 of
 * its 68 base64 characters say the type and are always the same, and the
 * last 43 are the key. Those 43 are the "tail" here. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SSH_KEY_LINE "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI" /* and the tail */
#define SSH_KEY_COMMENT " cardputer"

enum {
    SSH_KEY = 64, /* the seed and the public key after it, as OpenSSH keeps them */
    SSH_KEY_TAIL = 43,
    SSH_KEY_SLOTS = 16, /* the places on the card, from 1 */
    SSH_KEY_NAME = 3 + SSH_KEY_TAIL, /* "16 " and a tail */
};

void ssh_key_tail(const uint8_t key[32], char tail[SSH_KEY_TAIL + 1]);
/* The slot and the public key of "slot tail", as an account has it, up to
 * the end of the text or of its line. 0 for anything else. */
unsigned ssh_key_named(const char *name, uint8_t key[32]);

/* A private key file of OpenSSH, whose text is lost. The answer is 0 with
 * the key, or why not. */
enum {
    SSH_KEY_NONE = 1, /* no private key of OpenSSH in the text, or a damaged one */
    SSH_KEY_LOCKED,   /* it has a password */
    SSH_KEY_RSA,
    SSH_KEY_ECDSA,
    SSH_KEY_OTHER,    /* another type, such as one on a hardware key */
};
int ssh_key_read(uint8_t *text, size_t size, uint8_t key[SSH_KEY]);
