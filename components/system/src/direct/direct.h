/* The native packages and authenticated Portal share this bounded dispatcher.
 * Only the firmware chooses endpoints. No HTTP proxy and no browser-side secrets. */
#pragma once
#include "sumios/connect.h"
#include "sumios/play.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { CONFIG_BYTES = 4096, PROFILES = 8, ATTRS = 12 };
typedef struct {
    char *key[ATTRS], *value[ATTRS];
    unsigned count;
} profile_t;

typedef struct {
    const char *app, *action;
    char *input, *out;
    size_t limit, used;
    bool portal;
    profile_t *profile;
    int index;
} direct_t;

typedef bool sink_t(void *, const uint8_t *, size_t);
typedef struct channel stream_t;
bool direct_app(const char *id);
int direct_run(direct_t *d);
const char *get_field(const profile_t *p, const char *name);
const char *direct_fault(const char *id, const profile_t *p);
/* The profiles in the text of a service's file, which they then point into.
 * Their number, or -1 for a file that the service cannot use. */
int direct_profiles(const char *id, char *ini, profile_t profiles[PROFILES]);
static inline bool eq(const char *a, const char *b)
{
    return a && b && !strcmp(a, b);
}
static inline bool op(direct_t *d, const char *a)
{
    return eq(d->action, a);
}
static inline const char *field(direct_t *d, const char *k)
{
    return get_field(d->profile, k);
}
static inline bool flag(direct_t *d, const char *k)
{
    return eq(field(d, k), "1");
}
int number(const char *s, int max);
bool put(direct_t *d, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void clip(char *to, size_t cap, const char *src, bool multiline);
void erase_bytes(void *memory, size_t count);
int api_request(direct_t *d);
int mail_request(direct_t *d);
void plain_text(char *s);
int feed_request(direct_t *d, int max_items);
int ftp_request(direct_t *d);
int ssh_request(direct_t *d);

/* Device IO. Tests feed protocol transcripts through this same interface. */
bool interrupted(void);
int network_ready(void);
int fetch_url(direct_t *d, const char *url, bool post, sink_t *sink, void *ctx);
bool subsonic_token(const char *password, char salt[25], char token[33]);
bool decode_cover(const uint8_t *bytes, size_t n, void *pixels);
int music_command(const char *action, const os_track_t *tracks, int count, int first, direct_t *d);
int profile_load(const char *file, char *out, size_t cap);
bool profile_store(const char *id, const char *contents);
stream_t *stream_open(const char *host, int port, bool tls);
bool stream_secure(stream_t *c);
int stream_read(stream_t *c, void *data, size_t n);
bool stream_write(stream_t *c, const void *data, size_t n);
void stream_close(stream_t *c);
uint32_t transfer_nonce(void);
int server_code(stream_t *c, char *line, size_t cap);
int read_line(stream_t *c, char *line, size_t cap);
bool command(stream_t *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
typedef struct transfer transfer_t;
transfer_t *file_start(const char *name, bool upload, uint32_t size);
bool file_piece(transfer_t *f, void *bytes, size_t n);
bool file_end(transfer_t *f, bool commit);
