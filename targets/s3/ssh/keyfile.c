/* OpenSSH's private key files, PROTOCOL.key in its sources. See key.h. */
#include "key.h"
#include <string.h>
#include "ed25519.h"
#include "../tls/cert.h"
#include "../vault.h"

/* The next string of what is left, or NULL. */
static const uint8_t *string(const uint8_t **p, size_t *left, size_t *size)
{
    if (*left < 4)
        return NULL;
    const uint8_t *s = *p;
    size_t n = (size_t)s[0] << 24 | (size_t)s[1] << 16 | (size_t)s[2] << 8 | s[3];
    if (n > *left - 4)
        return NULL;
    *p = s + 4 + n;
    *left -= 4 + n;
    *size = n;
    return s + 4;
}

static bool is(const uint8_t *s, size_t size, const char *text)
{
    return s && size == strlen(text) && !memcmp(s, text, size);
}

static bool has(const uint8_t *text, size_t size, const char *what)
{
    size_t n = strlen(what);
    for (size_t i = 0; i + n <= size; ++i)
        if (!memcmp(text + i, what, n))
            return true;
    return false;
}

/* Files that are not OpenSSH's own say in their first line what they are. */
static int foreign(const uint8_t *text, size_t size)
{
    return has(text, size, "ENCRYPTED") ? SSH_KEY_LOCKED : has(text, size, "BEGIN RSA PRIVATE KEY") ? SSH_KEY_RSA
         : has(text, size, "BEGIN EC PRIVATE KEY") ? SSH_KEY_ECDSA : has(text, size, "BEGIN DSA PRIVATE KEY") ? SSH_KEY_OTHER
         : SSH_KEY_NONE;
}

static int parse(const uint8_t *p, size_t left, uint8_t key[SSH_KEY])
{
    static const char magic[] = "openssh-key-v1"; /* with its zero */
    static const char type[] = "ssh-ed25519";
    size_t n, m, inner;
    if (left < sizeof magic || memcmp(p, magic, sizeof magic))
        return SSH_KEY_NONE;
    p += sizeof magic;
    left -= sizeof magic;
    const uint8_t *cipher = string(&p, &left, &n), *kdf = cipher ? string(&p, &left, &m) : NULL;
    bool plain = is(cipher, n, "none") && is(kdf, m, "none");
    if (!kdf || !string(&p, &left, &n) || left < 4 || memcmp(p, "\0\0\0\1", 4))
        return SSH_KEY_NONE;
    p += 4;
    left -= 4;
    const uint8_t *blob = string(&p, &left, &n), *secret = blob ? string(&p, &left, &inner) : NULL;
    const uint8_t *name = secret ? string(&blob, &n, &m) : NULL;
    if (!name)
        return SSH_KEY_NONE;
    /* The type can be read in one with a password too, and comes first. */
    if (!is(name, m, type))
        return is(name, m, "ssh-rsa") ? SSH_KEY_RSA : m > 11 && !memcmp(name, "ecdsa-sha2-", 11) ? SSH_KEY_ECDSA : SSH_KEY_OTHER;
    if (!plain)
        return SSH_KEY_LOCKED;
    const uint8_t *outside = string(&blob, &n, &m);
    /* Two equal numbers, the type, the public key, and the private one. */
    if (!outside || m != 32 || n || inner < 8 || memcmp(secret, secret + 4, 4))
        return SSH_KEY_NONE;
    secret += 8;
    inner -= 8;
    name = string(&secret, &inner, &m);
    if (!is(name, m, type))
        return SSH_KEY_NONE;
    const uint8_t *public = string(&secret, &inner, &m), *both = public && m == 32 ? string(&secret, &inner, &m) : NULL;
    if (!both || m != SSH_KEY)
        return SSH_KEY_NONE;
    /* All three copies have to be the key that belongs to the seed. */
    ed_public(both, key + 32);
    if (memcmp(key + 32, outside, 32) || memcmp(key + 32, public, 32) || memcmp(key + 32, both + 32, 32))
        return SSH_KEY_NONE;
    memcpy(key, both, 32);
    return 0;
}

int ssh_key_read(uint8_t *text, size_t size, uint8_t key[SSH_KEY])
{
    int why = foreign(text, size);
    int n = tls_pem(text, size, "OPENSSH PRIVATE KEY");
    if (n > 0)
        why = parse(text, (size_t)n, key);
    vault_wipe(text, size);
    return why;
}
