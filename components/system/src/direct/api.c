/* Read one remote object at a time. JSON_DEPTH and the response budget do not
 * depend on the size of the repository, container list or music collection. */
#include "direct.h"
#include "update/json.h"
#include <ctype.h>
enum mode { ISSUES, RUNS, ISSUE, COMMENTS, JOBS, PATCH, CONTAINERS, ALBUMS, TRACKS, ART };
typedef struct {
    char id[151], name[161], author[66], date[36], reference[56], status[40], extra[24];
    bool pr;
} row_t;
typedef struct {
    direct_t *d;
    json_t j;
    enum mode mode;
    row_t row;
    char *value, *body;
    size_t size;
    int count, depth, err;
    bool comments, ok;
    int requested, page, songs, bytes;
    char art[160], artist[51];
} api_t;

static void append_text(direct_t *d, const char *s)
{
    clip(d->out + d->used, d->limit - d->used + 1, s, true);
    d->used += strlen(d->out + d->used);
}

static bool escape(char *dst, size_t cap, const char *s)
{
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (isalnum(*p) || strchr("-._~", *p)) {
            if (n + 1 >= cap)
                return false;
            dst[n++] = (char)*p;
        } else {
            if (n + 3 >= cap)
                return false;
            snprintf(dst + n, 4, "%%%02X", *p);
            n += 3;
        }
    }
    dst[n] = 0;
    return true;
}
static bool sub_url(direct_t *d, char *url, size_t cap, const char *method, const char *id,
                    const char *more)
{
    char salt[25], token[33], user[365], key[481];
    const char *base = field(d, "url");
    int n = (int)strlen(base);
    while (n && base[n - 1] == '/')
        n--;
    if (!escape(user, sizeof user, field(d, "user")) || !escape(key, sizeof key, id) ||
        !subsonic_token(field(d, "password"), salt, token))
        return false;
    int size = snprintf(url, cap, "%.*s/rest/%s.view?u=%s&t=%s&s=%s&v=1.16.1&c=SumiOS&f=json%s%s%s",
                        n, base, method, user, token, salt, *id ? "&id=" : "", key, more);
    return size > 0 && (size_t)size < cap;
}

static void track(api_t *a)
{
    direct_t *d = a->d;
    row_t *r = &a->row;
    if (!r->id[0])
        return;
    char url[OS_SOURCE_MAX + 1];
    if (!sub_url(d, url, sizeof url, "stream", r->id, "&format=mp3&maxBitRate=192")) {
        a->err = OS_TOO_LARGE;
        return;
    }
    clip(r->name, 89, r->name, false);
    int cost = (int)(strlen(url) + strlen(r->name) + 53);
    if (a->bytes + cost > OS_TRACKS_TEXT || a->songs >= OS_TRACKS_MAX) {
        a->page++;
        a->songs = 0;
        a->bytes = 0;
    }
    a->bytes += cost;
    a->songs++;
    if (a->requested == a->page) {
        const char *source = d->portal && !op(d, "play") ? r->id : url;
        if (!put(d, "%s\t%s\t%s\n", r->name, r->extra, source))
            a->err = OS_TOO_LARGE;
    }
}

static void finish_row(api_t *a)
{
    direct_t *d = a->d;
    row_t *r = &a->row;
    char *clock = strchr(r->date, 'T');
    if (clock && strlen(clock) > 5)
        clock[6] = 0;
    const char *stamp = clock ? clock + 1 : r->date;
    switch (a->mode) {
    case ISSUES:
    case RUNS:
        if (!*r->id || !r->name[0] || a->count >= 25)
            break;
        if (a->mode == ISSUES)
            snprintf(r->reference, sizeof r->reference, "#%.32s", r->id);
        put(d, "%s\t%s\t%s\t%s\t%s\t@%s\t%s\n", field(d, "repo"),
            a->mode == RUNS ? "x"
            : r->pr         ? "p"
                            : "i",
            r->name, r->reference, r->id, r->author, stamp);
        break;
    case ISSUE:
        append_text(d, a->body[0] ? a->body : r->name);
        break;
    case COMMENTS:
        put(d, "\n\n@%s\n", r->author);
        append_text(d, a->body);
        break;
    case JOBS:
        put(d, "%s  %s\n", r->name, r->status);
        break;
    case PATCH:
        if (!a->count)
            put(d, "%s\t+%s\t−%s\n", r->name, r->extra, r->reference);
        else
            put(d, "\n\n%s\n", r->name);
        append_text(d, a->body[0] ? a->body : r->status);
        break;
    case CONTAINERS:
        if (strlen(r->id) == 64 && a->count < 28)
            put(d, "%s\t%s\t%s\t%s\n", r->id, r->name + (r->name[0] == '/'), r->status, r->author);
        break;
    case ALBUMS:
        if (*r->id && a->count < 20)
            put(d, "%s\t%s\t%s\t%s\n", r->id, r->name, r->author, r->extra);
        break;
    case TRACKS:
        track(a);
        break;
    case ART:
        break;
    }
    a->count++;
}

