/* The files on the card (section 4 of the contract), through the FAT code of the SDK.
 *
 * The card belongs to the app and the player as well, so every call to it holds the system's lock
 * for files, through portal_port, and lets go before anything goes over the network. The portal
 * has its own file and folder in its block. A file an app holds open is locked by the FAT code:
 * the portal then answers 409 busy instead of fighting for it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "device.h"
#include "esp_log.h"
#include "esp_random.h"
#include "portal/json.h"
#include "portal/path.h"
#include "portal/fat_private.h"
#include "portal/web.h"
#ifdef SUMIOS_USB_PORTAL
#include "portal/transport.h"
#endif

enum {
    PATH_SIZE = PORTAL_PATH_MAX + 1,
    /* Bytes of a temporary name with its zero: ".portal-", 12 hex digits and ".part". */
    TEMPORARY = 26,
    PIECE = 4096,
};

static const char TAG[] = "portal";

/* What the FAT code said, as an answer. */
static esp_err_t failed(httpd_req_t *req, FRESULT r)
{
    switch (r) {
    case FR_NO_FILE:
    case FR_NO_PATH:
        return http_error(req, "404 Not Found", "missing");
    case FR_EXIST:
        return http_error(req, "409 Conflict", "exists");
    case FR_LOCKED:
    case FR_TOO_MANY_OPEN_FILES:
        return http_error(req, "409 Conflict", "busy");
    case FR_INVALID_NAME:
    case FR_INVALID_DRIVE: /* A : in a name reads as a drive. */
        return http_error(req, "400 Bad Request", "path");
    case FR_DISK_ERR:
    case FR_NOT_READY:
    case FR_INVALID_OBJECT:
    case FR_NOT_ENABLED:
    case FR_NO_FILESYSTEM:
        return http_error(req, "503 Service Unavailable", "card");
    default:
        ESP_LOGW(TAG, "the card answered %d", (int)r);
        return http_error(req, "500 Internal Server Error", "internal");
    }
}

/* A date and time as FAT keeps them, in seconds since 1970 on the same wall clock, 0 for the year
 * 1980 that means the time was not known. The same as fat_seconds of the system's files. */
static uint32_t fat_seconds(uint16_t date, uint16_t time)
{
    int year = 1980 + (date >> 9), month = date >> 5 & 15, day = date & 31;
    if (year == 1980 || month < 1 || month > 12 || day < 1)
        return 0;
    int y = year - (month <= 2), m = month <= 2 ? month + 9 : month - 3;
    int days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + day - 1 - 719468;
    return (uint32_t)days * 86400 + (time >> 11) * 3600u + (time >> 5 & 63) * 60u +
           (time & 31) * 2u;
}

/* A name of the form an upload writes to first: .portal-, 12 hex digits, .part. */
static bool temporary(const char *name)
{
    if (strlen(name) != TEMPORARY - 1 || strncmp(name, ".portal-", 8) || strcmp(name + 20, ".part"))
        return false;
    for (int i = 8; i < 20; i++)
        if (!strchr("0123456789abcdef", name[i]) || !name[i])
            return false;
    return true;
}

/* Such names belong to uploads, so nothing else may take one. */
static bool temporary_path(const char *path)
{
    return temporary(strrchr(path, '/') + 1);
}

/* A path parameter that passed the rules of section 4, or an answer. */
static bool path_of(httpd_req_t *req, const char *q, size_t qs, const char *name,
                    char out[PATH_SIZE], esp_err_t *answered)
{
    size_t n = 0;
    portal_query_t r = portal_query(q, qs, name, out, PATH_SIZE, &n);
    if (r == PORTAL_QUERY_OK && portal_path_ok(out, n) && !chat_path(out) &&
        !portal_vpn_root(out + 1, n - 1))
        return true;
    /* Given twice, or a broken escape, is a bad request; a path against the rules is a path. */
    *answered = r == PORTAL_QUERY_BAD ? http_error(req, "400 Bad Request", "bad_request")
                                      : http_error(req, "400 Bad Request", "path");
    return false;
}

