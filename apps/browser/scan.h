/* Loops that see every byte of a page, a header or a form. Each one in assembly has a twin in C,
 * named _plain, that gives the same result: tests/device/browser_scan compares them. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The first `c` from `p` on, or `end`. Whole blocks of 16 that hold a byte of [p, end) are read,
 * and nothing else. */
const char *scan_byte(const char *p, const char *end, char c);
const char *scan_byte_plain(const char *p, const char *end, char c);

/* The bytes of [p, end) as application/x-www-form-urlencoded, written from `out` on. Returns where
 * they end, or NULL when fewer than three bytes were free before one of them, because an escaped
 * one takes three. No other bytes come out than letters, digits and * - . _ + %. */
char *url_encode(char *out, const char *limit, const char *p, const char *end);
char *url_encode_plain(char *out, const char *limit, const char *p, const char *end);

/* The way back, as much as fits before `limit`. A % without two digits stays as it is. */
char *url_decode(char *out, const char *limit, const char *p, const char *end);
char *url_decode_plain(char *out, const char *limit, const char *p, const char *end);
