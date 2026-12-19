/* Paths on the card as the portal takes them (section 4 of its HTTP contract), and the parameters
 * of a query string that carry them. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

enum {
    PORTAL_PATH_MAX = 255, /* Bytes. */
};

/* Absolute, valid UTF-8, '/' between non-empty segments that are not . or .., no backslash and no
 * control character (C0, DEL or C1), no '/' at the end except for the root, at most
 * PORTAL_PATH_MAX bytes. */
bool portal_path_ok(const char *path, size_t size);

/* The root VPN folder and conventional short aliases. Pass a root component,
 * optionally followed by / and the rest of the path, without the initial slash. */
bool portal_vpn_root(const char *name, size_t size);

/* Whether a path that passed portal_path_ok belongs to the system, which refuses to write, remove,
 * make or move it: the root itself, /vpn and every name in the root that starts with sumios, such as the
 * update files and the folder of the device tests, with all that is inside. The card ignores
 * letter case and trailing dots and spaces, and also answers to the short 8.3 names, so a name in
 * the root with ~ and a digit counts as well. */
bool portal_path_owned(const char *path, size_t size);

typedef enum {
    PORTAL_QUERY_OK,
    PORTAL_QUERY_MISSING,
    PORTAL_QUERY_BAD, /* A bad % escape, %00, a second one of the name, or too long for `out`. */
} portal_query_t;

/* The parameter `name` of a query string such as path=/notes&download=1, decoded into `out` with a
 * zero at the end; `size` set to its length. %XX escapes are decoded, and + is a space as in a form
 * or URLSearchParams. Names are compared as they are written. */
portal_query_t portal_query(const char *query, size_t query_size, const char *name, char *out,
                            size_t out_size, size_t *size);
