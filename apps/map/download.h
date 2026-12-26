/* Map search and downloads. Only Enter sends a query or starts a download.
 * Keep raw tiles and unfinished maps out of the list. */
#pragma once
#include "update/json.h"

#define TILES "https://tiles.openfreemap.org/planet"
#define AGENT "User-Agent: SumiOS-Map/1.2 (+https://github.com/Arkazzae/SumiOS)\r\n"
enum { RESULTS = 4, GEO_SIZE = 6144 };
enum { LIBRARY, TYPING, LOOKUP, CHOOSE, MANIFEST, FETCH, CONVERT, COMPLETE, NOTICE };
typedef struct {
    char name[64], region[64], country[8];
    double lat, lon;
    bool north, east;
} city_t;

typedef struct {
    compiler_t compiler;
    char query[56], prefix[100], tile_path[52], temp[52], dest[120];
    bool own_temp, own_tile;
    city_t cities[RESULTS];
    int count, pick, error;
    city_map_t map;
    uint32_t total;
    uint8_t bytes[GEO_SIZE];
    json_t json;
} download_t;

static bool location(void *ctx, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    download_t *d = ctx;
    if (j->depth == 1 && !strcmp(json_key(j), "error"))
        return false;
    if (j->depth != 3 || strcmp(j->key[1], "results") || j->index[2] >= RESULTS)
        return true;
    city_t *city = &d->cities[j->index[2]];
    const char *key = json_key(j);
    if (kind == JSON_STRING && n && n == strlen(text) && valid_utf8(text, n)) {
        if (!strcmp(key, "name"))
            copy_text(city->name, sizeof city->name, text);
        if (!strcmp(key, "admin1"))
            copy_text(city->region, sizeof city->region, text);
        if (!strcmp(key, "country_code"))
            copy_text(city->country, sizeof city->country, text);
    } else if (kind == JSON_NUMBER) {
        if (!strcmp(key, "latitude")) {
            city->lat = strtod(text, NULL);
            city->north = city->lat >= -85 && city->lat <= 85;
        } else if (!strcmp(key, "longitude")) {
            city->lon = strtod(text, NULL);
            city->east = city->lon >= -180 && city->lon <= 180;
        }
    }
    return true;
}

static bool places(download_t *d, int n)
{
    memset(d->cities, 0, sizeof d->cities);
    d->pick = d->count = 0;
    json_start(&d->json, location, d);
    d->json.clip_strings = true;
    if (!json_feed(&d->json, d->bytes, n) || !json_end(&d->json))
        return false;
    for (int i = 0; i < RESULTS; i++) {
        city_t *city = &d->cities[i];
        if (city->name[0] && city->north && city->east)
            d->cities[d->count++] = *city;
    }
    return true;
}

/* Validate the version segment, never use an arbitrary URL from TileJSON. */
static bool atlas(void *ctx, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    download_t *d = ctx;
    if (j->depth == 2 && !strcmp(j->key[1], "tiles") && kind == JSON_STRING &&
        n == strlen(text) && !strncmp(text, TILES "/", sizeof TILES)) {
        size_t k = strspn(text + sizeof TILES, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-");
        if (k && k + sizeof TILES < sizeof d->prefix && !strcmp(text + sizeof TILES + k, "/{z}/{x}/{y}.pbf")) {
            memcpy(d->prefix, text, sizeof TILES + k);
            d->prefix[sizeof TILES + k] = 0;
        }
    }
    return true;
}

static void cleanup(download_t *d)
{
    compiler_t *c = &d->compiler;
    if (c->in.file)
        os_close(c->in.file);
    if (c->out)
        os_close(c->out);
    c->in.file = c->out = NULL;
    if (d->own_temp)
        os_remove(d->temp);
    if (d->own_tile)
        os_remove(d->tile_path);
    d->own_temp = d->own_tile = false;
}

static void notice(download_t *d, int *mode, int error)
{
    if (*mode == MANIFEST || *mode == FETCH || *mode == LOOKUP)
        os_cancel();
    cleanup(d);
    *mode = NOTICE;
    d->error = error;
    os_typing(false);
}

static int network_error(int r, int status)
{
    if (r == OS_OFFLINE) return TEXT_OFFLINE;
    if (r == OS_DENIED) return TEXT_DENIED;
    if (r == OS_TOO_LARGE) return TEXT_LARGE;
    if (status == 429 || status == 503) return TEXT_BUSY;
    return TEXT_NETWORK;
}

static void search(download_t *d, int *mode)
{
    if (!d->query[0])
        return;
    char url[320], encoded[3 * sizeof d->query], *dst = encoded;
    static const char digits[] = "0123456789ABCDEF";
    for (const char *p = d->query; *p; ++p) {
        unsigned b = (uint8_t)*p;
        if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || (b >= '0' && b <= '9'))
            *dst++ = b;
        else {
            *dst++ = '%';
            *dst++ = digits[b >> 4];
            *dst++ = digits[b & 15];
        }
    }
    *dst = 0;
    snprintf(url, sizeof url, "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=4&language=%.2s&format=json",
             encoded, os_language());
    os_typing(false);
    int r = os_http(&(os_http_t){.method = "GET", .url = url, .headers = AGENT, .limit = GEO_SIZE});
    if (r == OS_PENDING)
        *mode = LOOKUP;
    else
        notice(d, mode, network_error(r, 0));
}

