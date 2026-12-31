/* Host integration test. Run in an empty scratch folder with a staged Pages tree. */
#include "download.h"
#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>

static const char *site;
static FILE *stream;
static unsigned requests, handles;
static uint32_t free_space = 1024 * 1024;
static enum { GOOD, OFFLINE, DENIED, NOT_FOUND, CUT, DAMAGED, LATE_ERROR } response;

bool os_space(uint32_t *kb, uint32_t *total)
{
    *kb = free_space;
    *total = 1024 * 1024;
    return true;
}

bool os_look(const char *path, os_entry_t *entry)
{
    struct stat s;
    if (stat(path + 1, &s))
        return false;
    entry->size = s.st_size;
    entry->folder = S_ISDIR(s.st_mode);
    return true;
}

bool os_make_folder(const char *path)
{
    return !mkdir(path + 1, 0755);
}

bool os_rename(const char *from, const char *to)
{
    os_entry_t entry;
    return !os_look(to, &entry) && !rename(from + 1, to + 1);
}

bool os_remove(const char *path)
{
    return !remove(path + 1);
}

os_file_t *os_open(const char *path, os_mode_t mode)
{
    assert(*path == '/' && (mode == OS_READ || mode == OS_WRITE));
    FILE *f = fopen(path + 1, mode == OS_READ ? "rb" : "wb");
    handles += f != NULL;
    return (os_file_t *)f;
}

size_t os_read(os_file_t *f, void *out, size_t n)
{
    return fread(out, 1, n, (FILE *)f);
}

bool os_write(os_file_t *f, const void *p, size_t n)
{
    return fwrite(p, 1, n, (FILE *)f) == n;
}

bool os_close(os_file_t *f)
{
    assert(handles);
    --handles;
    return !fclose((FILE *)f);
}

int os_http_stream(const os_http_t *req, size_t max)
{
    const char prefix[] = "https://arkazzae.github.io/SumiOS/";
    assert(!stream && req->limit <= OS_RESPONSE_MAX && !strcmp(req->method, "GET"));
    assert(!strncmp(req->url, prefix, sizeof prefix - 1));
    if (response == OFFLINE)
        return OS_OFFLINE;
    if (response == DENIED)
        return OS_DENIED;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", site, req->url + sizeof prefix - 1);
    struct stat s;
    assert(!stat(path, &s) && (size_t)s.st_size == max);
    stream = fopen(path, "rb");
    assert(stream);
    requests++;
    return OS_PENDING;
}

void os_cancel(void)
{
    if (stream)
        fclose(stream);
    stream = NULL;
}

int os_http_read(void *out, size_t room, os_http_meta_t *meta)
{
    assert(stream);
    meta->status = response == NOT_FOUND ? 404 : 200;
    if (response == LATE_ERROR && ftell(stream))
        return OS_FAILED_REQUEST;
    size_t n = response == CUT && ftell(stream) ? 0 : fread(out, 1, room, stream);
    if (!n)
        os_cancel();
    else if (response == DAMAGED)
        ((uint8_t *)out)[0] ^= 1;
    return (int)n;
}

static download_t d;

static void install(unsigned choice, dl_state_t expected)
{
    dl_start(&d, choice);
    unsigned calls = 0;
    while (downloading(&d)) {
        dl_step(&d);
        assert(++calls < 10000);
    }
    os_entry_t entry;
    assert(!stream && !handles && !os_look(MT_DIR "/download.tmp", &entry));
    assert(d.state == expected);
}

int main(int argc, char **argv)
{
    os_entry_t entry;
    if (argc != 2 || os_look("/translator", &entry)) {
        fprintf(stderr, "Run in an empty directory with the path to the staged site\n");
        return 2;
    }
    site = argv[1];
    free_space = 64;
    install(0, DL_SPACE);
    free_space = 1024 * 1024;
    response = OFFLINE;
    install(0, DL_OFFLINE);
    response = DENIED;
    install(0, DL_DENIED);
    response = NOT_FOUND;
    install(0, DL_NETWORK);
    response = CUT;
    install(0, DL_INVALID);
    response = LATE_ERROR;
    install(0, DL_NETWORK);
    response = DAMAGED;
    install(0, DL_INVALID);
    assert(mt_active(false) == MT_MANUAL);

    response = GOOD;
    install(0, DL_READY);
    assert(mt_active(false) == MT_Q4 && mt_active(true) == MT_MANUAL);
    assert(!dl_missing(0) && dl_missing(1) == 19885568 && dl_missing(2) == 29044736);
    dl_start(&d, 1);
    while (d.state == DL_CHECK)
        dl_step(&d);
    dl_step(&d);
    dl_step(&d);
    assert(d.request && d.pos > 0);
    dl_stop(&d);
    assert(!handles && !stream && mt_active(false) == MT_Q4);
    response = DAMAGED;
    install(1, DL_INVALID);
    assert(mt_active(false) == MT_Q4);
    response = GOOD;
    requests = 0;
    install(1, DL_READY);
    assert(requests == 38 && mt_active(false) == MT_INT8);
    install(3, DL_READY);
    install(2, DL_READY);
    assert(mt_active(false) == MT_INT8 && mt_active(true) == MT_Q4);
    requests = 0;
    response = OFFLINE;
    install(0, DL_READY);
    assert(!requests && mt_active(false) == MT_Q4);
    FILE *bad = fopen("translator/mt2/vocab.bin", "r+b");
    assert(bad && fputc(0, bad) == 0 && !fclose(bad));
    response = GOOD;
    install(0, DL_READY);
    assert(requests == 3 && !handles);
    puts("Model downloads, cancellation, corruption, repair and offline switching passed");
}
