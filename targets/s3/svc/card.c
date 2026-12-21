/* The card side of the release FTP service (file_start, file_piece and
 * file_end from components/system/src/direct/card.c) on the native FAT in
 * card/, with the release rules:
 *
 * - A get refuses a name that is already in /ftp. Its bytes go into an
 *   unnamed chain (s3_temp_open), so nothing is visible until the whole
 *   file has arrived and the server confirmed it. Only then the chain is
 *   published as /ftp/<name>, and a name that appeared meanwhile is
 *   refused. Any failure frees the chain. The release writes into
 *   /accounts/ftp.part instead, which the native file calls keep hidden.
 * - A put sends only /ftp/<name> with exactly that name, not a short alias
 *   or another case, and exactly the size the app named.
 * - Dates come from directory.c, which stamps entries through os_time.
 *
 * One transfer at a time, as the release's job layer allows. The open file
 * is one of the four handles the app shares: a full set fails the start,
 * and releasing the app's files (its exit, a USB transfer) ends a running
 * transfer with an error and publishes nothing. Every call is synchronous
 * and never parks the fiber. */
#include "direct.h"
#include "../card/files.h"

struct transfer {
    os_file_t *file;
    char dest[sizeof "/ftp/" + 128]; /* ftp.c's safe_path allows names of 128 bytes */
    bool upload, busy;
};

static transfer_t one;

/* The folder named exactly ftp, created for a get or a put as the release does. */
static bool folder(bool create)
{
    os_entry_t e;
    if (os_look("/ftp", &e))
        return e.folder && !strcasecmp(e.name, "ftp");
    return create && os_error() == OS_NOT_FOUND && os_make_folder("/ftp");
}

transfer_t *file_start(const char *name, bool upload, uint32_t size)
{
    size_t n = name ? strlen(name) : 0;
    if (one.busy || !n || n > 128)
        return NULL;
    memcpy(one.dest, "/ftp/", 5);
    memcpy(one.dest + 5, name, n + 1);
    one.upload = upload;
    one.file = NULL;
    os_entry_t e;
    if (!folder(true))
        return NULL;
    if (upload) {
        if (os_look(one.dest, &e) && !e.folder && !strcmp(e.name, name) && e.size == size)
            one.file = os_open(one.dest, OS_READ);
    } else if (!os_look(one.dest, &e) && os_error() == OS_NOT_FOUND) {
        one.file = s3_temp_open();
    }
    if (!one.file)
        return NULL;
    one.busy = true;
    return &one;
}

bool file_piece(transfer_t *t, void *bytes, size_t n)
{
    if (!t || !t->busy || !bytes)
        return false;
    return t->upload ? os_read(t->file, bytes, n) == n : os_write(t->file, bytes, n);
}

bool file_end(transfer_t *t, bool commit)
{
    if (!t || !t->busy)
        return false;
    bool ok;
    if (t->upload)
        ok = os_close(t->file) && commit;
    else if (commit && folder(false))
        ok = s3_temp_finish(t->file, t->dest);
    else {
        s3_temp_finish(t->file, NULL); /* frees the chain */
        ok = false;
    }
    t->file = NULL;
    t->busy = false;
    return ok;
}