static bool enter(httpd_req_t *req, esp_err_t *answered, char *path, char *to)
{
    if (!portal_port.card_enter()) {
        *answered = http_error(req, "503 Service Unavailable", "card");
        return false;
    }
    FRESULT r = public_root(path);
    if (r == FR_OK && to)
        r = public_root(to);
    if (r == FR_OK)
        return true;
    portal_port.card_leave();
    *answered = failed(req, r);
    return false;
}

static void leave(void)
{
    portal_port.card_leave();
}

/* What is at `path`: FR_OK and `info`, or why not. The root has no entry of its own. */
static FRESULT look(const char *path, FILINFO *info)
{
    if (!strcmp(path, "/")) {
        memset(info, 0, sizeof *info);
        info->fattrib = AM_DIR;
        return FR_OK;
    }
    return f_stat(path, info);
}

/* The folder a path is in, into `out`. */
static void parent(const char *path, char out[PATH_SIZE])
{
    const char *slash = strrchr(path, '/');
    size_t n = slash == path ? 1 : (size_t)(slash - path);
    memcpy(out, path, n);
    out[n] = 0;
}

static void entry(portal_json_t *w, const char *name, bool dir, uint32_t size, uint32_t time)
{
    portal_json_object(w);
    portal_json_key(w, "name");
    portal_json_string(w, name);
    portal_json_key(w, "dir");
    portal_json_bool(w, dir);
    portal_json_key(w, "size");
    portal_json_int(w, dir ? 0 : size);
    portal_json_key(w, "time");
    portal_json_int(w, time);
    portal_json_close(w);
}

static esp_err_t answer_entry(httpd_req_t *req, const char *path, const FILINFO *info)
{
    char json[PATH_SIZE * 2 + 96];
    portal_json_t w;
    portal_json_start(&w, json, sizeof json);
    entry(&w, strrchr(path, '/') + 1, info->fattrib & AM_DIR, (uint32_t)info->fsize,
          fat_seconds(info->fdate, info->ftime));
    return http_json(req, "200 OK", json, portal_json_end(&w));
}

/* --- Listing --- */

/* An entry as the listing keeps it in the work buffer, its name after it. */
typedef struct {
    uint32_t size, time;
    uint8_t dir, length;
} listed_t;

static const char *listed_name(const listed_t *e)
{
    return (const char *)(e + 1);
}

