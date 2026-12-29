/* What the service answers. Every byte may be hostile: names come over the air. An answer is read
 * only when all of it is right, and nothing is written before that. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum {
    NETS = 32,
    NET_NAME = 32,   /* Bytes, as the standard has it. */
    MS_MAX = 9999,
    MS_NONE = -1,    /* Nobody answered. */
    LAST_CHANNEL = 14,
    /* The longest right answers. */
    INFO_MOST = 163,
    SCAN_MOST = NETS * (sizeof "14\t-127\tother\t" - 1 + NET_NAME + 1),
    PING_MOST = 39,
    WORD_MOST = 7,
};

typedef enum { OPEN, WEP, WPA, WPA2, WPA3, OTHER, SECURITIES } security_t;

typedef struct {
    char name[NET_NAME + 1];
    uint8_t channel, security;
    int8_t rssi;
} net_t;

typedef struct {
    net_t net;
    uint32_t address, mask, gateway, dns; /* 192.0.2.1 is 0xC0000201. */
} info_t;

typedef struct {
    const char *at;
    size_t size;
} span_t;

/* Takes what stands before `stop`, and `stop`, from the front. False when there is none. */
static inline bool cut(span_t *from, char stop, span_t *out)
{
    const char *end = from->size ? memchr(from->at, stop, from->size) : NULL;
    if (!end)
        return false;
    *out = (span_t){from->at, (size_t)(end - from->at)};
    from->size -= out->size + 1;
    from->at = end + 1;
    return true;
}

static inline bool is_word(span_t s, const char *word)
{
    return s.size == strlen(word) && !memcmp(s.at, word, s.size);
}

/* Whole numbers of up to five digits as a program writes them: no plus, no zeros in front. */
static inline bool read_number(span_t s, int low, int high, int *out)
{
    bool minus = s.size && *s.at == '-';
    s.at += minus;
    s.size -= minus;
    if (!s.size || s.size > 5 || (*s.at == '0' && (s.size > 1 || minus)))
        return false;
    int n = 0;
    for (size_t i = 0; i < s.size; i++) {
        if (s.at[i] < '0' || s.at[i] > '9')
            return false;
        n = n * 10 + s.at[i] - '0';
    }
    n = minus ? -n : n;
    if (n < low || n > high)
        return false;
    *out = n;
    return true;
}

static inline bool read_ip(span_t s, uint32_t *out)
{
    uint32_t ip = 0;
    for (int i = 0, n; i < 4; i++) {
        span_t part = s;
        if (i < 3 && !cut(&s, '.', &part))
            return false;
        if (!read_number(part, 0, 255, &n))
            return false;
        ip = ip << 8 | (uint32_t)n;
    }
    *out = ip;
    return true;
}

static inline int hex_digit(char c)
{
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                  : -1;
}

static inline bool read_mac(span_t s, uint8_t out[6])
{
    uint8_t mac[6];
    if (s.size != 17)
        return false;
    for (int i = 0; i < 6; i++) {
        int high = hex_digit(s.at[3 * i]), low = hex_digit(s.at[3 * i + 1]);
        if (high < 0 || low < 0 || (i < 5 && s.at[3 * i + 2] != ':'))
            return false;
        mac[i] = (uint8_t)(high << 4 | low);
    }
    memcpy(out, mac, sizeof mac);
    return true;
}

/* Whether a device may have this address: one of a group, or none at all, cannot be woken. */
static inline bool single_mac(const uint8_t mac[6])
{
    return !(mac[0] & 1) && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]);
}

/* Bytes that are not UTF-8 stay: a neighbour's network may have them. They are drawn as boxes. */
static inline bool read_name(span_t s, char out[NET_NAME + 1])
{
    if (s.size > NET_NAME)
        return false;
    for (size_t i = 0; i < s.size; i++)
        if ((unsigned char)s.at[i] < 32 || s.at[i] == 127)
            return false;
    memcpy(out, s.at, s.size);
    out[s.size] = 0;
    return true;
}

