/* Map search and downloads. Only Enter sends a query or starts a download.
 * Keep raw tiles and unfinished maps out of the list. */
#pragma once
#include "update/json.h"

#define TILES "https://tiles.openfreemap.org/planet"
#define AGENT "User-Agent: SumiOS-Map/1.4 (+https://github.com/Arkazzae/SumiOS)\r\n"
enum { RESULTS = 4, GEO_SIZE = 6144 };
enum { LIBRARY, TYPING, LOOKUP, CHOOSE, SCOPE, BOUNDS, MANIFEST, FETCH, CONVERT, NEXT_PART, COMPLETE, NOTICE };
typedef struct {
    char name[64], region[64], country[8];
    double lat, lon;
    bool north, east;
} city_t;
#include "area.h"

typedef struct {
    compiler_t compiler;
    char query[56], prefix[100], tile_path[52], temp[52], dest[120];
    bool own_temp, own_tile;
    city_t cities[RESULTS];
    int count, pick, error;
    area_t center, whole;
    bool full, back_to_scope;
    uint32_t offsets[MAX_TILES + 1];
    uint32_t total, batch;
    json_t json;
} download_t;
_Static_assert(GEO_SIZE <= sizeof(((compiler_t *)0)->response), "search response");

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
    if (!json_feed(&d->json, d->compiler.response, n) || !json_end(&d->json))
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

static bool pending_http(int mode)
{
    return mode == MANIFEST || mode == FETCH || mode == LOOKUP || mode == BOUNDS;
}