static int fold(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* Folders first, then by name with letter case ignored, as the contract says. Letters outside
 * ASCII are compared as they are. */
static int order(const void *a, const void *b)
{
    const listed_t *x = *(const listed_t *const *)a, *y = *(const listed_t *const *)b;
    if (x->dir != y->dir)
        return y->dir - x->dir;
    const unsigned char *p = (const unsigned char *)listed_name(x),
                        *q = (const unsigned char *)listed_name(y);
    for (; *p && fold(*p) == fold(*q); p++, q++)
        ;
    int d = fold(*p) - fold(*q);
    return d ? d : strcmp(listed_name(x), listed_name(y));
}

esp_err_t web_files(httpd_req_t *req, const char *q, size_t qs)
{
    char path[PATH_SIZE];
    esp_err_t answered;
    if (!path_of(req, q, qs, "path", path, &answered) || !enter(req, &answered, path, NULL))
        return answered;
    block_t *b = portal_block;
    FILINFO info;
    FRESULT r = look(path, &info);
    if (r == FR_OK && !(info.fattrib & AM_DIR)) {
        leave();
        return http_error(req, "400 Bad Request", "path");
    }
    if (r == FR_OK)
        r = f_opendir(&b->dir, path);
    if (r != FR_OK) {
        leave();
        return failed(req, r);
    }
    /* Entries from the front of the work buffer, pointers to them from its back. A folder with
     * more than fits is listed as far as it fits. */
    uint8_t *front = b->work, *back = b->work + WORK_SIZE;
    int count = 0;
    bool cut = false;
    while ((r = f_readdir(&b->dir, &info)) == FR_OK && info.fname[0]) {
        /* The server answers one request at a time, so no upload runs now: such a file was left by
         * a power cut during an upload, or by a rename that failed after the old file was gone, when
         * it is the only copy. So it is hidden, as the contract's mock hides it, but never deleted. */
        if (!path[1] && hidden_root(&info))
            continue;
        if (temporary(info.fname)) {
            ESP_LOGW(TAG, "%s/%s was left by an upload, %u bytes", path[1] ? path : "", info.fname,
                     (unsigned)info.fsize);
            continue;
        }
        size_t length = strlen(info.fname), need = (sizeof(listed_t) + length + 1 + 3) & ~3u;
        if (front + need > back - sizeof(listed_t *)) {
            cut = true;
            continue;
        }
        listed_t *e = (listed_t *)front;
        *e = (listed_t){(uint32_t)info.fsize, fat_seconds(info.fdate, info.ftime),
                        (uint8_t)(info.fattrib & AM_DIR ? 1 : 0), (uint8_t)length};
        memcpy((char *)(e + 1), info.fname, length + 1);
        front += need;
        back -= sizeof(listed_t *);
        memcpy(back, &e, sizeof e);
        count++;
    }
    f_closedir(&b->dir);
    DWORD clusters = 0;
    FATFS *fs;
    uint64_t free = 0, total = 0;
    if (f_getfree("", &clusters, &fs) == FR_OK) {
        free = (uint64_t)clusters * fs->csize * 512;
        total = (uint64_t)(fs->n_fatent - 2) * fs->csize * 512;
    }
    leave();
    if (cut)
        ESP_LOGW(TAG, "%s has more entries than one listing holds", path);
    listed_t **sorted = (listed_t **)back;
    qsort(sorted, (size_t)count, sizeof *sorted, order);

    /* Sent in pieces, each a small document of the writer, with the punctuation between them. */
    char piece[PATH_SIZE * 2 + 128];
    portal_json_t w;
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    http_headers(req);
    memcpy(piece, "{\"path\":", 8);
    portal_json_start(&w, piece + 8, sizeof piece - 8);
    portal_json_string(&w, path);
    size_t n = 8 + portal_json_end(&w);
    n += (size_t)snprintf(piece + n, sizeof piece - n, ",\"entries\":[");
    esp_err_t sent = httpd_resp_send_chunk(req, piece, (ssize_t)n);
    for (int i = 0; i < count && sent == ESP_OK; i++) {
        const listed_t *e = sorted[i];
        piece[0] = ',';
        portal_json_start(&w, piece + 1, sizeof piece - 1);
        entry(&w, listed_name(e), e->dir, e->size, e->time);
        n = portal_json_end(&w);
        sent = i ? httpd_resp_send_chunk(req, piece, (ssize_t)(n + 1))
                 : httpd_resp_send_chunk(req, piece + 1, (ssize_t)n);
    }
    if (sent == ESP_OK) {
        n = (size_t)snprintf(piece, sizeof piece, "],\"free\":%llu,\"total\":%llu}",
                             (unsigned long long)free, (unsigned long long)total);
        sent = httpd_resp_send_chunk(req, piece, (ssize_t)n);
    }
    if (sent == ESP_OK)
        sent = httpd_resp_send_chunk(req, NULL, 0);
    return sent;
}

/* --- Reading a file --- */

static const char *type_of(const char *path)
{
    static const char *const types[][2] = {
        {"txt", "text/plain; charset=utf-8"},
        {"json", "application/json"},
        {"bmp", "image/bmp"},
        {"png", "image/png"},
        {"jpg", "image/jpeg"},
        {"jpeg", "image/jpeg"},
        {"mp3", "audio/mpeg"},
        {"wav", "audio/wav"},
    };
    const char *dot = strrchr(path, '.');
    if (dot && !strchr(dot, '/'))
        for (size_t i = 0; i < sizeof types / sizeof *types; i++)
            if (!strcasecmp(dot + 1, types[i][0]))
                return types[i][1];
    return "application/octet-stream";
}

/* attachment; filename*=UTF-8''... with the name percent-encoded, as RFC 6266 has it. */
static const char *disposition(const char *name, char *out, size_t size)
{
    static const char HEX[] = "0123456789ABCDEF";
    size_t n = (size_t)snprintf(out, size, "attachment; filename*=UTF-8''");
    for (const unsigned char *p = (const unsigned char *)name; *p && n + 4 < size; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
            strchr("-._~", *p)) {
            out[n++] = (char)*p;
        } else {
            out[n++] = '%';
            out[n++] = HEX[*p >> 4];
            out[n++] = HEX[*p & 15];
        }
    }
    out[n] = 0;
    return out;
}

