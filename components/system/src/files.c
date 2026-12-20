/* Files on the microSD card, through the FAT code of the SDK.
 *
 * Everything lives in one block that is taken when an app or the player first uses the card and
 * given back when the card goes or both are done with it. Without a card the block is not kept. A
 * card that stops answering is let go at once: its files then fail with OS_NO_CARD, and the next
 * call that names a path looks for a card again. The app and the player run on different cores, so
 * every call holds one lock. */
#include "files.h"

#include <strings.h>
#include <sys/lock.h>

#include "sumios/files.h"

#include "board/card.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fat.h"
#include "ff.h"
#include "portal/fat_private.h"
#include "system/services.h"
#include "vpn/vpn.h"

/* Looking for a missing card takes 25 ms, so not at every call. */
#define RETRY_US (500 * 1000LL)

struct os_file {
    FIL fil;
};

struct os_folder {
    FF_DIR dir;
    bool root;
};

static struct volume {
    FATFS fs;
    sdmmc_card_t card;
    bool started, playing, storing, transferring;
    uint8_t used, folders; /* Bits of `places`. */
    union {
        struct os_file file;
        struct os_folder folder;
    } places[FILES_OPEN];
    FIL play;
} *volume;

static int64_t retry_at;
static uint32_t mount_id;
static bool mount_failed;
/* The web portal is on: the card stays mounted between its requests. */
static bool portal_holds;
static os_error_t portal_kept; /* The app's error, kept through a call of the portal. */
static os_error_t error;
static _lock_t lock;

os_error_t os_error(void)
{
    return error;
}

static bool fail(os_error_t e)
{
    error = e;
    return false;
}

static void tidy(void)
{
    if (volume && !volume->started && !volume->used && !volume->playing && !volume->storing && !volume->transferring &&
        !portal_holds) {
        heap_caps_free(volume);
        volume = NULL;
    }
}

static void let_go(void)
{
    if (volume->started) {
        f_mount(NULL, "", 0);
        ff_diskio_register(0, NULL);
        card_stop(&volume->card);
        volume->started = volume->storing = volume->transferring = false;
    }
    tidy();
}

static bool result(FRESULT r)
{
    switch (r) {
    case FR_OK:
        error = OS_OK;
        return true;
    case FR_DISK_ERR:
    case FR_NOT_READY:
        let_go();
        return fail(OS_NO_CARD);
    case FR_INVALID_OBJECT: /* Opened on a card that has gone since. */
        return fail(OS_NO_CARD);
    case FR_NO_FILE:
    case FR_NO_PATH:
        return fail(OS_NOT_FOUND);
    case FR_EXIST:
        return fail(OS_EXISTS);
    default:
        return fail(OS_FAILED);
    }
}

/* A card that answers, with its file system mounted. */
static bool ready(void)
{
    if (volume && volume->started) {
        if (sdmmc_get_status(&volume->card) == ESP_OK)
            return true;
        let_go();
    }
    int64_t now = esp_timer_get_time();
    if (now < retry_at)
        return fail(OS_NO_CARD);
    /* DMA can use the buffers in it. */
    if (!volume && !(volume = heap_caps_calloc(1, sizeof *volume, MALLOC_CAP_DMA)))
        return fail(OS_FAILED);
    error = OS_NO_CARD;
    mount_failed = false;
    if (card_start(&volume->card)) {
        volume->started = true;
        ff_diskio_register_sdmmc(0, &volume->card);
        FRESULT r = f_mount(&volume->fs, "", 1);
        if (r == FR_OK) {
            if (!++mount_id)
                mount_id++;
            /* What starts after the first frame, for the length of a trial. */
            ESP_LOGI("files", "card mounted at %lld ms", esp_timer_get_time() / 1000);
            return true;
        }
        mount_failed = true;
        /* exFAT, which the SDK leaves out, or no file system at all. */
        error = r == FR_NO_FILESYSTEM ? OS_FAILED : OS_NO_CARD;
    }
    retry_at = now + RETRY_US;
    let_go();
    return false;
}

/* The app is not stopped half way through a call, so it never holds the lock when it is. */
static void enter(void)
{
    app_hold();
    _lock_acquire(&lock);
}