static bool event(void *arg, const json_t *j, json_kind_t k, const char *v, size_t n)
{
    api_t *a = arg;
    row_t *r = &a->row;
    const char *key = json_key(j);
    int level = j->depth;
    bool sub = a->mode >= ALBUMS;
    if (sub) {
        if (!eq(j->key[1], "subsonic-response"))
            return true;
        if (level == 2 && eq(key, "status"))
            a->ok = eq(v, "ok");
        if (level == 3 && eq(j->key[2], "album") && v) {
            if (eq(key, "coverArt") && n < sizeof a->art)
                clip(a->art, sizeof a->art, v, false);
            if (eq(key, "artist"))
                clip(a->artist, sizeof a->artist, v, false);
        }
        if (a->mode == ART || !eq(j->key[2], a->mode == ALBUMS ? "albumList2" : "album") ||
            !eq(j->key[3], a->mode == ALBUMS ? "album" : "song"))
            return true;
    }
    if (a->mode == RUNS && !eq(j->key[1], "workflow_runs"))
        return true;
    if (a->mode == JOBS && !eq(j->key[1], "jobs"))
        return true;
    int depth = a->depth;
    if (level == depth) {
        if (k == JSON_OBJECT) {
            memset(r, 0, sizeof *r);
            a->body[0] = 0;
        }
        if (k == JSON_CLOSE)
            finish_row(a);
        return true;
    }
    if (level == depth + 2 && v) {
        if (eq(key, "login") && (eq(j->key[depth + 1], "user") || eq(j->key[depth + 1], "actor")))
            clip(r->author, sizeof r->author, v, false);
        if (a->mode == CONTAINERS && eq(j->key[depth + 1], "Names") && !j->index[level])
            clip(r->name, sizeof r->name, v, false);
    }
    if (level != depth + 1)
        return true;
    if (eq(key, "pull_request") && k == JSON_OBJECT)
        r->pr = true;
    if (!v || memchr(v, 0, n))
        return true;
    if (eq(key, "number") && a->mode == ISSUES)
        clip(r->id, sizeof r->id, v, false);
    if (eq(key, "id") && a->mode != ISSUES && n < sizeof r->id)
        clip(r->id, sizeof r->id, v, false);
    if (eq(key, "title") || eq(key, "name") || eq(key, "filename"))
        clip(r->name, a->mode == ALBUMS ? 67 : sizeof r->name, v, false);
    if (eq(key, "updated_at"))
        clip(r->date, sizeof r->date, v, false);
    if (eq(key, "head_branch") || eq(key, "deletions"))
        clip(r->reference, sizeof r->reference, v, false);
    if (eq(key, "conclusion") || eq(key, "status") || eq(key, "State"))
        clip(r->status, sizeof r->status, v, false);
    if (eq(key, "comments") && !eq(v, "0"))
        a->comments = true;
    if (eq(key, "body") || eq(key, "patch"))
        clip(a->body, a->size, v, true);
    if (eq(key, "additions") || eq(key, "duration") || eq(key, "year"))
        clip(r->extra, sizeof r->extra, v, false);
    if (eq(key, "Id") && a->mode == CONTAINERS)
        clip(r->id, sizeof r->id, v, false);
    if (eq(key, "Image") || eq(key, "artist"))
        clip(r->author, sub ? 51 : sizeof r->author, v, false);
    return true;
}
static bool json_bytes(void *ctx, const uint8_t *p, size_t n)
{
    api_t *a = ctx;
    return json_feed(&a->j, p, n);
}
static int json_fetch(api_t *a, const char *url, enum mode mode, int depth)
{
    a->mode = mode;
    a->depth = depth;
    a->count = 0;
    json_start(&a->j, event, a);
    a->j.value = a->value;
    a->j.capacity = (uint16_t)a->size;
    a->j.clip_strings = true;
    int r = fetch_url(a->d, url, false, json_bytes, a);
    if (r < 0)
        return r;
    if (!json_end(&a->j))
        return OS_FAILED_REQUEST;
    if (mode >= ALBUMS && !a->ok)
        return OS_DENIED;
    return a->err;
}