esp_err_t web_get(httpd_req_t *req, const char *q, size_t qs)
{
    char path[PATH_SIZE], download[8];
    esp_err_t answered;
    if (!path_of(req, q, qs, "path", path, &answered))
        return answered;
    size_t n;
    portal_query_t d = portal_query(q, qs, "download", download, sizeof download, &n);
    if (d == PORTAL_QUERY_BAD)
        return http_error(req, "400 Bad Request", "bad_request");
    if (!path[1])
        return http_error(req, "400 Bad Request", "path");
    if (!enter(req, &answered, path, NULL))
        return answered;
    block_t *b = portal_block;
    FILINFO info;
    FRESULT r = look(path, &info);
    if (r == FR_OK && (info.fattrib & AM_DIR)) {
        leave();
        return http_error(req, "400 Bad Request", "path");
    }
    if (r == FR_OK)
        r = f_open(&b->file, path, FA_READ);
    leave();
    if (r != FR_OK)
        return failed(req, r);
    httpd_resp_set_type(req, type_of(path));
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (d == PORTAL_QUERY_OK && !strcmp(download, "1"))
        httpd_resp_set_hdr(req, "Content-Disposition",
                           disposition(strrchr(path, '/') + 1, b->header, sizeof b->header));
    http_headers(req);
    /* In pieces, with the card let go of while each goes out. */
    esp_err_t sent = ESP_OK;
    for (;;) {
        UINT got = 0;
        if (!portal_port.card_enter()) {
            r = FR_NOT_READY;
            break;
        }
        r = f_read(&b->file, b->work, PIECE, &got);
        leave();
        if (r != FR_OK || !got)
            break;
        if ((sent = httpd_resp_send_chunk(req, (const char *)b->work, (ssize_t)got)) != ESP_OK)
            break;
    }
    if (portal_port.card_enter()) {
        f_close(&b->file);
        leave();
    }
    if (r != FR_OK)
        return ESP_FAIL; /* Cut off: the browser sees a broken transfer, not a short file. */
    return sent == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : sent;
}

/* --- Writing a file --- */

static bool digits(const char *s, uint64_t *out)
{
    uint64_t v = 0;
    if (!*s)
        return false;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || v > UINT32_MAX)
            return false;
        v = v * 10 + (uint64_t)(*s - '0');
    }
    *out = v;
    return true;
}

static esp_err_t changed(httpd_req_t *req, uint32_t time)
{
    char json[48];
    int n = snprintf(json, sizeof json, "{\"error\":\"changed\",\"time\":%lu}",
                     (unsigned long)time);
    return http_json(req, "409 Conflict", json, (size_t)n);
}

/* The checks before a body is read, with the card held. True when the upload may go on; else the
 * answer is in `answered`. */
