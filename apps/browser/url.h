/* Only the ASCII HTTPS form is passed to the OS. An HTTP link gets a
 * single HTTPS attempt, never a fallback to clear text. */
#pragma once

enum { ADDRESS = 513 };
static bool starts(const char *s, const char *prefix)
{
    while (*prefix)
        if (lower((unsigned char)*s++) != *prefix++)
            return false;
    return true;
}

/* The address as people say it, without the scheme and www. */
static const char *site(const char *url)
{
    url += 8;
    return starts(url, "www.") ? url + 4 : url;
}

static bool append_url(char *out, const char *source, bool query)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t n = strlen(out);
    for (; *source && (query || *source != '#'); source++) {
        unsigned char c = *source;
        if (c < 32 || c == 127 || c == '\\')
            return false;
        bool escape = query ? !(strchr("-._~", c) || (c >= 'A' && c <= 'Z') ||
                                (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                            : c >= 127 || c == ' ' || c == '"' || c == '<' || c == '>';
        if (n + (escape ? 3 : 1) >= ADDRESS)
            return false;
        if (escape) {
            out[n++] = '%';
            out[n++] = hex[c >> 4];
            out[n++] = hex[c & 15];
        } else
            out[n++] = (char)c;
    }
    out[n] = 0;
    return true;
}

/* Resolve relative links before saving them. Preserve the query verbatim,
 * including dots and slash pairs inside it. */
static bool address(char out[ADDRESS], const char *base, const char *href)
{
    if (!*href || *href == '#')
        return false;
    if (starts(href, "https://") || starts(href, "http://"))
        href = strchr(href, ':') + 1;
    if (!strncmp(href, "//", 2) || !base) {
        strcpy(out, "https://");
        if (!strncmp(href, "//", 2))
            href += 2;
    } else {
        if (href[strcspn(href, "/:?#")] == ':')
            return false;
        size_t host = 8 + strcspn(base + 8, "/?#");
        size_t keep = host;
        if (*href != '/') {
            keep += strcspn(base + host, "?#");
            if (*href != '?')
                while (keep > host && base[keep - 1] != '/')
                    keep--;
        }
        memcpy(out, base, keep);
        if (keep == host && *href != '/') {
            if (keep >= ADDRESS - 1)
                return false;
            out[keep++] = '/';
        }
        out[keep] = 0;
    }
    if (!append_url(out, href, false))
        return false;
    char *host = out + 8, *path = host + strcspn(host, "/?");
    if (host == path || !memchr(host, '.', (size_t)(path - host)))
        return false;
    for (char *p = host; p < path; p++) {
        *p = (char)lower(*p);
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || strchr(".-:", *p)))
            return false;
    }
    if (*path != '/')
        return true;
    char *dst = path;
    for (char *p = path;;) {
        if (!*p || *p == '?') {
            memmove(dst, p, strlen(p) + 1);
            return true;
        }
        size_t n = strcspn(p + 1, "/?") + 1;
        bool dot = n == 2 && p[1] == '.';
        bool parent = n == 3 && p[1] == '.' && p[2] == '.';
        if (parent) {
            while (dst > path && *--dst != '/') {
            }
        } else if (!dot) {
            memmove(dst, p, n);
            dst += n;
        }
        p += n;
        if (*p != '/' && (dot || parent))
            *dst++ = '/';
    }
}

#define SEARCH_URL "https://api.mwmbl.org/api/v1/search/?s="
/* What was asked, from the address of a search. */
static void asked(char *out, size_t cap, const char *url)
{
    size_t n = 0;
    for (url += strlen(SEARCH_URL); *url && n + 1 < cap; url++) {
        char hex[3] = "";
        if (*url == '%' && url[1] && url[2]) {
            memcpy(hex, url + 1, 2);
            url += 2;
        }
        out[n++] = *hex ? (char)strtoul(hex, NULL, 16) : *url;
    }
    out[n] = 0;
    while (n && !valid_utf8(out, n))
        out[--n] = 0;
}
