/* 30-second TOTP, RFC 6238, SHA-1 and six decimal digits. */
#pragma once
#include "../common/ui.h"
static inline int decode_secret(const char *text, uint8_t out[64])
{
    uint32_t acc = 0;
    int bits = 0, n = 0, padding = 0;
    for (const char *p = text; *p; p++) {
        int c = lower(*p);
        if (c == ' ' || c == '-')
            continue;
        if (c == '=') {
            padding++;
            continue;
        }
        if (padding)
            return -1;
        int v = c >= 'a' && c <= 'z' ? c - 'a' : c >= '2' && c <= '7' ? 26 + c - '2' : -1;
        if (v < 0)
            return -1;
        acc = (acc << 5) | (unsigned)v;
        bits += 5;
        if (bits >= 8) {
            if (n >= 64)
                return -1;
            bits -= 8;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    if (n < 10 || bits >= 5 || (acc & ((1u << bits) - 1)) ||
        (padding && padding != (8 - ((n * 8 + 4) / 5) % 8) % 8))
        return -1;
    return n;
}
static inline int64_t epoch(const os_time_t *t)
{
    static const int days[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    if (t->month < 1 || t->month > 12 || t->year < 1970)
        return -1;
    int y = t->year - 1;
    int64_t d = 365 * (y - 1969) + y / 4 - y / 100 + y / 400 - (1969 / 4 - 1969 / 100 + 1969 / 400);
    y++;
    if (t->month > 2 && !(y % 4) && (y % 100 || !(y % 400)))
        d++;
    d += days[t->month - 1] + t->day - 1;
    return ((d * 24 + t->hour) * 60 + t->minute - t->zone) * 60 + t->second;
}
static inline int totp(const char *secret, int64_t utc)
{
    uint8_t key[64], mac[20], counter[8];
    int n = decode_secret(secret, key);
    uint64_t ticks = (uint64_t)utc / 30;
    for (int i = 7; i >= 0; i--) {
        counter[i] = (uint8_t)ticks;
        ticks >>= 8;
    }
    bool ok = n > 0 && utc >= 0 && os_totp_mac(key, n, counter, mac);
    erase(key, sizeof key);
    if (!ok)
        return -1;
    int at = mac[19] & 15;
    uint32_t number = mac[at] & 127;
    for (int i = 1; i <= 3; i++)
        number = (number << 8) | mac[at + i];
    erase(mac, sizeof mac);
    return (int)(number % 1000000);
}