static bool prepare(httpd_req_t *req, const char *path, bool since_given, uint64_t since,
                    bool *exists, esp_err_t *answered)
{
    block_t *b = portal_block;
    char folder[PATH_SIZE];
    FILINFO info;
    parent(path, folder);
    FRESULT r = look(folder, &info);
    if (r == FR_OK && !(info.fattrib & AM_DIR))
        r = FR_NO_PATH;
    if (r == FR_OK)
        r = f_stat(path, &info);
    *exists = r == FR_OK;
    if (r == FR_NO_FILE)
        r = FR_OK;
    if (r == FR_OK && *exists && (info.fattrib & AM_DIR))
        r = FR_EXIST;
    if (r != FR_OK) {
        *answered = failed(req, r);
        return false;
    }
    uint32_t time = *exists ? fat_seconds(info.fdate, info.ftime) : 0;
    if (*exists && since_given && time > since) {
        *answered = changed(req, time);
        return false;
    }
    DWORD clusters;
    FATFS *fs;
    if ((r = f_getfree("", &clusters, &fs)) != FR_OK) {
        *answered = failed(req, r);
        return false;
    }
    if ((uint64_t)req->content_len > (uint64_t)clusters * fs->csize * 512) {
        *answered = http_error(req, "413 Payload Too Large", "full");
        return false;
    }
    /* Open in an app, it is not replaced under it. */
    if (*exists) {
        if ((r = f_open(&b->file, path, FA_WRITE | FA_OPEN_EXISTING)) != FR_OK) {
            *answered = failed(req, r);
            return false;
        }
        f_close(&b->file);
    }
    return true;
}

esp_err_t web_put(httpd_req_t *req, const char *q, size_t qs)
{
    char path[PATH_SIZE], since_text[16];
    esp_err_t answered;
    if (!path_of(req, q, qs, "path", path, &answered))
        return answered;
    if (!path[1])
        return http_error(req, "400 Bad Request", "path");
    if (portal_path_owned(path, strlen(path)))
        return http_error(req, "403 Forbidden", "path");
    if (temporary_path(path))
        return http_error(req, "400 Bad Request", "path");
    if (!httpd_req_get_hdr_value_len(req, "Content-Length"))
        return http_error(req, "400 Bad Request", "bad_request");
    size_t n;
    uint64_t since = 0;
    portal_query_t s = portal_query(q, qs, "since", since_text, sizeof since_text, &n);
    if (s == PORTAL_QUERY_BAD || (s == PORTAL_QUERY_OK && !digits(since_text, &since)))
        return http_error(req, "400 Bad Request", "bad_request");
    if (!enter(req, &answered, path, NULL))
        return answered;
    block_t *b = portal_block;
    bool exists;
    bool go = prepare(req, path, s == PORTAL_QUERY_OK, since, &exists, &answered);
    char part[PATH_SIZE + TEMPORARY];
    FRESULT r = FR_OK;
    if (go) {
        uint8_t id[6];
        esp_fill_random(id, sizeof id);
        char folder[PATH_SIZE];
        parent(path, folder);
        snprintf(part, sizeof part, "%s/.portal-%02x%02x%02x%02x%02x%02x.part",
                 folder[1] ? folder : "", id[0], id[1], id[2], id[3], id[4], id[5]);
        r = f_open(&b->file, part, FA_WRITE | FA_CREATE_NEW);
    }
    leave();
    if (!go)
        return answered;
    if (r != FR_OK)
        return failed(req, r);

    /* The body, piece by piece: never a whole file in memory. */
    size_t left = req->content_len;
    int timeouts = 0;
    while (left && r == FR_OK) {
        int got = http_recv(req, (char *)b->work, left < PIECE ? left : PIECE);
        /* The session was checked before the body, so a weak network may stall a paired client for
         * a moment: three waits of 3 s before the upload is given up. */
        if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3)
            continue;
        if (got <= 0)
            break;
        timeouts = 0;
        UINT wrote = 0;
        if (!portal_port.card_enter()) {
            r = FR_NOT_READY;
            break;
        }
        r = f_write(&b->file, b->work, (UINT)got, &wrote);
        leave();
        if (r == FR_OK && wrote < (UINT)got)
            r = FR_DENIED; /* The card is full after all. */
        left -= (size_t)got;
    }
    if (!portal_port.card_enter())
        return http_error(req, "503 Service Unavailable", "card");
    FRESULT closing = f_close(&b->file);
    /* A native app may have renamed a directory while the body arrived. */
    FRESULT root = public_root(path);
    if (root != FR_OK) {
        leave();
        return failed(req, root);
    }
    bool unlinked = false;
    if (r == FR_OK && !left && closing == FR_OK) {
        /* FAT cannot rename over a file, so the old one goes just before. */
        if (exists && (r = f_unlink(path)) == FR_OK)
            unlinked = true;
        if (r == FR_OK)
            r = f_rename(part, path);
    }
    FILINFO info;
    bool done = r == FR_OK && !left && closing == FR_OK && f_stat(path, &info) == FR_OK;
    /* With the old file gone, the temporary one is the only copy: it stays. */
    bool kept = !done && unlinked && f_stat(path, &info) != FR_OK;
    if (!done && !kept)
        f_unlink(part);
    leave();
    if (kept) {
        ESP_LOGE(TAG, "%s could not take the place of %s, which is gone: kept as it is", part, path);
        return http_error(req, "500 Internal Server Error", "internal");
    }
    if (done) {
        ESP_LOGI(TAG, "wrote %s, %u bytes", path, (unsigned)req->content_len);
        portal_port.card_changed(path);
        return answer_entry(req, path, &info);
    }
    if (left && r == FR_OK)
        return ESP_FAIL; /* The transfer was cut: the old file stays. */
    if (r == FR_DENIED)
        return http_error(req, "413 Payload Too Large", "full");
    return failed(req, r != FR_OK ? r : closing);
}