static int github(api_t *a)
{
    direct_t *d = a->d;
    const char *repo = field(d, "repo");
    char url[280];
    int n = snprintf(url, sizeof url, "https://api.github.com/repos/%s/", repo);
    char *suffix = url + n;
    size_t left = sizeof url - n;
    if (op(d, "list")) {
        strcpy(suffix, "issues?state=open&sort=updated&per_page=20");
        int r = json_fetch(a, url, ISSUES, 1);
        if (!r && flag(d, "actions")) {
            strcpy(suffix, "actions/runs?status=failure&per_page=5");
            size_t start = d->used;
            int extra = json_fetch(a, url, RUNS, 2);
            if (extra < 0 && start)
                d->used = start;
            else
                r = extra;
        }
        return r;
    }
    char *id = d->input, *kind = strsep(&id, "\t");
    if (!id || !*id || strlen(id) > 20 || id[strspn(id, "0123456789")])
        return OS_DENIED;
    if (op(d, "diff") && eq(kind, "p")) {
        snprintf(suffix, left, "pulls/%s/files?per_page=10", id);
        int r = json_fetch(a, url, PATCH, 1);
        return !r && !a->count ? OS_CHANGED : r;
    }
    if (!op(d, "read"))
        return OS_DENIED;
    if (eq(kind, "x") && flag(d, "actions")) {
        snprintf(suffix, left, "actions/runs/%s/jobs?per_page=20", id);
        return json_fetch(a, url, JOBS, 2);
    }
    if (!eq(kind, "i") && !eq(kind, "p"))
        return OS_DENIED;
    snprintf(suffix, left, "issues/%s", id);
    int r = json_fetch(a, url, ISSUE, 0);
    if (!r && a->comments && d->used < d->limit) {
        snprintf(suffix, left, "issues/%s/comments?per_page=10", id);
        r = json_fetch(a, url, COMMENTS, 1);
    }
    return r;
}

typedef struct {
    direct_t *d;
    uint32_t left;
    uint8_t header[8];
    unsigned at;
    bool raw;
} logs_t;
static bool log_bytes(void *ctx, const uint8_t *p, size_t n)
{
    logs_t *s = ctx;
    direct_t *d = s->d;
    for (size_t i = 0; i < n && d->used < d->limit; i++) {
        uint8_t c = p[i];
        if (!s->at && !s->left && c > 2)
            s->raw = true;
        if (s->raw || s->left) {
            if (s->left)
                s->left--;
            if (c)
                d->out[d->used++] = (char)c;
        } else {
            s->header[s->at++] = c;
            if (s->at == 8) {
                s->at = 0;
                for (int k = 4; k < 8; k++)
                    s->left = s->left * 256u + s->header[k];
            }
        }
    }
    return true;
}
static int docker(api_t *a)
{
    direct_t *d = a->d;
    char url[360];
    const char *id = d->input, *port = field(d, "port");
    int n = snprintf(url, sizeof url, "https://%s:%s/containers/", field(d, "host"),
                     *port ? port : "2376");
    if (op(d, "list")) {
        strcpy(url + n, "json?all=1&limit=28");
        return json_fetch(a, url, CONTAINERS, 1);
    }
    if (strlen(id) != 64 || id[strspn(id, "0123456789abcdef")])
        return OS_DENIED;
    if (op(d, "logs")) {
        snprintf(url + n, sizeof url - n, "%s/logs?stdout=1&stderr=1&tail=60", id);
        logs_t s = {.d = d};
        int r = fetch_url(d, url, false, log_bytes, &s);
        d->out[d->used] = 0;
        clip(d->out, d->limit + 1, d->out, true);
        d->used = strlen(d->out);
        return r;
    }
    if (!flag(d, "control") || !(op(d, "start") || op(d, "stop") || op(d, "restart")))
        return OS_DENIED;
    snprintf(url + n, sizeof url - n, "%s/%s", id, d->action);
    return fetch_url(d, url, true, NULL, NULL);
}

