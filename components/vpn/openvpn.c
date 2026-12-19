/* Structural check of a self-contained client profile. No I/O, DNS, shell,
 * cryptographic validation or tunnel. Never pass this buffer to an interpreter. */
#include "profile.h"

#include <string.h>

static bool number(const char *s, unsigned limit, bool zero)
{
    if (!*s || (*s == '0' && (!zero || s[1])))
        return false;
    unsigned n = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return false;
        n = n * 10 + (unsigned)(*s - '0');
        if (n > limit)
            return false;
    }
    return true;
}

static bool host(char *s)
{
    size_t n = strlen(s);
    if (!n || n > 253)
        return false;
    bool ip = strspn(s, "0123456789.") == n;
    unsigned labels = 0;
    while (s) {
        char *end = strchr(s, '.');
        if (end)
            *end++ = 0;
        size_t len = strlen(s);
        if (!len || len > 63 || *s == '-' || s[len - 1] == '-' ||
            strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") != len ||
            (ip && !number(s, 255, true)))
            return false;
        labels++;
        s = end;
    }
    return !ip || labels == 4;
}

static bool protocol(const char *s)
{
    return !strcmp(s, "udp") || !strcmp(s, "udp4") ||
           !strcmp(s, "tcp-client") || !strcmp(s, "tcp4-client");
}

/* Input has already been checked for embedded NUL and non-CRLF controls. */
static char *line(char **cursor)
{
    while (*cursor) {
        char *s = *cursor;
        *cursor = strchr(s, '\n');
        if (*cursor)
            *(*cursor)++ = 0;
        s += strspn(s, " \t");
        size_t n = strlen(s);
        while (n && strchr(" \t\r", s[n - 1]))
            s[--n] = 0;
        if (*s && *s != '#' && *s != ';')
            return s;
    }
    return NULL;
}

enum { CA, CERT, KEY, TLS_AUTH, TLS_CRYPT, CLIENT, TUN, PROTO, REMOTE, SERVER, PASSWORD, DIRECTION };

static bool block(char **cursor, unsigned type)
{
    static const char *const ends[] = {"</ca>", "</cert>", "</key>", "</tls-auth>", "</tls-crypt>"};
    static const char *const begin[] = {
        "-----BEGIN CERTIFICATE-----", "-----BEGIN PRIVATE KEY-----",
        "-----BEGIN RSA PRIVATE KEY-----", "-----BEGIN EC PRIVATE KEY-----",
        "-----BEGIN OpenVPN Static key V1-----",
    };
    static const char *const finish[] = {
        "-----END CERTIFICATE-----", "-----END PRIVATE KEY-----",
        "-----END RSA PRIVATE KEY-----", "-----END EC PRIVATE KEY-----",
        "-----END OpenVPN Static key V1-----",
    };
    char *s = line(cursor);
    unsigned kind = type == KEY ? 1 : type >= TLS_AUTH ? 4 : 0;
    if (!s)
        return false;
    while (type == KEY && kind < 3 && strcmp(s, begin[kind]))
        kind++;
    if (strcmp(s, begin[kind]))
        return false;
    size_t bytes = 0, pad = 0;
    while ((s = line(cursor)) && strcmp(s, finish[kind])) {
        size_t n = strlen(s);
        if (kind == 4) {
            if (strspn(s, "0123456789abcdefABCDEF") != n)
                return false;
        } else {
            if (pad)
                return false;
            pad = n - strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");
            if (pad > 2 || strspn(s + n - pad, "=") != pad)
                return false;
        }
        bytes += n;
    }
    if (!s || !bytes || bytes % 4 || (kind == 4 && bytes != 512))
        return false;
    s = line(cursor);
    return s && !strcmp(s, ends[type]);
}

#define BIT(i) (1u << (i))

vpn_state_t vpn_openvpn_profile(char *data, size_t length)
{
    if (!data || !length || length > 16384 || data[length])
        return VPN_INVALID_PROFILE;
    for (size_t i = 0; i < length; i++) {
        unsigned char c = data[i];
        if ((c < 32 && c != '\t' && c != '\n' && !(c == '\r' && data[i + 1] == '\n')) ||
            c > 126 || c == '\\')
            return VPN_INVALID_PROFILE;
    }
    static const char *const tags[] = {"<ca>", "<cert>", "<key>", "<tls-auth>", "<tls-crypt>"};
    static const char *const flags[] = {
        "nobind", "persist-key", "persist-tun", "auth-nocache", "remote-random", "pull",
        "resolv-retry infinite", "tls-version-min 1.2", "tls-version-min 1.3",
        "auth SHA256", "auth SHA384", "auth SHA512", "cipher AES-256-GCM", "cipher AES-128-GCM",
    };
    unsigned seen = 0;
    char *s;
    while ((s = line(&data))) {
        unsigned i;
        for (i = CA; i <= TLS_CRYPT; i++)
            if (!strcmp(tags[i], s))
                break;
        if (i <= TLS_CRYPT) {
            if (!block(&data, i))
                return VPN_INVALID_PROFILE;
        } else {
            /* Collapse horizontal whitespace between arguments. No quoting or escapes. */
            char *dst = s;
            for (char *p = s; *p; p++) {
                if (*p == ' ' || *p == '\t') {
                    *dst++ = ' ';
                    p += strspn(p, " \t") - 1;
                } else {
                    *dst++ = *p;
                }
            }
            *dst = 0;
            size_t j = 0;
            while (j < sizeof flags / sizeof *flags && strcmp(s, flags[j]))
                j++;
            if (j < sizeof flags / sizeof *flags)
                continue;
            if (!strcmp(s, "client"))
                i = CLIENT;
            else if (!strcmp(s, "dev tun"))
                i = TUN;
            else if (!strcmp(s, "remote-cert-tls server"))
                i = SERVER;
            else if (!strcmp(s, "auth-user-pass"))
                i = PASSWORD;
            else if (!strcmp(s, "key-direction 1") || !strcmp(s, "key-direction 0"))
                i = DIRECTION;
            else if (!strncmp(s, "proto ", 6) && protocol(s + 6))
                i = PROTO;
            else if (!strncmp(s, "remote ", 7)) {
                char *port = strchr(s + 7, ' ');
                if (!port)
                    return VPN_INVALID_PROFILE;
                *port++ = 0;
                if (!host(s + 7) || !number(port, 65535, false))
                    return VPN_INVALID_PROFILE;
                i = REMOTE;
            } else if (!strncmp(s, "verb ", 5) && number(s + 5, 6, true)) {
                continue;
            } else {
                return VPN_INVALID_PROFILE;
            }
        }
        if (seen & BIT(i))
            return VPN_INVALID_PROFILE;
        seen |= BIT(i);
    }
    const unsigned required = BIT(CLIENT) | BIT(TUN) | BIT(PROTO) | BIT(REMOTE) | BIT(SERVER) | BIT(CA);
    if ((seen & required) != required || !(seen & (BIT(PASSWORD) | BIT(CERT))) ||
        !!(seen & BIT(CERT)) != !!(seen & BIT(KEY)) ||
        ((seen & BIT(TLS_AUTH)) && (seen & BIT(TLS_CRYPT))) ||
        ((seen & BIT(DIRECTION)) && !(seen & BIT(TLS_AUTH))))
        return VPN_INVALID_PROFILE;
    return VPN_UNSUPPORTED;
}
