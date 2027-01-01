/* The microSD card of the stage. It lives in memory, so every test starts with an empty one.
 *
 * As on a device, a file open for writing has content and space of its own. os_close puts them in
 * the place of the old ones, or drops them when a write has failed. What was open when the card was
 * taken out stays without a card, also when it comes back, and can only be closed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stage/internal.h"
#include "stage/stage.h"

enum { NODES = 4096, OPEN_MAX_ = 4 };

static struct node {
    char path[OS_PATH_MAX + 1]; /* Empty when the place is free. */
    bool folder;
    uint8_t *data;
    size_t size;
    uint32_t changed;
} nodes[NODES];

struct os_file {
    struct node *node;
    size_t at;
    bool writes, append, out; /* `out`: the card was taken out meanwhile. */
    os_error_t failed; /* Why the content of a writer can no longer become the file. */
    uint8_t *data;     /* What a writer has written. */
    size_t size;
    os_file_t *next;
};

struct os_folder {
    char path[OS_PATH_MAX + 1];
    int next;
    bool out;
    os_folder_t *next_open;
};

static os_file_t *files;
static os_folder_t *folders;

static bool card_in = true;
static uint64_t room = 1u << 30;
static int open_now;
static os_error_t error;

static bool result(os_error_t e)
{
    error = e;
    return e == OS_OK;
}

os_error_t os_error(void)
{
    return error;
}

static struct node *find(const char *path)
{
    for (int i = 0; i < NODES; i++)
        if (*path && !strcmp(nodes[i].path, path))
            return &nodes[i];
    return NULL;
}

/* Length of the path of the folder that `path` is in, without the last slash. */
static size_t parent(const char *path)
{
    return (size_t)(strrchr(path, '/') - path);
}

static bool in_folder(const struct node *n, const char *folder)
{
    size_t length = strlen(folder);
    length = length == 1 ? 0 : length;
    return *n->path && parent(n->path) == length && !strncmp(n->path, folder, length);
}

static bool folder_exists(const char *path, size_t length)
{
    char name[OS_PATH_MAX + 1] = "";
    if (length <= 1)
        return true;
    memcpy(name, path, length);
    const struct node *n = find(name);
    return n && n->folder;
}

static bool usable(const char *path)
{
    size_t length = strlen(path);
    stage_require(path[0] == '/' && length <= OS_PATH_MAX,
                  "a path starts with / and has at most OS_PATH_MAX bytes");
    stage_require(!strstr(path, "//") && !strstr(path, "/../"),
                  "a path has no empty parts and no ..");
    stage_require(length == 1 || path[length - 1] != '/', "a path does not end with /");
    return result(card_in ? OS_OK : OS_NO_CARD);
}

static struct node *add(const char *path, bool folder)
{
    stage_require(strpbrk(strrchr(path, '/') + 1, "\\:*?\"<>|") == NULL,
                  "the card cannot store this name");
    for (int i = 0; i < NODES; i++) {
        if (!*nodes[i].path) {
            strcpy(nodes[i].path, path);
            nodes[i].folder = folder;
            nodes[i].changed = stage_seconds();
            stage_changed();
            return &nodes[i];
        }
    }
    stage_require(false, "too many files for the stage");
    return NULL;
}

static void empty(struct node *n)
{
    room += n->size;
    free(n->data);
    n->data = NULL;
    n->size = 0;
    n->changed = stage_seconds();
    stage_changed();
}

/* Grows the content of a writer as needed. */
static bool put(os_file_t *f, const void *data, size_t size)
{
    size_t end = f->at + size, more = end > f->size ? end - f->size : 0;
    if (more > room)
        return result(OS_FULL);
    if (more) {
        f->data = realloc(f->data, end);
        stage_require(f->data, "no memory");
        memset(f->data + f->size, 0, more);
        f->size = end;
        room -= more;
    }
    if (size)
        memcpy(f->data + f->at, data, size);
    f->at = end;
    return result(OS_OK);
}

/* What a file holds from now on. The space of `size` bytes is already taken. */
static void swap_content(struct node *n, uint8_t *data, size_t size)
{
    empty(n);
    n->data = data;
    n->size = size;
}

static bool written_now(const struct node *n)
{
    for (const os_file_t *f = files; f; f = f->next)
        if (n && f->node == n && f->writes && !f->out)
            return true;
    return false;
}