static bool begin(const char *path)
{
    enter();
    return path_usable(path) ? ready() && result(public_root(path)) : fail(OS_FAILED);
}

static bool end(bool ok)
{
    _lock_release(&lock);
    app_release();
    return ok;
}

static int take(bool folder)
{
    int i = place_take(&volume->used);
    if (i < 0)
        fail(OS_FULL);
    else if (folder)
        volume->folders |= (uint8_t)(1u << i);
    return i;
}

static void give(int i)
{
    volume->used &= (uint8_t) ~(1u << i);
    volume->folders &= (uint8_t) ~(1u << i);
    tidy();
}

/* Where an open file or folder is kept, -1 for anything else the app may pass. */
static int place(const void *p, bool folder)
{
    uintptr_t at = (uintptr_t)p - (uintptr_t)(volume ? volume->places : 0);
    int i = (int)(at / sizeof *volume->places);
    if (!volume || at >= sizeof volume->places || at % sizeof *volume->places ||
        !(volume->used >> i & 1) || (volume->folders >> i & 1) != folder) {
        fail(OS_FAILED);
        return -1;
    }
    return i;
}

os_file_t *os_open(const char *path, os_mode_t mode)
{
    static const BYTE modes[] = {FA_READ, FA_WRITE | FA_CREATE_ALWAYS, FA_WRITE | FA_OPEN_APPEND};
    os_file_t *file = NULL;
    int i;
    if (begin(path) && (unsigned)mode < sizeof modes && (i = take(false)) >= 0) {
        file = &volume->places[i].file;
        if (!result(f_open(&file->fil, path, modes[mode]))) {
            give(i);
            file = NULL;
        }
    }
    end(true);
    return file;
}

size_t os_read(os_file_t *file, void *data, size_t size)
{
    UINT n = 0;
    enter();
    if (place(file, false) >= 0)
        result(f_read(&file->fil, data, size, &n));
    end(true);
    return n;
}

bool os_write(os_file_t *file, const void *data, size_t size)
{
    UINT n = 0;
    enter();
    bool ok = place(file, false) >= 0 && result(f_write(&file->fil, data, size, &n)) &&
              (n == size || fail(OS_FULL));
    return end(ok);
}

/* Zeros up to `size`, so that a seek past the end does not uncover what the card held before. */
static bool grow(FIL *f, FSIZE_t size)
{
    static const uint8_t zeros[512];
    for (UINT n, done; f_size(f) < size;) {
        n = size - f_size(f) < sizeof zeros ? (UINT)(size - f_size(f)) : sizeof zeros;
        if (!result(f_write(f, zeros, n, &done)))
            return false;
        if (done < n)
            return fail(OS_FULL);
    }
    return true;
}

bool os_seek(os_file_t *file, uint32_t position)
{
    enter();
    bool ok = place(file, false) >= 0;
    if (ok && position > f_size(&file->fil) && (file->fil.flag & FA_WRITE))
        ok = result(f_lseek(&file->fil, f_size(&file->fil))) && grow(&file->fil, position);
    else if (ok)
        ok = result(f_lseek(&file->fil, position));
    return end(ok);
}

bool os_close(os_file_t *file)
{
    enter();
    int i = place(file, false);
    bool ok = i >= 0 && result(f_close(&file->fil));
    if (i >= 0)
        give(i);
    return end(ok);
}

static void describe(const FILINFO *info, os_entry_t *entry)
{
    _Static_assert(sizeof info->fname <= sizeof entry->name, "a name may not fit");
    strcpy(entry->name, info->fname);
    entry->folder = info->fattrib & AM_DIR;
    entry->size = info->fsize;
    entry->changed = fat_seconds(info->fdate, info->ftime);
}

os_folder_t *files_folder_open(const char *path, os_error_t *why)
{
    os_folder_t *folder = NULL;
    int i;
    if (begin(path) && (i = take(true)) >= 0) {
        folder = &volume->places[i].folder;
        folder->root = !path[1];
        if (!result(f_opendir(&folder->dir, path))) {
            give(i);
            folder = NULL;
        }
    }
    *why = error;
    end(true);
    return folder;
}