static bool available(const char *path)
{
    os_entry_t e;
    return !os_look(path, &e) && os_error() == OS_NOT_FOUND;
}

static bool paths(download_t *d)
{
    char name[64];
    copy_text(name, sizeof name, d->cities[d->pick].name);
    for (char *p = name; *p; ++p)
        if ((uint8_t)*p < 32 || strchr("\\/:*?\"<>|.", *p))
            *p = '_';
    for (int i = 1; i <= 99; ++i) {
        if (i == 1)
            snprintf(d->dest, sizeof d->dest, "/maps/%s.smap", name);
        else
            snprintf(d->dest, sizeof d->dest, "/maps/%s-%d.smap", name, i);
        if (available(d->dest)) {
            unsigned nonce = os_random();
            snprintf(d->temp, sizeof d->temp, "/maps/sm%08x.part", nonce);
            snprintf(d->tile_path, sizeof d->tile_path, "/maps/sm%08x.tile", nonce);
            return available(d->temp) && available(d->tile_path);
        }
    }
    return false;
}

static void download_city(download_t *d, int *mode)
{
    const city_t *place = &d->cities[d->pick];
    const double pi = 3.141592653589793;
    double x = (place->lon / 180 + 1) * (GRID / 2);
    double lat = place->lat * pi / 180;
    double y = (1 - log(tan(pi / 4 + lat / 2)) / pi) * (GRID / 2);
    int left = (int)floor(x - .5), top = (int)floor(y - .5);
    if (left < 0) left = 0;
    if (left > GRID - 2) left = GRID - 2;
    if (top < 0) top = 0;
    if (top > GRID - 2) top = GRID - 2;
    d->map = (city_map_t){{'S', 'M', 'V', '1'}, left, top, bound((int)lround((x - left) * TILE), SIDE),
                          bound((int)lround((y - top) * TILE), SIDE)};
    uint32_t free_kb, total;
    if (!os_space(&free_kb, &total))
        return notice(d, mode, TEXT_NOCARD);
    if (free_kb < 512)
        return notice(d, mode, TEXT_FULL);
    os_entry_t entry;
    if (!os_look("/maps", &entry) && !os_make_folder("/maps"))
        return notice(d, mode, TEXT_STORAGE);
    if (!paths(d))
        return notice(d, mode, TEXT_STORAGE);
    compiler_t *c = &d->compiler;
    memset(c, 0, sizeof *c);
    c->out = os_open(d->temp, OS_WRITE);
    if (!c->out)
        return notice(d, mode, TEXT_STORAGE);
    d->own_temp = true;
    d->total = 0;
    d->prefix[0] = 0;
    append(c, &d->map, sizeof d->map);
    json_start(&d->json, atlas, d);
    d->json.clip_strings = true;
    int r = os_http_stream(&(os_http_t){.method = "GET", .url = TILES, .headers = AGENT, .limit = CHUNK},
                           128 * 1024);
    if (r == OS_PENDING)
        *mode = MANIFEST;
    else
        notice(d, mode, network_error(r, 0));
}