void stage_card_in(bool in)
{
    card_in = in;
    for (os_file_t *f = files; f && !in; f = f->next) {
        f->out = true;
        f->failed = OS_NO_CARD;
    }
    for (os_folder_t *f = folders; f && !in; f = f->next_open)
        f->out = true;
}

void stage_card_space(uint32_t free_kb)
{
    room = (uint64_t)free_kb * 1024;
}

void stage_bytes(const char *path, const void *data, size_t size)
{
    char name[OS_PATH_MAX + 1] = "";
    usable(path);
    for (size_t i = 1; path[i]; i++) {
        if (path[i] != '/')
            continue;
        memcpy(name, path, i);
        if (!find(name))
            add(name, true);
    }
    struct node *n = find(path);
    n = n ? n : add(path, false);
    empty(n);
    os_file_t whole = {0};
    stage_require(put(&whole, data, size), "the card of the stage is full");
    swap_content(n, whole.data, whole.size);
}

void stage_file(const char *path, const char *text)
{
    stage_bytes(path, text, strlen(text));
}

const void *stage_file_bytes(const char *path, size_t *size)
{
    const struct node *n = find(path);
    if (!n || n->folder)
        return NULL;
    *size = n->size;
    return n->data ? n->data : (const void *)"";
}

const char *stage_file_text(const char *path)
{
    static char text[65536];
    size_t size;
    const void *data = stage_file_bytes(path, &size);
    if (!data)
        return NULL;
    stage_require(size < sizeof text, "the file is too long to compare as text");
    memcpy(text, data, size);
    text[size] = 0;
    return text;
}

static bool take_place(void)
{
    if (open_now == OPEN_MAX_)
        return result(OS_FULL);
    open_now++;
    return true;
}

static os_file_t *open_handle(struct node *n, os_mode_t mode)
{
    os_file_t *file = calloc(1, sizeof *file);
    stage_require(file, "no memory");
    file->node = n;
    file->writes = mode != OS_READ;
    file->append = mode == OS_APPEND;
    if (file->append && !put(file, n->data, n->size)) { /* A copy, as on a device. */
        free(file);
        open_now--;
        return NULL;
    }
    file->next = files;
    files = file;
    return file;
}

os_file_t *os_open(const char *path, os_mode_t mode)
{
    if (mode == OS_TEMP) {
        if (!result(!card_in ? OS_NO_CARD : path && !*path ? OS_OK : OS_FAILED) || !take_place())
            return NULL;
        return open_handle(NULL, mode);
    }
    if (!usable(path))
        return NULL;
    struct node *n = find(path);
    if (!n && (mode == OS_READ || !folder_exists(path, parent(path)))) {
        result(OS_NOT_FOUND);
        return NULL;
    }
    if (n && n->folder) {
        result(mode == OS_READ ? OS_NOT_FOUND : OS_FAILED);
        return NULL;
    }
    if (n && written_now(n)) {
        result(OS_FAILED);
        return NULL;
    }
    if (!take_place())
        return NULL;
    n = n ? n : add(path, false);
    return open_handle(n, mode);
}

size_t os_read(os_file_t *file, void *data, size_t size)
{
    size_t bytes = file->node ? file->node->size : file->size;
    size_t left = file->at < bytes ? bytes - file->at : 0;
    size_t n = size < left ? size : left;
    if (!result(file->out ? OS_NO_CARD : file->writes && file->node ? OS_FAILED : file->failed) || !n)
        return 0;
    memcpy(data, (file->node ? file->node->data : file->data) + file->at, n);
    file->at += n;
    return n;
}

bool os_write(os_file_t *file, const void *data, size_t size)
{
    if (!result(file->out ? OS_NO_CARD : file->writes ? file->failed : OS_FAILED))
        return false;
    if (!put(file, data, size))
        file->failed = error;
    return !file->failed;
}

bool os_seek(os_file_t *file, uint32_t position)
{
    if (file->out)
        return result(OS_NO_CARD);
    file->at = position;
    /* On the card, seeking beyond the temporary file writes zeros. */
    if (!file->node && position > file->size)
        return os_write(file, NULL, 0);
    return result(OS_OK);
}

bool os_close(os_file_t *file)
{
    os_error_t failed = file->failed;
    os_file_t **link = &files;
    while (*link && *link != file)
        link = &(*link)->next;
    if (*link)
        *link = file->next;
    if (file->writes && file->node && !failed) {
        swap_content(file->node, file->data, file->size);
    } else {
        room += file->size;
        free(file->data);
    }
    free(file);
    open_now--;
    return result(failed);
}

