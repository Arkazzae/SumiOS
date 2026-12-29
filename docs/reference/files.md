# Files

[`sumios/files.h`](../../sdk/include/sumios/files.h): files on the microSD card.

<!-- frame
typedef struct { int count; os_file_t *file; char text[2048]; size_t length; } state_t;
-->

**Paths** start at the root of the card: `/notes/weekend.txt`. They are UTF-8 with at most `OS_PATH_MAX` (511) bytes, and each name has at most `OS_NAME_MAX` (255). A path that does not start with `/`, ends with one, or has an empty part, `.`, `..`, `\` or a control character fails with `OS_FAILED`. The simulator stops the app instead and says which rule it broke. The card ignores letter case and the simulator does not, so write a name the same way everywhere.

**Reserved names.** The system keeps `/chat.txt`, `/link.txt`, `/accounts` and its VPN folder for itself. Opening them fails with `OS_FAILED`, and the root folder does not list them.

**Cards.** The card needs FAT16 or FAT32. One with exFAT or without a file system fails with `OS_FAILED`, a missing one with `OS_NO_CARD`. When the card is taken out, open files fail with `OS_NO_CARD` too.

**Speed.** Reading a few kilobytes takes milliseconds. Split larger work between several calls of `draw`.

**Open at a time:** 4 files and folders together. When the app closes, the system drops a file still open with `OS_WRITE`: the old content stays, and a new file stays empty. One open with `OS_APPEND` keeps what was written. Close every file yourself: only then you see whether it arrived.

## os_error

```c
os_error_t os_error(void);
```

Says how the last call for the card ended. Every such call sets it, also to `OS_OK`, so ask before the next one.

| Value | Meaning |
| --- | --- |
| `OS_OK` (0) | It worked |
| `OS_NO_CARD` (1) | No card, or it stopped answering |
| `OS_NOT_FOUND` (2) | No such file or folder, or a folder on the way is missing |
| `OS_EXISTS` (3) | The name is taken |
| `OS_FULL` (4) | No space on the card, or 4 files are open |
| `OS_FAILED` (5) | Anything else: a path that breaks the rules, a file system it cannot read, a folder that is not empty |

## os_open

```c
os_file_t *os_open(const char *path, os_mode_t mode);
```

Opens a file.

| `mode` | File exists | File is missing |
| --- | --- | --- |
| `OS_READ` (0) | Reads from the start | `OS_NOT_FOUND` |
| `OS_WRITE` (1) | Replaces all of it on `os_close` | Creates it, empty until `os_close` |
| `OS_APPEND` (2) | Goes on at its end | Creates it |

Use `os_open("", OS_TEMP)` (mode 3) for temporary data on the card. The handle supports reading, writing and seeking. It counts against the four open handles. The file has no directory entry. Closing the handle or leaving the app frees its space. Check for a null handle on older firmware. Keep frequently accessed data in RAM to limit delays and card wear.

**Returns** the file, or `NULL` with the reason in [`os_error`](#os_error). The folder has to exist: [`os_make_folder`](#os_make_folder) creates it. A folder cannot be opened as a file: reading one gives `OS_NOT_FOUND`, writing one `OS_FAILED`.

Named files support either reading or writing. Close it with [`os_close`](#os_close) also after an error.

With `OS_WRITE` the file is replaced as a whole by an `os_close` that returns `true`, or not at all, so the card needs room for the old and the new content together. `OS_APPEND` works on a copy too.

```c
os_file_t *file = os_open("/notes/weekend.txt", OS_READ);
if (!file)
    return false; /* os_error() says why. */
a->length = os_read(file, a->text, sizeof a->text);
os_close(file);
```

## os_read

```c
size_t os_read(os_file_t *file, void *data, size_t size);
```

Reads the next bytes.

**Returns** how many it read. Less than `size` is the end of the file or an error, and `os_error` tells which: `OS_OK` at the end. A file open for writing gives 0 and `OS_FAILED`.

## os_write

```c
bool os_write(os_file_t *file, const void *data, size_t size);
```

Writes bytes at the current place.

**Returns** `true` when all were taken. `false` with `OS_FULL` when the card is full, in which case a part may have been written. Every later write to this file fails too, and `os_close` returns `false` and keeps the old content. The bytes are safe only after [`os_close`](#os_close).

## os_seek

```c
bool os_seek(os_file_t *file, uint32_t position);
```

Moves to a byte counted from the start of the file. Past the end, a file open for writing grows with zeros up to there, and one open for reading stays at its end.

## os_close

```c
bool os_close(os_file_t *file);
```

Closes the file. It cannot be used afterwards, whatever the result.

**Returns** `true` when everything written has arrived on the card. Check it: this is where a full card or one pulled out shows. On `false` the old content stays. Closing `NULL` returns `false` on the device and crashes the simulator.

```c
os_file_t *file = os_open("/notes/new.txt", OS_WRITE);
bool saved = file && os_write(file, a->text, a->length);
saved = file && os_close(file) && saved;
```

## os_entry_t

```c type
typedef struct {
    char name[OS_NAME_MAX + 1];
    bool folder;
    uint32_t size;
    uint32_t changed;
} os_entry_t;
```

- `name`: without the path. The structure takes 268 bytes, so a long list of them does not fit. Keep only the names you show.
- `size`: in bytes. 0 for a folder.
- `changed`: seconds since 1970 in **local** time, or 0 when the clock was not set.

## os_folder_open

```c
os_folder_t *os_folder_open(const char *path);
```

Starts reading a folder. `/` is the card itself.

**Returns** the folder, or `NULL`. A missing folder and a path to a file both give `OS_NOT_FOUND`. It counts as one of the 4 that may be open.

## os_folder_next

```c
bool os_folder_next(os_folder_t *folder, os_entry_t *entry);
```

Gives the next file or folder, without `.` and `..`, in no particular order.

**Returns** `false` at the end, with `os_error()` at `OS_OK`, and on an error.

```c
os_entry_t entry;
os_folder_t *folder = os_folder_open("/notes");
a->count = 0;
while (folder && os_folder_next(folder, &entry))
    a->count += !entry.folder;