/* --- Removing, making and moving --- */

esp_err_t web_delete(httpd_req_t *req, const char *q, size_t qs)
{
    char path[PATH_SIZE];
    esp_err_t answered;
    if (!path_of(req, q, qs, "path", path, &answered))
        return answered;
    if (portal_path_owned(path, strlen(path)))
        return http_error(req, "403 Forbidden", "path");
    if (!enter(req, &answered, path, NULL))
        return answered;
    FILINFO info;
    FRESULT r = f_stat(path, &info);
    if (r == FR_OK)
        r = f_unlink(path);
    leave();
    if (r == FR_DENIED && (info.fattrib & AM_DIR))
        return http_error(req, "409 Conflict", "not_empty");
    if (r != FR_OK)
        return failed(req, r);
    ESP_LOGI(TAG, "deleted %s", path);
    portal_port.card_changed(path);
    return http_json(req, "200 OK", "{}", 2);
}

esp_err_t web_folder(httpd_req_t *req, const char *q, size_t qs)
{
    char path[PATH_SIZE];
    esp_err_t answered;
    if (!path_of(req, q, qs, "path", path, &answered))
        return answered;
    if (!path[1])
        return http_error(req, "400 Bad Request", "path");
    if (portal_path_owned(path, strlen(path)))
        return http_error(req, "403 Forbidden", "path");
    if (temporary_path(path))
        return http_error(req, "400 Bad Request", "path");
    if (!enter(req, &answered, path, NULL))
        return answered;
    FILINFO info;
    FRESULT r = f_stat(path, &info) == FR_OK ? FR_EXIST : f_mkdir(path);
    if (r == FR_OK)
        r = f_stat(path, &info);
    leave();
    return r == FR_OK ? answer_entry(req, path, &info) : failed(req, r);
}

/* Whether `to` lies inside the folder `from`, with letter case ignored as the card does. */
static bool inside(const char *from, const char *to)
{
    size_t n = strlen(from);
    return strlen(to) > n && to[n] == '/' && !strncasecmp(from, to, n);
}

esp_err_t web_move(httpd_req_t *req, const char *q, size_t qs)
{
    char from[PATH_SIZE], to[PATH_SIZE];
    esp_err_t answered;
    if (!path_of(req, q, qs, "from", from, &answered) ||
        !path_of(req, q, qs, "to", to, &answered))
        return answered;
    if (!from[1] || !to[1])
        return http_error(req, "400 Bad Request", "path");
    if (portal_path_owned(from, strlen(from)) || portal_path_owned(to, strlen(to)))
        return http_error(req, "403 Forbidden", "path");
    if (temporary_path(to))
        return http_error(req, "400 Bad Request", "path");
    if (!enter(req, &answered, from, to))
        return answered;
    FILINFO info;
    FRESULT r = f_stat(from, &info);
    bool into = r == FR_OK && inside(from, to);
    /* A change of letter case only is a rename, though the card calls the name taken. */
    if (r == FR_OK && !into && strcasecmp(from, to) && f_stat(to, &info) == FR_OK)
        r = FR_EXIST;
    if (r == FR_OK && !into)
        r = f_rename(from, to);
    if (r == FR_OK && !into)
        r = f_stat(to, &info);
    leave();
    if (into)
        return http_error(req, "400 Bad Request", "path");
    if (r != FR_OK)
        return failed(req, r);
    ESP_LOGI(TAG, "moved %s to %s", from, to);
    portal_port.card_changed(from);
    portal_port.card_changed(to);
    return answer_entry(req, to, &info);
}