static void notice(download_t *d, int *mode, int error)
{
    d->back_to_scope = *mode == BOUNDS || *mode == SCOPE || *mode == MANIFEST ||
                       *mode == FETCH || *mode == CONVERT;
    if (pending_http(*mode))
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

static void encode(char *dst, const char *name)
{
    static const char digits[] = "0123456789ABCDEF";
    for (const char *p = name; *p; ++p) {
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
}

static void search(download_t *d, int *mode)
{
    char url[360], encoded[3 * sizeof d->cities[0].name];
    bool bounds = *mode == SCOPE;
    if (bounds) {
        const city_t *city = &d->cities[d->pick];
        char lat[16], lon[16];
        degrees(lat, lround(city->lat * 1000000), 10);
        degrees(lon, lround(city->lon * 1000000), 10);
        encode(encoded, city->name);
        snprintf(url, sizeof url, "https://photon.komoot.io/api/?q=%s&layer=city&lat=%s&lon=%s&limit=%d",
                 encoded, lat, lon, MATCHES);
    } else {
        if (!d->query[0])
            return;
        encode(encoded, d->query);
        snprintf(url, sizeof url, "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=%d&language=%.2s&format=json",
                 encoded, RESULTS, os_language());
        os_typing(false);
    }
    int r = os_http(&(os_http_t){.method = "GET", .url = url, .headers = AGENT, .limit = GEO_SIZE});
    if (r == OS_PENDING)
        *mode = bounds ? BOUNDS : LOOKUP;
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
    const char *suffix = d->full ? T(SUFFIX) : "";
    for (int i = 1; i <= 99; ++i) {
        if (i == 1)
            snprintf(d->dest, sizeof d->dest, "/maps/%s%s.smap", name, suffix);
        else
            snprintf(d->dest, sizeof d->dest, "/maps/%s%s-%d.smap", name, suffix, i);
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
    const area_t *area = d->full ? &d->whole : &d->center;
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
    d->total = d->batch = 0;
    d->prefix[0] = 0;
    c->local = d->full;
    if (d->full)
        append(c, area, sizeof *area);
    else {
        const city_map_t *m = &area->map;
        legacy_map_t center = {{'S', 'M', 'V', '1'}, m->left, m->top, m->cx, m->cy};
        append(c, &center, sizeof center);
    }
    d->offsets[0] = c->written;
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
    /* A tile can use up to TILE_LIMIT. Stop before asking for one that
     * could exceed the provider's limit for a user-started download. */
    if (d->batch > DOWNLOAD_LIMIT - TILE_LIMIT) {
        *mode = NEXT_PART;
        return;
    }
    memset(&c->in, 0, sizeof c->in);
    c->seen = false;
    c->end = 0;
    if (!available(d->tile_path) || !(c->in.file = os_open(d->tile_path, OS_WRITE)))
        return notice(d, mode, TEXT_STORAGE);
    d->own_tile = true;
    char url[160];
    const area_t *area = d->full ? &d->whole : &d->center;
    snprintf(url, sizeof url, "%s/%d/%d/%d.pbf", d->prefix, area->grid.zoom,
             area->map.left + c->tile % area->grid.cols, area->map.top + c->tile / area->grid.cols);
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
        d->offsets[++c->tile] = c->written;
        if (c->tile < tile_count(d->full ? d->whole.grid : d->center.grid))
            return next_tile(d, mode);
        if (c->written <= d->offsets[0])
            return notice(d, mode, TEXT_FORMAT);
        if ((!d->full && !append(c, "\0", 2)) || !flush_paths(c))
            return notice(d, mode, c->bad_card ? TEXT_STORAGE : TEXT_LARGE);
        if (d->full) {
            /* The index may span more than one 4 KiB path buffer. */
            uint32_t bytes = (c->tile + 1) * sizeof(uint32_t);
            if (bytes > MAP_LIMIT - c->written)
                return notice(d, mode, TEXT_LARGE);
            if (!os_write(c->out, d->offsets, bytes))
                return notice(d, mode, TEXT_STORAGE);
        }
        closed = os_close(c->out);
        c->out = NULL;
        if (!closed || !available(d->dest) || !os_rename(d->temp, d->dest))
            return notice(d, mode, TEXT_STORAGE);
        d->own_temp = false;
        *mode = COMPLETE;
        return;
    }
    os_http_meta_t meta = {0};
    int n = os_http_read(c->response, sizeof c->response, &meta);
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
    } else if (*mode == BOUNDS) {
        boundaries_t data = {.city = &d->cities[d->pick]};
        json_start(&d->json, feature_field, &data);
        d->json.clip_strings = true;
        if (!json_feed(&d->json, d->compiler.response, n) || !json_end(&d->json))
            return notice(d, mode, TEXT_FORMAT);
        const double *edge = closest(&data);
        if (!edge)
            return notice(d, mode, TEXT_MISSING);
        if (!area_for(data.city, edge, &d->whole))
            return notice(d, mode, TEXT_AREA_LIMIT);
        *mode = SCOPE;
    } else if (*mode == MANIFEST) {
        if (n) {
            d->batch += n;
            if (!json_feed(&d->json, d->compiler.response, n))
                notice(d, mode, TEXT_FORMAT);
        } else if (!json_end(&d->json) || !d->prefix[0])
            notice(d, mode, TEXT_FORMAT);
        else
            next_tile(d, mode);
    } else if (n) {
        if (!os_write(c->in.file, d->compiler.response, n))
            return notice(d, mode, TEXT_STORAGE);
        c->in.size += n;
        d->total += n;
        d->batch += n;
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
    if (*mode == NOTICE && d->back_to_scope &&
        (k->code == OS_KEY_ESC || k->code == OS_KEY_ENTER) && k->kind == OS_PRESS) {
        *mode = SCOPE;
        d->full = false;
        return;
    }
    if (k->code == OS_KEY_ESC) {
        if (k->kind != OS_PRESS)
            return;
        if (*mode == SCOPE)
            *mode = CHOOSE;
        else if (*mode == BOUNDS) {
            os_cancel();
            d->full = false;
            *mode = SCOPE;
        } else if (*mode == CHOOSE || *mode == LOOKUP || *mode == NOTICE) {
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
        if (k->code == OS_KEY_ENTER && k->kind == OS_PRESS) {
            area_for(&d->cities[d->pick], NULL, &d->center);
            d->whole = (area_t){0};
            d->full = false;
            *mode = SCOPE;
        } else if (arrow(k->code))
            d->pick = step(d->pick, arrow(k->code), d->count);
    } else if (*mode == SCOPE && k->kind == OS_PRESS) {
        if (arrow(k->code))
            d->full = !d->full;
        else if (k->code == OS_KEY_ENTER) {
            if (d->full && !d->whole.grid.cols)
                search(d, mode);
            else
                download_city(d, mode);
        }
    } else if (*mode == NEXT_PART && k->kind == OS_PRESS && k->code == OS_KEY_ENTER) {
        d->batch = 0;
        next_tile(d, mode);
    } else if (*mode == NOTICE && k->code == OS_KEY_ENTER && k->kind == OS_PRESS) {
        *mode = TYPING;
        os_typing(true);
    }
}

static void scope_draw(const download_t *d, gfx_surface_t *s, bool waiting)
{
    const city_t *city = &d->cities[d->pick];
    fit(10, 20, city->name, Medium, WHITE, 220);
    for (int i = 0; i < 2; ++i) {
        bool on = i == d->full;
        int y = 45 + i * 28;
        if (on)
            box(s, 6, y - 18, 228, 25, 6, ACCENT);
        L(13, y, i ? T(WHOLE) : T(CENTER), RowB, on ? NIGHT : WHITE);
        grid_t grid = i ? d->whole.grid : d->center.grid;
        char size[32];
        if (grid.cols) {
            int m = tile_width(city, grid);
            snprintf(size, sizeof size, "~%d × %d km", (m * grid.cols + 500) / 1000,
                     (m * grid.rows + 500) / 1000);
        } else
            strcpy(size, waiting ? "…" : "—");
        R(226, y, size, CaptionB, on ? NIGHT : SOFT);
    }
    grid_t current = d->full ? d->whole.grid : d->center.grid;
    if (current.cols) {
        char detail[64];
        snprintf(detail, sizeof detail, "%d %s  ·  %s", tile_count(current), T(TILES_COUNT), T(DETAIL));
        C(120, 99, detail, Caption, SOFT);
    } else
        C(120, 99, waiting ? T(CHECKING) : "Photon · © OpenStreetMap", Caption, SOFT);
    C(120, 124, waiting ? T(CANCEL) : current.cols ? T(GET) : T(CHECK), CaptionB, ACCENT);
}

static int64_t download_draw(download_t *d, int *mode, gfx_surface_t *s, int64_t now)
{
    if (pending_http(*mode) || *mode == CONVERT)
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
        C(120, 124, T(RANGE), CaptionB, ACCENT);
    } else if (*mode == SCOPE || *mode == BOUNDS) {
        scope_draw(d, s, *mode == BOUNDS);
    } else if (*mode == NOTICE) {
        C(120, 54, text_in(os_language(), d->error), SmallB, WHITE);
        C(120, 85, T(AGAIN), Caption, ACCENT);
    } else if (*mode == NEXT_PART) {
        char status[48];
        snprintf(status, sizeof status, "%d / %d    %u MB", d->compiler.tile, tile_count(d->whole.grid),
                 (unsigned)d->total / 1000000);
        C(120, 28, T(PART), RowB, WHITE);
        C(120, 56, status, Mono, SOFT);
        C(120, 89, T(CONTINUE), SmallB, ACCENT);
        C(120, 119, T(CANCEL), CaptionB, SOFT);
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
        int tiles = tile_count(d->full ? d->whole.grid : d->center.grid);
        int eighths = d->compiler.tile * 8 + (*mode == CONVERT ? 7 : *mode == FETCH ? 1 : 0);
        fill(s, 14, 62, eighths * 212 / (8 * tiles), 4, ACCENT);
        snprintf(status, sizeof status, "%d / %d    %u KB", d->compiler.tile + 1, tiles,
                 (unsigned)d->total / 1024);
        C(120, 88, status, Mono, WHITE);
        L(12, 123, "OpenFreeMap", Caption, SOFT);
        R(228, 123, T(CANCEL), CaptionB, ACCENT);
    }
    return *mode == CONVERT ? now : pending_http(*mode) ? now + 20000 : OS_NEVER;
}