static inline bool read_security(span_t s, uint8_t *out)
{
    static const char words[SECURITIES][6] = {"open", "wep", "wpa", "wpa2", "wpa3", "other"};
    for (int i = 0; i < SECURITIES; i++)
        if (is_word(s, words[i])) {
            *out = (uint8_t)i;
            return true;
        }
    return false;
}

static inline bool read_channel_and_rssi(span_t channel, span_t rssi, net_t *out)
{
    int c = out->channel, r = out->rssi;
    if ((channel.at && !read_number(channel, 1, LAST_CHANNEL, &c)) ||
        (rssi.at && !read_number(rssi, -127, 0, &r)))
        return false;
    out->channel = (uint8_t)c;
    out->rssi = (int8_t)r;
    return true;
}

/* Each key once, in any order. */
static inline bool read_info(const char *text, size_t size, info_t *out)
{
    enum { NAME, RSSI, CHANNEL, SECURITY, ADDRESS, MASK, GATEWAY, DNS, KEYS };
    static const char keys[KEYS][9] = {"name",    "rssi", "channel", "security",
                                       "address", "mask", "gateway", "dns"};
    span_t rest = {text, size}, line, key;
    info_t info = {0};
    unsigned seen = 0;
    while (rest.size) {
        if (!cut(&rest, '\n', &line) || !cut(&line, '\t', &key))
            return false;
        int k = 0;
        while (k < KEYS && !is_word(key, keys[k]))
            k++;
        if (k == KEYS || seen >> k & 1)
            return false;
        seen |= 1u << k;
        const span_t none = {0};
        uint32_t *ips[] = {&info.address, &info.mask, &info.gateway, &info.dns};
        if (!(k == NAME       ? read_name(line, info.net.name)
              : k == RSSI     ? read_channel_and_rssi(none, line, &info.net)
              : k == CHANNEL  ? read_channel_and_rssi(line, none, &info.net)
              : k == SECURITY ? read_security(line, &info.net.security)
                              : read_ip(line, ips[k - ADDRESS])))
            return false;
    }
    if (seen != (1u << KEYS) - 1 || !info.address || (~info.mask & (~info.mask + 1)))
        return false;
    *out = info;
    return true;
}

static inline bool read_net(span_t line, net_t *out)
{
    span_t channel, rssi, security;
    return cut(&line, '\t', &channel) && cut(&line, '\t', &rssi) && cut(&line, '\t', &security) &&
           read_channel_and_rssi(channel, rssi, out) && read_security(security, &out->security) &&
           read_name(line, out->name);
}

/* The networks by channel, and on one channel as they came. Their number, or -1. */
static inline int read_scan(const char *text, size_t size, net_t out[NETS])
{
    span_t rest = {text, size}, line;
    net_t net = {0};
    int count = 0;
    for (; rest.size; count++)
        if (count == NETS || !cut(&rest, '\n', &line) || !read_net(line, &net))
            return -1;
    rest = (span_t){text, size};
    for (int i = 0; i < count; i++) {
        if (!cut(&rest, '\n', &line) || !read_net(line, &net))
            return -1;
        int at = i;
        for (; at && out[at - 1].channel > net.channel; at--)
            out[at] = out[at - 1];
        out[at] = net;
    }
    return count;
}

typedef struct {
    uint32_t ip;
    int ms; /* Or MS_NONE. */
    uint8_t mac[6];
    bool has_mac;
} echo_t;

static inline bool read_echo(const char *text, size_t size, echo_t *out)
{
    span_t rest = {text, size}, line, ip, ms;
    echo_t echo = {.ms = MS_NONE};
    if (!cut(&rest, '\n', &line) || rest.size || !cut(&line, '\t', &ip) ||
        !cut(&line, '\t', &ms) || !read_ip(ip, &echo.ip) || !echo.ip ||
        !(is_word(ms, "-") || read_number(ms, 0, MS_MAX, &echo.ms)) ||
        (line.size && !read_mac(line, echo.mac)))
        return false;
    echo.has_mac = line.size && single_mac(echo.mac);
    *out = echo;
    return true;
}

/* A single word, with or without the end of its line. */
static inline bool answer_is(const char *text, size_t size, const char *word)
{
    size -= size && text[size - 1] == '\n';
    return is_word((span_t){text, size}, word);
}