void stage_card_release_named(void)
{
    for (os_file_t *f = files, *next; f; f = next) {
        next = f->next;
        if (f->writes && !f->node)
            continue;
        if (f->writes && !f->append && !f->failed)
            f->failed = OS_FAILED;
        os_close(f);
    }
    while (folders)
        os_folder_close(folders);
}

void stage_card_release(void)
{
    stage_card_release_named();
    while (files)
        os_close(files);
    open_now = 0;
}

static void describe(const struct node *n, os_entry_t *entry)
{
    memset(entry, 0, sizeof *entry);
    snprintf(entry->name, sizeof entry->name, "%s", strrchr(n->path, '/') + 1);
    entry->folder = n->folder;
    entry->size = (uint32_t)n->size;
    entry->changed = n->changed;
}

os_folder_t *os_folder_open(const char *path)
{
    if (!usable(path))
        return NULL;
    if (!folder_exists(path, strlen(path))) {
        result(OS_NOT_FOUND);
        return NULL;
    }
    if (!take_place())
        return NULL;
    os_folder_t *folder = malloc(sizeof *folder);
    stage_require(folder, "no memory");
    strcpy(folder->path, path);
    folder->next = NODES;
    folder->out = false;
    folder->next_open = folders;
    folders = folder;
    return folder;
}

/* From the newest to the oldest, so that an app that forgets to sort is noticed. */
bool os_folder_next(os_folder_t *folder, os_entry_t *entry)
{
    if (!result(folder->out ? OS_NO_CARD : OS_OK))
        return false;
    while (folder->next > 0) {
        const struct node *n = &nodes[--folder->next];
        if (in_folder(n, folder->path)) {
            describe(n, entry);
            return true;
        }
    }
    return false;
}

void os_folder_close(os_folder_t *folder)
{
    os_folder_t **link = &folders;
    while (*link && *link != folder)
        link = &(*link)->next_open;
    if (*link)
        *link = folder->next_open;
    free(folder);
    open_now--;
}

bool os_look(const char *path, os_entry_t *entry)
{
    if (!usable(path))
        return false;
    const struct node *n = find(path);
    if (!n)
        return result(OS_NOT_FOUND);
    describe(n, entry);
    return true;
}

bool os_make_folder(const char *path)
{
    if (!usable(path))
        return false;
    if (find(path) || !path[1])
        return result(OS_EXISTS);
    if (!folder_exists(path, parent(path)))
        return result(OS_NOT_FOUND);
    add(path, true);
    return true;
}

bool os_rename(const char *from, const char *to)
{
    if (!usable(from) || !usable(to))
        return false;
    size_t old = strlen(from), new = strlen(to);
    if (!find(from) || !folder_exists(to, parent(to)))
        return result(OS_NOT_FOUND);
    if (written_now(find(from)))
        return result(OS_FAILED);
    if (find(to))
        return result(OS_EXISTS);
    if (!strncmp(to, from, old) && to[old] == '/')
        return result(OS_FAILED);
    for (int i = 0; i < NODES; i++) {
        char *path = nodes[i].path, rest[OS_PATH_MAX + 1];
        if (strncmp(path, from, old) || (path[old] && path[old] != '/'))
            continue;
        strcpy(rest, path + old);
        stage_require(new + strlen(rest) <= OS_PATH_MAX, "the new path is too long");
        memcpy(path, to, new);
        strcpy(path + new, rest);
    }
    stage_changed();
    return true;
}

bool os_remove(const char *path)
{
    if (!usable(path))
        return false;
    struct node *n = find(path);
    if (!n)
        return result(OS_NOT_FOUND);
    if (written_now(n))
        return result(OS_FAILED);
    for (int i = 0; n->folder && i < NODES; i++)
        if (in_folder(&nodes[i], path))
            return result(OS_FAILED);
    empty(n);
    memset(n, 0, sizeof *n);
    return true;
}

const char *stage_card_next(int *at, bool *folder, const void **data, size_t *size)
{
    while (*at < NODES) {
        const struct node *n = &nodes[(*at)++];
        if (*n->path) {
            *folder = n->folder;
            *data = n->data;
            *size = n->size;
            return n->path;
        }
    }
    return NULL;
}

bool os_space(uint32_t *free_kb, uint32_t *total_kb)
{
    if (!result(card_in ? OS_OK : OS_NO_CARD))
        return false;
    *free_kb = (uint32_t)(room / 1024);
    *total_kb = 64u << 20;
    return true;
}