if (folder)
    os_folder_close(folder);
```

## os_folder_close

```c
void os_folder_close(os_folder_t *folder);
```

Ends reading a folder. Do not pass `NULL`: it is harmless on the device, but in the simulator it spoils the count of open files.

## os_look

```c
bool os_look(const char *path, os_entry_t *entry);
```

Finds one file or folder and describes it.

**Returns** `false` with `OS_NOT_FOUND` when there is none. The root `/` gives `false` in the simulator, and an entry without a name on the device. Use [`os_space`](#os_space) to see whether there is a card.

## os_make_folder

```c
bool os_make_folder(const char *path);
```

Makes one folder.

**Returns** `false` with `OS_EXISTS` when the name is taken, also by a file, and with `OS_NOT_FOUND` when the folder above it is missing. Make folders from the top down:

```c
bool ready = (os_make_folder("/games") || os_error() == OS_EXISTS) &&
             (os_make_folder("/games/scores") || os_error() == OS_EXISTS);
```

## os_rename

```c
bool os_rename(const char *from, const char *to);
```

Renames or moves a file or a folder with all it holds.

**Returns** `false` with `OS_EXISTS` when `to` is taken: it never replaces a file, so remove the old one first. A folder cannot move into itself (`OS_FAILED`). On the device it also fails for a file that is open.

## os_remove

```c
bool os_remove(const char *path);
```

Deletes a file or an **empty** folder. A folder with something in it gives `OS_FAILED`. There is no undo.

## os_space

```c
bool os_space(uint32_t *free_kb, uint32_t *total_kb);
```

Gives the free and total space on the card in KB. Neither may be `NULL`. `false` without a card.

## os_opener_t

```c type
typedef enum {
    OS_OPENER_READY,
    OS_OPENER_OLD,
    OS_OPENER_MISSING,
} os_opener_state_t;

typedef struct {
    char id[16];
    char name[32];
    os_opener_state_t state;
} os_opener_t;
```

- `id`: what [`os_open_with`](#os_open_with) takes.
- `name`: in the owner's language, cut when it is longer.
- `state`: `OS_OPENER_READY` (0) opens such files now. `OS_OPENER_OLD` (1) is installed in a version that does not say so, and an update may help. `OS_OPENER_MISSING` (2) is not installed.

## os_opener

```c
bool os_opener(const char *ending, int i, os_opener_t *out);
```

Gives app `i` for files with this ending, such as `epub`. Capitals make no difference. The best one is number 0: first the ready apps, then the old and then the missing ones, and among equals official apps before others. An app is listed when it names the ending in [`opens`](app-json.md#opens) of its `app.json`. Old and missing ones are only apps of the project.

**Returns** `false` past the last one, at most 12, and for an ending that is not 1 to 4 letters and digits. It looks through all packages each time, so ask when a key asks, not in every `draw`. In the simulator there are no other apps.

## os_open_with

```c
bool os_open_with(const char *path, const char *id);
```

Opens a file of the card in another app. Call it in `key`. Once `key` has returned, your app closes as on Esc and the other one opens. Esc there opens your app again, from `open`, so save where you were in `close`. G0 and the lock of the screen forget the way back. For an app that is old or missing its page in the Store opens instead.

**Returns** `true` when the other app is next. `false`, and nothing happens, outside `key`, for a second call in the same `key`, when there is no such file or it is a folder or [reserved](#files), when the path breaks a rule above, and when `os_opener` does not list the app for the ending of the file.

```c
os_opener_t opener;
return os_opener("epub", 0, &opener) && os_open_with("/books/emma.epub", opener.id);
```

## os_opened

```c
bool os_opened(char *path, size_t room);
```

Tells which file your app was opened with. Ask in `open`: it answers once. Name the endings in [`opens`](app-json.md#opens).

**Returns** `false` when the app was opened as usual, and when `path` has no room for it with its zero. `OS_PATH_MAX + 1` bytes are always enough. The file was there a moment ago, but opening it can still fail.

```c
char path[OS_PATH_MAX + 1];
if (os_opened(path, sizeof path))
    a->file = os_open(path, OS_READ);
```
