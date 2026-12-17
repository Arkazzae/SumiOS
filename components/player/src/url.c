#include "player/url.h"

#include <stdio.h>
#include <string.h>

static bool starts(const char *s, const char *word)
{
    for (; *word; s++, word++)
        if ((*s >= 'A' && *s <= 'Z' ? *s | 32 : *s) != *word)
            return false;
    return true;
}

static bool host_char(char c)
{
    c = c >= 'A' && c <= 'Z' ? c | 32 : c;
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
}

bool player_url(player_url_t *u, const char *url)
{
    u->secure = starts(url, "https://");
    if (!u->secure && !starts(url, "http://"))
        return false;
    const char *s = url + (u->secure ? 8 : 7);
    size_t n = 0;
    while (host_char(s[n]))
        n++;
    if (!n || n > PLAYER_HOST_MAX)
        return false;
    for (size_t i = 0; i < n; i++)
        u->host[i] = s[i] >= 'A' && s[i] <= 'Z' ? s[i] | 32 : s[i];
    u->host[n] = 0;
    s += n;
    uint32_t port = u->secure ? 443 : 80;
    if (*s == ':') {
        port = 0;
        for (s++; *s >= '0' && *s <= '9' && port <= 65535; s++)
            port = port * 10 + (uint32_t)(*s - '0');
        if (!port || port > 65535)
            return false;
    }
    if (*s && *s != '/' && *s != '?')
        return false;
    for (const char *c = s; *c; c++)
        if ((unsigned char)*c <= ' ' || (unsigned char)*c >= 0x7F)
            return false;
    u->port = (uint16_t)port;
    u->path = s;
    return true;
}

size_t player_request(char *out, size_t size, const player_url_t *u)
{
    size_t path = strcspn(u->path, "#");
    char port[8] = "";
    if (u->port != (u->secure ? 443 : 80))
        snprintf(port, sizeof port, ":%u", u->port);
    int n = snprintf(out, size,
                     "GET %s%.*s HTTP/1.1\r\nHost: %s%s\r\nUser-Agent: SumiOS\r\n"
                     "Icy-MetaData: 1\r\nConnection: close\r\n\r\n",
                     *u->path == '/' ? "" : "/", (int)path, u->path, u->host, port);
    return n > 0 && (size_t)n < size ? (size_t)n : 0;
}
