# Files on the card

The card may be missing, full or pulled out at any time. After a call fails, [`os_error`](../reference/files.md#os_error) says which.

<!-- frame
typedef struct { int count; char text[4096]; size_t length; const char *notice; os_folder_t *folder; char names[32][48]; } state_t;
-->

## Read a text file

```c
static bool load(state_t *a, const char *path)
{
    os_file_t *file = os_open(path, OS_READ);
    if (!file) {
        a->notice = os_error() == OS_NO_CARD ? "Insert a card" : "Cannot open the file";
        return false;
    }
    a->length = os_read(file, a->text, sizeof a->text - 1);
    bool ok = os_error() == OS_OK;
    a->text[a->length] = 0;
    return os_close(file) && ok;
}
```

A file larger than the buffer is cut. Read it in pieces with [`os_seek`](../reference/files.md#os_seek), as [Reader](../../apps/reader/app.c) does with books.

Lines from Windows end in `\r\n`, so drop each `\r`.

## Save without losing the old file

`OS_WRITE` replaces the file only when `os_close` returns `true`. To keep the old file also when a later step of your own fails, write next to it and swap:

```c
static bool save(const state_t *a)
{
    static const char path[] = "/tally/log.txt", part[] = "/tally/log.new";
    if (!os_make_folder("/tally") && os_error() != OS_EXISTS)
        return false;
    os_file_t *file = os_open(part, OS_WRITE);
    if (!file)
        return false;
    bool written = os_write(file, a->text, a->length);
    if (!os_close(file) || !written) {
        os_remove(part);
        return false;
    }
    if (!os_remove(path) && os_error() != OS_NOT_FOUND)
        return false;
    return os_rename(part, path);
}
```

`os_rename` does not replace a file, so the old one goes first. If the power fails between the two calls, only `log.new` is left. Look for it when you open the app:

```c
os_entry_t entry;
if (!os_look("/tally/log.txt", &entry) && os_error() == OS_NOT_FOUND)
    os_rename("/tally/log.new", "/tally/log.txt");
```

[Notes](../../apps/notes/app.c) saves this way.

## List a folder

A folder may hold thousands of files. Read a few in each `draw`, as [Music](../../apps/music/app.c) does, and the app keeps answering keys. Start with `a->folder = os_folder_open("/tally")`, then:

```c
static void list_some(state_t *a)
{
    os_entry_t entry;
    for (int i = 0; i < 8 && a->folder; i++) {
        if (!os_folder_next(a->folder, &entry)) {
            a->notice = os_error() == OS_OK ? NULL : "Cannot read the card";
            os_folder_close(a->folder);
            a->folder = NULL;
        } else if (!entry.folder && entry.name[0] != '.' && a->count < 32 &&
                   strlen(entry.name) < sizeof a->names[0]) {
            strcpy(a->names[a->count++], entry.name);
        }
    }
}
```

While `a->folder` is set, return `now` from `draw`. The files come in no order: sort them with `qsort` at the end. macOS leaves files whose names start with `.` on every card.

## Try it

In the simulator the card is the folder `build/sim/<app>/card`. Files you drop on the page land there. The device ignores the case of letters in names, but this folder does not: `/Tally` and `/tally` are two folders here. Tick **No card** and **Card full** and watch what your app says.

Give your app a folder of its own, such as `/tally`, and use plain formats. The user can then open the files on a computer.

Every function is in [Files](../reference/files.md).