os_folder_t *os_folder_open(const char *path)
{
    os_error_t why;
    return files_folder_open(path, &why);
}

int files_folder_next(os_folder_t *folder, os_entry_t *entry)
{
    FILINFO info;
    enter();
    bool read = place(folder, true) >= 0 && result(f_readdir(&folder->dir, &info));
    while (read && info.fname[0] && folder->root && hidden_root(&info))
        read = result(f_readdir(&folder->dir, &info));
    if (read && info.fname[0])
        describe(&info, entry);
    int got = !read ? -1 : info.fname[0] ? 1 : 0;
    end(true);
    return got;
}

bool os_folder_next(os_folder_t *folder, os_entry_t *entry)
{
    return files_folder_next(folder, entry) > 0;
}

void os_folder_close(os_folder_t *folder)
{
    enter();
    int i = place(folder, true);
    if (i >= 0) {
        f_closedir(&folder->dir);
        give(i);
    }
    end(true);
}

bool os_look(const char *path, os_entry_t *entry)
{
    FILINFO info;
    bool ok = begin(path) && result(f_stat(path, &info));
    if (ok)
        describe(&info, entry);
    return end(ok);
}

bool os_make_folder(const char *path)
{
    return end(begin(path) && (path[1] || fail(OS_EXISTS)) && result(f_mkdir(path)));
}

/* Whether `to` lies in the folder `from`, also when it is written in other letter case. The SDK
 * would move the folder into itself and cut it off from the card. */
static bool inside(const char *from, const char *to)
{
    size_t n = strlen(from);
    char parent[OS_PATH_MAX + 1];
    FF_DIR a, b;
    if (strlen(to) <= n || to[n] != '/' || f_opendir(&a, from) != FR_OK)
        return false;
    memcpy(parent, to, n);
    parent[n] = 0;
    bool same = f_opendir(&b, parent) == FR_OK;
    if (same) {
        same = a.obj.sclust == b.obj.sclust;
        f_closedir(&b);
    }
    f_closedir(&a);
    return same;
}

bool os_rename(const char *from, const char *to)
{
    bool ok = begin(from) && (path_usable(to) || fail(OS_FAILED)) &&
              result(public_root(to)) && (!inside(from, to) || fail(OS_FAILED)) && result(f_rename(from, to));
    return end(ok);
}

bool os_remove(const char *path)
{
    return end(begin(path) && result(f_unlink(path)));
}

bool os_space(uint32_t *free_kb, uint32_t *total_kb)
{
    FATFS *fs;
    DWORD clusters;
    bool ok = begin("/") && result(f_getfree("", &clusters, &fs));
    if (ok) {
        /* Sectors of 512 bytes, so a cluster has csize / 2 KB. */
        *free_kb = (uint32_t)((uint64_t)clusters * fs->csize / 2);
        *total_kb = (uint32_t)((uint64_t)(fs->n_fatent - 2) * fs->csize / 2);
    }
    return end(ok);
}

void files_rest(void)
{
    _lock_acquire(&lock);
    if (volume && !volume->used && !volume->playing && !volume->storing && !volume->transferring && !portal_holds)
        let_go();
    _lock_release(&lock);
}

void files_end(void)
{
    _lock_acquire(&lock);
    if (!volume) {
        _lock_release(&lock);
        return;
    }
    for (int i = 0; i < FILES_OPEN; i++) {
        if (!(volume->used >> i & 1))
            continue;
        if (volume->folders >> i & 1)
            f_closedir(&volume->places[i].folder.dir);
        else
            f_close(&volume->places[i].file.fil);
    }
    volume->used = volume->folders = 0;
    retry_at = 0;
    if (volume->playing || volume->storing || volume->transferring || portal_holds)
        tidy();
    else
        let_go();
    _lock_release(&lock);
}

