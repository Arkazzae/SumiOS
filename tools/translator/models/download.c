#include "download.h"
#include <stdio.h>

#define STAGING MT_DIR "/download.tmp"
#define URL     "https://arkazzae.github.io/SumiOS/models/mt2/"

typedef struct {
    const char *name;
    unsigned bytes;
    const char *digest;
} asset_t;

#include "catalog.h"

/* Each choice takes the common vocabulary, one lexicon and one network. */
static const asset_t *asset(unsigned choice, unsigned file)
{
    return &assets[file == 0 ? 0 : file == 1 ? 1 + choice / 2 : 3 + choice];
}

static bool present(const asset_t *a)
{
    char path[64];
    snprintf(path, sizeof path, MT_DIR "/%s", a->name);
    os_entry_t entry;
    return os_look(path, &entry) && !entry.folder && entry.size == a->bytes;
}

unsigned dl_missing(unsigned choice)
{
    unsigned bytes = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const asset_t *a = asset(choice, i);
        if (!present(a))
            bytes += a->bytes;
    }
    return bytes;
}

const char *dl_name(const download_t *d)
{
    return asset(d->choice, d->file)->name;
}

unsigned dl_size(const download_t *d)
{
    return asset(d->choice, d->file)->bytes;
}

void dl_stop(download_t *d)
{
    if (d->request)
        os_cancel();
    d->request = false;
    if (d->handle) {
        os_close(d->handle);
        if (d->state == DL_FETCH)
            os_remove(STAGING);
        d->handle = NULL;
    }
    d->state = DL_IDLE;
}

static void fail(download_t *d, dl_state_t state)
{
    dl_stop(d);
    d->state = state;
}

static bool enough(unsigned bytes)
{
    uint32_t free_kb, total;
    return os_space(&free_kb, &total) && free_kb >= (bytes + 1023) / 1024 + 32;
}

static void fetch(download_t *d)
{
    if (!enough(dl_size(d))) {
        fail(d, DL_SPACE);
        return;
    }
    d->handle = os_open(STAGING, OS_WRITE);
    if (!d->handle) {
        fail(d, DL_CARD);
        return;
    }
    d->state = DL_FETCH;
    d->pos = 0;
    s3_sha256_begin(&d->sha);
}

static void check(download_t *d)
{
    d->pos = 0;
    if (!present(asset(d->choice, d->file))) {
        fetch(d);
        return;
    }
    char path[64];
    snprintf(path, sizeof path, MT_DIR "/%s", dl_name(d));
    d->handle = os_open(path, OS_READ);
    d->state = d->handle ? DL_CHECK : DL_CARD;
    s3_sha256_begin(&d->sha);
}

static bool directory(const char *path)
{
    os_entry_t entry;
    return os_look(path, &entry) ? entry.folder : os_make_folder(path);
}

void dl_start(download_t *d, unsigned choice)
{
    dl_stop(d);
    if (choice >= 4 || !directory("/translator") || !directory(MT_DIR)) {
        d->state = DL_CARD;
        return;
    }
    d->choice = choice;
    d->file = 0;
    unsigned missing = dl_missing(choice);
    if (missing && !enough(missing)) {
        d->state = DL_SPACE;
        return;
    }
    check(d);
}

static bool valid(download_t *d)
{
    const char *hex = "0123456789abcdef";
    const char *expected = asset(d->choice, d->file)->digest;
    uint8_t bytes[32];
    s3_sha256_end(&d->sha, bytes);
    for (unsigned i = 0; i < sizeof bytes; ++i)
        if (expected[2 * i] != hex[bytes[i] >> 4] || expected[2 * i + 1] != hex[bytes[i] & 15])
            return false;
    return true;
}

static void activate(download_t *d)
{
    /* OS_WRITE replaces an existing selection atomically on successful close. */
    os_file_t *f = os_open(mt_selection(d->choice / 2), OS_WRITE);
    if (!f) {
        fail(d, DL_CARD);
        return;
    }
    bool written = os_write(f, d->choice % 2 ? "MTI8" : "MTQ4", 4);
    d->state = os_close(f) && written ? DL_READY : DL_CARD;
}

static void complete(download_t *d)
{
    bool ok = os_close(d->handle);
    d->handle = NULL;
    if (!ok) {
        fail(d, DL_CARD);
        return;
    }
    if (!valid(d)) {
        if (d->state == DL_CHECK)
            fetch(d);
        else {
            os_remove(STAGING);
            fail(d, DL_INVALID);
        }
        return;
    }

    if (d->state == DL_FETCH) {
        /* Only replace a missing or damaged file in this version's directory. */
        char path[64];
        snprintf(path, sizeof path, MT_DIR "/%s", dl_name(d));
        os_entry_t entry;
        if ((os_look(path, &entry) && (entry.folder || !os_remove(path))) ||
            !os_rename(STAGING, path)) {
            os_remove(STAGING);
            fail(d, DL_CARD);
            return;
        }
    }
    if (d->file == 2)
        activate(d);
    else {
        ++d->file;
        check(d);
    }
}

static void network_error(download_t *d, int result)
{
    fail(d, result == OS_OFFLINE ? DL_OFFLINE : result == OS_DENIED ? DL_DENIED : DL_NETWORK);
}

void dl_step(download_t *d)
{
    if (!downloading(d))
        return;
    unsigned left = dl_size(d) - d->pos;
    if (d->state == DL_CHECK) {
        size_t n = left < sizeof d->buffer ? left : sizeof d->buffer;
        if (os_read(d->handle, d->buffer, n) != n) {
            fail(d, DL_CARD);
            return;
        }
        s3_sha256_add(&d->sha, d->buffer, n);
        d->pos += n;
        if (n == left)
            complete(d);
        return;
    }

    /* A separate bounded request per part keeps each within the SDK deadline. */
    if (!d->request) {
        unsigned bytes = left < MT_PART ? left : MT_PART;
        char url[128];
        snprintf(url, sizeof url, URL "%s.%03u", dl_name(d), d->pos / MT_PART);
        os_http_t request = {.method = "GET", .url = url, .limit = sizeof d->buffer};
        int r = os_http_stream(&request, bytes);
        if (r != OS_PENDING) {
            network_error(d, r);
            return;
        }
        d->part_end = d->pos + bytes;
        d->request = true;
        return;
    }

    os_http_meta_t meta = {0};
    int r = os_http_read(d->buffer, sizeof d->buffer, &meta);
    if (r == OS_PENDING)
        return;
    if (r < 0 || meta.status != 200) {
        network_error(d, r);
        return;
    }
    if (r == 0) {
        d->request = false;
        if (d->pos != d->part_end)
            fail(d, DL_INVALID);
        else if (!left)
            complete(d);
        return;
    }
    if ((unsigned)r > d->part_end - d->pos) {
        fail(d, DL_INVALID);
        return;
    }
    if (!os_write(d->handle, d->buffer, r)) {
        fail(d, DL_CARD);
        return;
    }
    s3_sha256_add(&d->sha, d->buffer, r);
    d->pos += r;
}