typedef struct {
    uint8_t *bytes;
    size_t n;
} image_t;
static bool image_bytes(void *ctx, const uint8_t *p, size_t n)
{
    image_t *image = ctx;
    if (n > 16384 - image->n)
        return false;
    memcpy(image->bytes + image->n, p, n);
    image->n += n;
    return true;
}
static int nami(api_t *a)
{
    direct_t *d = a->d;
    char url[1100];
    if (op(d, "albums")) {
        int page = number(d->input, 100000);
        if (page < 0)
            return OS_DENIED;
        char more[80];
        snprintf(more, sizeof more, "&type=newest&size=20&offset=%d", 20 * page);
        if (!sub_url(d, url, sizeof url, "getAlbumList2", "", more))
            return OS_TOO_LARGE;
        return json_fetch(a, url, ALBUMS, 4);
    }
    char *rest = d->input, *id = strsep(&rest, "\t"), *pg = rest ? strsep(&rest, "\t") : NULL;
    a->requested = pg ? number(pg, 100000) : 0;
    bool play = op(d, "play") && d->portal;
    int first = play ? number(rest, OS_TRACKS_MAX - 1) : 0;
    if (!*id || strlen(id) > 150 || a->requested < 0 || first < 0 ||
        (!play && !op(d, "cover") && !op(d, "tracks")))
        return OS_DENIED;
    if (!sub_url(d, url, sizeof url, "getAlbum", id, ""))
        return OS_TOO_LARGE;
    int r = json_fetch(a, url, op(d, "cover") ? ART : TRACKS, 4);
    if (r < 0)
        return r;
    if (play) {
        os_track_t list[OS_TRACKS_MAX];
        int count = 0;
        d->out[d->used] = 0;
        char *p = d->out;
        while (p && *p && count < OS_TRACKS_MAX) {
            char *line = strsep(&p, "\n"), *name = strsep(&line, "\t");
            strsep(&line, "\t");
            if (!line)
                return OS_FAILED_REQUEST;
            list[count++] =
                (os_track_t){.source = line, .title = name, .line = a->artist, .colour = 0x2513};
        }
        /* The paired browser never receives an authenticated stream URL. */
        r = first >= count ? OS_CHANGED : music_command("play", list, count, first, d);
        erase_bytes(d->out, d->used);
        d->used = 0;
        return r;
    }
    if (op(d, "tracks") || !*a->art)
        return 0;
    if (d->limit < 18432 || !sub_url(d, url, sizeof url, "getCoverArt", a->art, "&size=96"))
        return OS_TOO_LARGE;
    image_t image = {.bytes = malloc(16384)};
    if (!image.bytes)
        return OS_FAILED_REQUEST;
    r = fetch_url(d, url, false, image_bytes, &image);
    if (!r && decode_cover(image.bytes, image.n, d->out))
        d->used = 18432;
    free(image.bytes);
    return r;
}
int api_request(direct_t *d)
{
    size_t size = eq(d->app, "github") && !op(d, "list") ? 4096 : 512;
    api_t *a = calloc(1, sizeof *a + size * 2);
    if (!a)
        return OS_FAILED_REQUEST;
    a->d = d;
    a->size = size;
    a->value = (char *)(a + 1);
    a->body = a->value + size;
    int r = eq(d->app, "github") ? github(a) : eq(d->app, "docker") ? docker(a) : nami(a);
    erase_bytes(a, sizeof *a + size * 2);
    free(a);
    return r;
}