bool files_chat(char *out, size_t capacity)
{
    enter();
    os_error_t was = error;
    FIL file;
    FILINFO info;
    UINT n = 0;
    bool ok = ready() && f_stat("/chat.txt", &info) == FR_OK &&
              !strcasecmp(info.fname, "chat.txt") &&
              (!info.altname[0] || !strcasecmp(info.altname, "chat.txt")) &&
              info.fsize && info.fsize < capacity &&
              f_open(&file, "/chat.txt", FA_READ) == FR_OK;
    if (ok) {
        FRESULT r = f_read(&file, out, info.fsize, &n);
        ok = f_close(&file) == FR_OK && r == FR_OK && n == info.fsize && !memchr(out, 0, n);
        out[n] = 0;
        /* A partial sector may be cached in the FIL on the app stack. */
        volatile unsigned char *p = (volatile unsigned char *)&file;
        for (size_t i = 0; i < sizeof file; ++i)
            p[i] = 0;
    }
    error = was;
    return end(ok);
}

/* The player's file. Its calls leave os_error to the app. */

static bool play_end(os_error_t was, bool ok)
{
    error = was;
    _lock_release(&lock);
    return ok;
}

bool files_play_open(const char *path, uint32_t *size)
{
    _lock_acquire(&lock);
    os_error_t was = error;
    bool ok = path_usable(path) && ready() && public_root(path) == FR_OK;
    if (ok) {
        volume->playing = true;
        ok = f_open(&volume->play, path, FA_READ) == FR_OK;
        volume->playing = ok;
        *size = ok ? (uint32_t)f_size(&volume->play) : 0;
        tidy();
    }
    return play_end(was, ok);
}

int files_play_read(void *to, size_t size)
{
    UINT n = 0;
    _lock_acquire(&lock);
    os_error_t was = error;
    bool ok = volume && volume->playing && result(f_read(&volume->play, to, size, &n));
    return play_end(was, ok) ? (int)n : -1;
}

bool files_play_seek(uint32_t at)
{
    _lock_acquire(&lock);
    os_error_t was = error;
    bool ok = volume && volume->playing && result(f_lseek(&volume->play, at));
    return play_end(was, ok);
}

void files_play_close(void)
{
    _lock_acquire(&lock);
    if (volume && volume->playing) {
        f_close(&volume->play);
        volume->playing = false;
        if (!volume->used && !volume->storing && !volume->transferring && !portal_holds)
            let_go();
    }
    _lock_release(&lock);
}

/* The portal's calls go to the FAT code itself, with files and folders of its own, so they leave
 * os_error to the app as the player's do. */

bool files_portal_enter(void)
{
    _lock_acquire(&lock);
    portal_kept = error;
    if (ready())
        return true;
    error = portal_kept;
    _lock_release(&lock);
    return false;
}

void files_portal_leave(void)
{
    error = portal_kept;
    _lock_release(&lock);
}

void files_portal_hold(bool on)
{
    _lock_acquire(&lock);
    portal_holds = on;
    if (!on && volume && !volume->used && !volume->playing && !volume->storing && !volume->transferring)
        let_go();
    _lock_release(&lock);
}

#ifdef SUMIOS_VPN

/* Called from the VPN worker, independently of the foreground app and its handles. */
int vpn_read_profile(vpn_mode_t mode, char *out, unsigned limit)
{
    const char *path = mode == VPN_WIREGUARD ? "/vpn/wg0.conf" : "/vpn/client.ovpn";
    _lock_acquire(&lock);
    os_error_t was = error;
    FIL file;
    FILINFO info;
    int count = 0;
    if (ready() && f_stat("/vpn", &info) == FR_OK && (info.fattrib & AM_DIR) &&
        !strcasecmp(info.fname, "vpn") && f_stat(path, &info) == FR_OK) {
        count = -1;
        if (!strcasecmp(info.fname, path + 5) && info.fsize && info.fsize <= limit &&
            f_open(&file, path, FA_READ) == FR_OK) {
            UINT n = 0;
            FRESULT r = f_read(&file, out, info.fsize, &n);
            if (f_close(&file) == FR_OK && r == FR_OK && n == info.fsize && !memchr(out, 0, n)) {
                out[n] = 0;
                count = (int)n;
            }
        }
        volatile unsigned char *p = (volatile unsigned char *)&file;
        for (size_t i = 0; i < sizeof file; ++i)
            p[i] = 0;
    }
    if (volume && !volume->playing && !volume->used && !volume->storing && !volume->transferring && !portal_holds)
        let_go();
    error = was;
    _lock_release(&lock);
    return count;
}
#endif