static void next_tile(download_t *d, int *mode)
{
    compiler_t *c = &d->compiler;
    memset(&c->in, 0, sizeof c->in);
    c->seen = false;
    c->end = 0;
    if (!available(d->tile_path) || !(c->in.file = os_open(d->tile_path, OS_WRITE)))
        return notice(d, mode, TEXT_STORAGE);
    d->own_tile = true;
    char url[160];
    snprintf(url, sizeof url, "%s/13/%d/%d.pbf", d->prefix, d->map.left + c->tile % 2, d->map.top + c->tile / 2);
    int r = os_http_stream(&(os_http_t){.method = "GET", .url = url, .headers = AGENT, .limit = CHUNK},
                           TILE_LIMIT);
    if (r == OS_PENDING)
        *mode = FETCH;
    else
        notice(d, mode, network_error(r, 0));
}

static void advance(download_t *d, int *mode)
{
    compiler_t *c = &d->compiler;
    if (*mode == CONVERT) {
        int result = compile_step(c);
        if (!result)
            return;
        if (result < 0)
            return notice(d, mode, c->bad_card ? TEXT_STORAGE : TEXT_FORMAT);
        bool closed = !c->in.file || os_close(c->in.file);
        c->in.file = NULL;
        if (!closed || !os_remove(d->tile_path))
            return notice(d, mode, TEXT_STORAGE);
        d->own_tile = false;
        if (++c->tile < 4)
            return next_tile(d, mode);
        if (c->written <= sizeof d->map || !append(c, "\0", 2) || !flush_paths(c))
            return notice(d, mode, c->bad_card ? TEXT_STORAGE : TEXT_FORMAT);
        closed = os_close(c->out);
        c->out = NULL;
        if (!closed || !available(d->dest) || !os_rename(d->temp, d->dest))
            return notice(d, mode, TEXT_STORAGE);
        d->own_temp = false;
        *mode = COMPLETE;
        return;
    }
    os_http_meta_t meta = {0};
    int n = os_http_read(d->bytes, sizeof d->bytes, &meta);
    if (n == OS_PENDING)
        return;
    if (n < 0 || meta.status != 200)
        return notice(d, mode, network_error(n, meta.status));
    if (*mode == LOOKUP) {
        if (!places(d, n))
            return notice(d, mode, TEXT_FORMAT);
        if (!d->count)
            return notice(d, mode, TEXT_NOT_FOUND);
        *mode = CHOOSE;
    } else if (*mode == MANIFEST) {
        if (n) {
            if (!json_feed(&d->json, d->bytes, n))
                notice(d, mode, TEXT_FORMAT);
        } else if (!json_end(&d->json) || !d->prefix[0])
            notice(d, mode, TEXT_FORMAT);
        else
            next_tile(d, mode);
    } else if (n) {
        if (!os_write(c->in.file, d->bytes, n))
            return notice(d, mode, TEXT_STORAGE);
        c->in.size += n;
        d->total += n;
    } else {
        bool closed = !c->in.file || os_close(c->in.file);
        c->in.file = NULL;
        if (!closed)
            return notice(d, mode, TEXT_STORAGE);
        if (!c->in.size) {
            /* The tile provider serves empty water tiles without a body. */
            c->seen = true;
        } else if (!(c->in.file = os_open(d->tile_path, OS_READ)))
            return notice(d, mode, TEXT_STORAGE);
        *mode = CONVERT;
    }
}

