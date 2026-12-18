#include "wg.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>

/* Parse the portable subset only. Never ignore a profile directive. */
static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        ++s;
    size_t n = strlen(s);
    while (n && (s[n-1] == ' ' || s[n-1] == '\t' || s[n-1] == '\r'))
        s[--n] = 0;
    return s;
}

static int number(const char *s, int max)
{
    if (!*s || (s[0] == '0' && s[1]))
        return -1;
    int n = 0;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9')
            return -1;
        n = n * 10 + *s - '0';
        if (n > max)
            return -1;
    }
    return n;
}

static bool key(char *dst, const char *s)
{
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (strlen(s) != 44 || s[43] != '=' || strspn(s, alphabet) != 43 ||
        !strchr("AEIMQUYcgkosw048", s[42]) || strspn(s, "A") == 43)
        return false;
    memcpy(dst, s, 45);
    return true;
}

static bool address(char *s, uint32_t *value)
{
    uint32_t a = 0;
    for (int i = 0; i < 4; ++i) {
        char *dot = strchr(s, '.');
        if ((dot != NULL) != (i < 3))
            return false;
        if (dot)
            *dot = 0;
        int n = number(s, 255);
        if (n < 0)
            return false;
        a = (a << 8) | (unsigned)n;
        if (dot)
            s = dot + 1;
    }
    *value = a;
    return true;
}

static bool endpoint(wg_config_t *c, char *s)
{
    char *port = strchr(s, ':');
    if (!port)
        return false;
    *port++ = 0;
    int n = number(port, 65535);
    if (n < 1 || !*s || strlen(s) >= sizeof c->host)
        return false;
    c->port = n;
    strcpy(c->host, s);
    if (s[strspn(s, "0123456789.")] == 0) {
        uint32_t ip;
        return address(s, &ip);
    }
    unsigned label = 0;
    for (; *s; ++s) {
        if (*s == '.') {
            if (!label || s[-1] == '-')
                return false;
            label = 0;
        } else if ((!isalnum((unsigned char)*s) && (*s != '-' || !label)) || ++label > 63)
            return false;
    }
    return label && s[-1] != '-';
}

static bool private_ip(uint32_t ip)
{
    return ip >> 24 == 10 || ip >> 20 == 0xac1 || ip >> 16 == 0xc0a8;
}

vpn_state_t wg_parse(wg_config_t *c, char *text, size_t length)
{
    enum { ADDRESS, SECRET, PUBLIC, ENDPOINT, ROUTE, KEEP, PSK };
    static const char *const names[] = {
        "Address", "PrivateKey", "PublicKey", "Endpoint", "AllowedIPs",
        "PersistentKeepalive", "PresharedKey",
    };
    *c = (wg_config_t){0};
    for (size_t i = 0; i < length; ++i)
        if ((unsigned char)text[i] < 32 && !strchr("\r\n\t", text[i]))
            return VPN_INVALID_PROFILE;
    if (memchr(text, 0, length))
        return VPN_INVALID_PROFILE;
    unsigned seen = 0, section = 0;
    int prefix = 32;
    while (*text) {
        char *line = text;
        text += strcspn(text, "\n");
        if (*text)
            *text++ = 0;
        line[strcspn(line, "#")] = 0;
        line = trim(line);
        if (!*line)
            continue;
        if (*line == '[') {
            if (!section && !strcasecmp(line, "[Interface]"))
                section = 1;
            else if (section == 1 && !strcasecmp(line, "[Peer]"))
                section = 2;
            else
                return VPN_UNSUPPORTED;
            continue;
        }
        char *value = strchr(line, '=');
        if (!section || !value)
            return VPN_INVALID_PROFILE;
        *value++ = 0;
        line = trim(line);
        value = trim(value);
        unsigned field = 0;
        while (field <= PSK && strcasecmp(names[field], line))
            ++field;
        if (field > PSK)
            return VPN_UNSUPPORTED;
        if ((field <= SECRET) != (section == 1) || (seen & (1u << field)) || !*value)
            return VPN_INVALID_PROFILE;
        seen |= 1u << field;
        switch (field) {
        case ADDRESS:
        case ROUTE: {
            if (strpbrk(value, ",:"))
                return VPN_UNSUPPORTED;
            char *slash = strchr(value, '/');
            if (!slash)
                return VPN_INVALID_PROFILE;
            *slash++ = 0;
            int bits = number(slash, 32);
            uint32_t ip;
            if (bits < 0 || !address(value, &ip))
                return VPN_INVALID_PROFILE;
            if (!private_ip(ip) || bits < 16)
                return VPN_UNSUPPORTED;
            uint32_t mask = UINT32_MAX << (32 - bits);
            if (field == ADDRESS) {
                c->local = ip;
                prefix = bits;
            } else {
                if (ip & ~mask)
                    return VPN_INVALID_PROFILE;
                c->network = ip;
                c->mask = mask;
            }
            break;
        }
        case SECRET: if (!key(c->secret, value)) return VPN_INVALID_PROFILE; break;
        case PUBLIC: if (!key(c->public_key, value)) return VPN_INVALID_PROFILE; break;
        case PSK: if (!key(c->psk, value)) return VPN_INVALID_PROFILE; break;
        case ENDPOINT:
            if (strchr(value, '['))
                return VPN_UNSUPPORTED;
            if (!endpoint(c, value))
                return VPN_INVALID_PROFILE;
            break;
        case KEEP: {
            int n = number(value, 65535);
            if (n < 0)
                return VPN_INVALID_PROFILE;
            if (n > 120)
                return VPN_UNSUPPORTED;
            c->keepalive = n;
            break;
        }
        }
    }
    if ((seen & 31) != 31 || !strcmp(c->secret, c->public_key))
        return VPN_INVALID_PROFILE;
    /* A point-to-point gateway or a connected network. Never widen AllowedIPs. */
    if (c->mask == UINT32_MAX)
        return c->network == c->local ? VPN_INVALID_PROFILE : VPN_STARTING;
    if ((c->local & c->mask) != c->network ||
        (prefix != 32 && c->mask != (UINT32_MAX << (32 - prefix))))
        return VPN_UNSUPPORTED;
    if (c->mask != UINT32_MAX - 1 &&
        (c->local == c->network || c->local == (c->network | ~c->mask)))
        return VPN_INVALID_PROFILE;
    return VPN_STARTING;
}