/* --- The windows apps bring --- */

/* Sends `length` bytes of the open extension file from `offset`, in pieces, with the card let go
 * of while each goes out. */
static esp_err_t send_piece_by_piece(httpd_req_t *req, uint32_t offset, uint32_t length)
{
    block_t *b = portal_block;
    esp_err_t sent = ESP_OK;
    FRESULT r = FR_OK;
    if (!portal_port.card_enter())
        r = FR_NOT_READY;
    else {
        r = f_lseek(&b->file, offset);
        leave();
    }
    while (r == FR_OK && length && sent == ESP_OK) {
        UINT got = 0, want = length < PIECE ? length : PIECE;
        if (!portal_port.card_enter()) {
            r = FR_NOT_READY;
            break;
        }
        r = f_read(&b->file, b->work, want, &got);
        leave();
        if (r == FR_OK && got != want)
            r = FR_INT_ERR; /* The file got shorter since its table was read. */
        if (r == FR_OK) {
            sent = httpd_resp_send_chunk(req, (const char *)b->work, (ssize_t)got);
            length -= got;
        }
    }
    if (r != FR_OK)
        return ESP_FAIL; /* Cut off: the browser sees a broken transfer, not a short file. */
    return sent == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : sent;
}

/* Whether an app with this id is installed, asked of the system with no card lock held. */
static portal_result_t installed(const char *id)
{
    portal_store_request_t r = {.command = WEB_STORE_IDS};
#ifdef SUMIOS_USB_PORTAL
    r.usb = portal_over_usb();
#endif
    return portal_extension_installed(portal_port.shop, &r, id);
}

static void extension_headers(httpd_req_t *req, const char *name)
{
    httpd_resp_set_type(req, portal_extension_type(name));
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    http_sandboxed(req);
}

esp_err_t web_extension(httpd_req_t *req, const char *path, size_t size)
{
    char id[PORTAL_EXTENSION_ID], name[PORTAL_EXTENSION_NAME];
    uint32_t offset = 0, length = 0;
    if (!portal_extension_path(path, size, id, name))
        return http_error(req, "404 Not Found", "missing");
    /* The firmware's own windows come first, so a file on the card never replaces one. */
    for (size_t i = 0; i < portal_extension_count; i++) {
        const portal_extension_t *e = &portal_extensions[i];
        if (strcmp(e->id, id))
            continue;
        const portal_extension_file_t *f = portal_extension_carried(e, name);
        if (!f)
            return http_error(req, "404 Not Found", "missing");
        extension_headers(req, name);
        return httpd_resp_send(req, req->method == HTTP_HEAD ? NULL : (const char *)f->data,
                               req->method == HTTP_HEAD ? 0 : (ssize_t)f->size);
    }
    /* A window on the card only for an installed app, and never under an id of the Portal's own. */
    char file[PORTAL_EXTENSION_CARD_PATH];
    if (!portal_extension_card_id(id, portal_extensions, portal_extension_count) ||
        !portal_extension_card_path(id, file))
        return http_error(req, "404 Not Found", "missing");
    portal_result_t known = installed(id);
    if (known == PS_CONFLICT)
        return http_error(req, "404 Not Found", "missing");
    if (known != PS_OK)
        return http_error(req, "503 Service Unavailable", "busy");
    block_t *b = portal_block;
    if (!portal_port.card_enter())
        return http_error(req, "503 Service Unavailable", "card");
    FRESULT r = public_root(file);
    if (r == FR_OK)
        r = f_open(&b->file, file, FA_READ);
    if (r != FR_OK) {
        leave();
        return r == FR_NO_FILE || r == FR_NO_PATH ? http_error(req, "404 Not Found", "missing")
                                                  : failed(req, r);
    }
    FSIZE_t whole = f_size(&b->file);
    UINT got = 0;
    if (whole <= PORTAL_EXTENSION_MAX)
        r = f_read(&b->file, b->work, whole < PORTAL_EXTENSION_TABLE ? (UINT)whole : PORTAL_EXTENSION_TABLE,
                   &got);
    bool found = r == FR_OK && whole <= PORTAL_EXTENSION_MAX &&
                 portal_extension_find(b->work, got, (uint32_t)whole, id, name, &offset, &length);
    if (!found)
        f_close(&b->file);
    leave();
    if (!found)
        return http_error(req, "404 Not Found", "missing");
    extension_headers(req, name);
    esp_err_t sent = req->method == HTTP_HEAD ? httpd_resp_send(req, NULL, 0)
                                              : send_piece_by_piece(req, offset, length);
    if (portal_port.card_enter()) {
        f_close(&b->file);
        leave();
    }
    return sent;
}