static void download_key(download_t *d, int *mode, const os_key_t *k)
{
    if (k->kind == OS_RELEASE)
        return;
    if (*mode == NOTICE && (d->error == TEXT_CROWDED || d->error == TEXT_NOCARD)) {
        if (k->kind == OS_PRESS && (k->code == OS_KEY_ESC || k->code == OS_KEY_ENTER))
            *mode = LIBRARY;
        return;
    }
    if (k->code == OS_KEY_ESC) {
        if (k->kind != OS_PRESS)
            return;
        if (*mode == CHOOSE || *mode == LOOKUP || *mode == NOTICE) {
            if (*mode == LOOKUP)
                os_cancel();
            *mode = TYPING;
            os_typing(true);
        } else {
            if (*mode == MANIFEST || *mode == FETCH)
                os_cancel();
            cleanup(d);
            os_typing(false);
            *mode = LIBRARY;
        }
    } else if (*mode == TYPING) {
        if (k->code == OS_KEY_ENTER && k->kind == OS_PRESS)
            search(d, mode);
        else
            edit(d->query, sizeof d->query, k, false);
    } else if (*mode == CHOOSE) {
        if (k->code == OS_KEY_ENTER && k->kind == OS_PRESS)
            download_city(d, mode);
        else if (arrow(k->code))
            d->pick = step(d->pick, arrow(k->code), d->count);
    } else if (*mode == NOTICE && k->code == OS_KEY_ENTER && k->kind == OS_PRESS) {
        *mode = TYPING;
        os_typing(true);
    }
}

static int64_t download_draw(download_t *d, int *mode, gfx_surface_t *s, int64_t now)
{
    if (*mode == LOOKUP || *mode == MANIFEST || *mode == FETCH || *mode == CONVERT)
        advance(d, mode);
    clear(s, NIGHT);
    if (*mode == TYPING || *mode == LOOKUP) {
        L(12, 24, T(CITY), Medium, WHITE);
        box(s, 10, 36, 220, 32, 7, 0x26374c);
        field(s, 17, 57, d->query, 203, WHITE, *mode == TYPING);
        L(12, 88, *mode == TYPING ? T(FIND) : T(LOOKING), SmallB, ACCENT);
        L(12, 124, "Open-Meteo · GeoNames", Caption, SOFT);
    } else if (*mode == CHOOSE) {
        L(10, 19, T(CHOOSE), RowB, WHITE);
        int start = first_row(d->pick, d->count, 3);
        for (int i = start; i < d->count && i < start + 3; i++) {
            const city_t *city = &d->cities[i];
            int y = 40 + (i - start) * 25;
            bool on = i == d->pick;
            if (on)
                box(s, 6, y - 17, 228, 24, 6, ACCENT);
            char row[144];
            snprintf(row, sizeof row, "%s  %s  %s", city->name, city->country, city->region);
            fit(11, y, row, Small, on ? NIGHT : WHITE, 218);
        }
        C(120, 124, T(GET), CaptionB, ACCENT);
    } else if (*mode == NOTICE) {
        C(120, 54, text_in(os_language(), d->error), SmallB, WHITE);
        C(120, 85, T(AGAIN), Caption, ACCENT);
    } else if (*mode == COMPLETE) {
        C(120, 37, T(READY), Medium, ACCENT);
        const char *name = d->dest + 6;
        if (width(name, RowB) > 220)
            fit(10, 67, name, RowB, WHITE, 220);
        else
            C(120, 67, name, RowB, WHITE);
        C(120, 111, T(OPEN), SmallB, SOFT);
    } else {
        char status[48];
        const char *name = d->cities[d->pick].name;
        if (width(name, Medium) > 220)
            fit(10, 23, name, Medium, WHITE, 220);
        else
            C(120, 23, name, Medium, WHITE);
        C(120, 48, *mode == CONVERT ? T(DRAWING) : T(GETTING), Small, SOFT);
        fill(s, 14, 62, 212, 4, 0x39435b);
        fill(s, 14, 62, d->compiler.tile * 53 + (*mode == CONVERT ? 43 : 7), 4, ACCENT);
        snprintf(status, sizeof status, "%d / 4    %u KB", d->compiler.tile + 1, (unsigned)d->total / 1024);
        C(120, 88, status, Mono, WHITE);
        L(12, 123, "OpenFreeMap", Caption, SOFT);
        R(228, 123, T(CANCEL), CaptionB, ACCENT);
    }
    return *mode == CONVERT ? now : *mode == FETCH || *mode == MANIFEST || *mode == LOOKUP
                                      ? now + 20000 : OS_NEVER;
}