/* The Store shares the card lock but never an app handle. The lock is held for one
 * chunk at a time, then through read-back and publication. Leave os_error alone. */
os_error_t files_store_enter(uint32_t *mount, uint32_t *card)
{
    _lock_acquire(&lock);
    os_error_t was = error;
    bool ok = ready();
    os_error_t why = mount_failed ? OS_FAILED : error;
    error = was;
    if (!ok || (*mount && *mount != mount_id)) {
        _lock_release(&lock);
        return ok ? OS_FAILED : why;
    }
    *mount = mount_id;
    *card = (uint32_t)volume->card.cid.serial;
    return OS_OK;
}

void files_transferring(bool on)
{
    volume->transferring = on;
}

void files_store_leave(void)
{
    _lock_release(&lock);
}

static FRESULT apps_folder(void)
{
    FILINFO info;
    FRESULT r = f_stat("/apps", &info);
    if (r != FR_OK)
        return r;
    return (info.fattrib & AM_DIR) && !strcasecmp(info.fname, "apps") ? FR_OK : FR_INVALID_NAME;
}

bool files_store_folder(void)
{
    FRESULT r = apps_folder();
    return r == FR_OK || (r == FR_NO_FILE && f_mkdir("/apps") == FR_OK);
}

bool files_store_list(void (*visit)(void *, const char *), void *arg)
{
    FF_DIR dir;
    FILINFO info;
    FRESULT r = apps_folder();
    if (r == FR_NO_FILE)
        return true;
    if (r != FR_OK || f_opendir(&dir, "/apps") != FR_OK)
        return false;
    while ((r = f_readdir(&dir, &info)) == FR_OK && info.fname[0])
        visit(arg, info.fname);
    return f_closedir(&dir) == FR_OK && r == FR_OK;
}

void *files_store_open(const char *path, bool create, uint32_t *size)
{
    FIL *f = heap_caps_calloc(1, sizeof *f, MALLOC_CAP_DMA);
    if (f && !(create && volume->storing) &&
        f_open(f, path, create ? FA_WRITE | FA_CREATE_NEW : FA_READ) == FR_OK) {
        if (create)
            volume->storing = true;
        if (size)
            *size = (uint32_t)f_size(f);
        return f;
    }
    heap_caps_free(f);
    return NULL;
}

bool files_store_read(void *file, void *data, size_t size)
{
    UINT n;
    return f_read(file, data, size, &n) == FR_OK && n == size;
}

bool files_store_write(void *file, const void *data, size_t size)
{
    UINT n;
    return f_write(file, data, size, &n) == FR_OK && n == size;
}

bool files_store_close(void *file, bool mounted)
{
    bool ok = mounted && f_close(file) == FR_OK;
    heap_caps_free(file);
    return ok;
}

bool files_store_exists(const char *path)
{
    FILINFO info;
    return f_stat(path, &info) == FR_OK;
}

/* FF_FS_LOCK holds the temporary file against other writers. An ancestor
 * directory could have moved while a network read was in progress. Reopen
 * under the same lock and check the exact FAT entry before even unlinking. */
bool files_store_seal(void *file, const char *path)
{
    FIL *f = file;
    LBA_t sector = f->dir_sect;
    BYTE *entry = f->dir_ptr;
    DWORD cluster = f->obj.sclust;
    FILINFO info;
    volume->storing = false;
    bool ok = f_close(f) == FR_OK && apps_folder() == FR_OK && f_stat(path, &info) == FR_OK &&
              !strcmp(info.fname, strrchr(path, '/') + 1) && f_open(f, path, FA_READ) == FR_OK;
    if (ok) {
        ok = f->dir_sect == sector && f->dir_ptr == entry && f->obj.sclust == cluster;
        ok = f_close(f) == FR_OK && ok;
    }
    heap_caps_free(f);
    return ok;
}

bool files_store_move(const char *from, const char *to)
{
    return f_rename(from, to) == FR_OK; /* FatFs refuses an existing destination. */
}

bool files_store_remove(const char *path)
{
    return f_unlink(path) == FR_OK;
}