esp_err_t web_extensions(httpd_req_t *req)
{
    block_t *b = portal_block;
    char ids[PORTAL_EXTENSION_FILES][PORTAL_EXTENSION_ID];
    size_t count = 0, carried = 0;
    for (size_t i = 0; i < portal_extension_count && count < PORTAL_EXTENSION_FILES; i++)
        snprintf(ids[count++], PORTAL_EXTENSION_ID, "%s", portal_extensions[i].id);
    carried = count;
    /* Then those on the card by their names alone. The browser reads each one's portal.json, and
     * a file that is not an extension for its id answers nothing. No card, no more. */
    if (portal_port.card_enter()) {
        FILINFO info;
        if (public_root("/apps") == FR_OK && f_opendir(&b->dir, "/apps") == FR_OK) {
            while (count < PORTAL_EXTENSION_FILES && f_readdir(&b->dir, &info) == FR_OK &&
                   info.fname[0]) {
                char id[PORTAL_EXTENSION_ID];
                bool known = false;
                if ((info.fattrib & AM_DIR) || !portal_extension_card_name(info.fname, id) ||
                    !portal_extension_card_id(id, portal_extensions, portal_extension_count))
                    continue;
                for (size_t i = 0; i < count; i++)
                    known |= !strcmp(ids[i], id);
                if (!known)
                    memcpy(ids[count++], id, sizeof id);
            }
            f_closedir(&b->dir);
        }
        leave();
    }
    /* Only those of installed apps, asked once the card is let go. */
    size_t kept = carried;
    for (size_t i = carried; i < count; i++)
        if (installed(ids[i]) == PS_OK)
            memmove(ids[kept++], ids[i], PORTAL_EXTENSION_ID);
    count = kept;
    portal_json_t w;
    portal_json_start(&w, b->work, WORK_SIZE);
    portal_json_object(&w);
    portal_json_key(&w, "extensions");
    portal_json_array(&w);
    for (size_t i = 0; i < count; i++)
        portal_json_string(&w, ids[i]);
    portal_json_close(&w);
    /* Nothing here checks a card file against the official list, so each of those is foreign. */
    portal_json_key(&w, "folders");
    portal_json_object(&w);
    for (size_t i = 0; i < count; i++) {
        const char *folder = portal_extension_folder(
            ids[i], i < carried ? PORTAL_EXTENSION_BUILTIN : PORTAL_EXTENSION_FOREIGN);
        if (folder) {
            portal_json_key(&w, ids[i]);
            portal_json_string(&w, folder);
        }
    }
    portal_json_close(&w);
    portal_json_close(&w);
    size_t n = portal_json_end(&w);
    return n ? http_json(req, "200 OK", (const char *)b->work, n)
             : http_error(req, "500 Internal Server Error", "internal");
}
