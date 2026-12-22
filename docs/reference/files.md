# Files

[`sumios/files.h`](../../sdk/include/sumios/files.h): files on the microSD card.

<!-- frame
typedef struct { int count; os_file_t *file; char text[2048]; size_t length; } state_t;
-->

**Paths** start at the root of the card: `/notes/weekend.txt`. They are UTF-8 with at most `OS_PATH_MAX` (511) bytes, and each name has at most `OS_NAME_MAX` (255). A path that does not start with `/`, ends with one, or has an empty part, `.`, `..`, `\` or a control character fails with `OS_FAILED`. The simulator stops the app instead and says which rule it broke. The card ignores letter case and the simulator does not, so write a name the same way everywhere.

**Reserved names.** The system keeps `/chat.txt`, `/link.txt`, `/accounts` and its VPN folder for itself. Opening them fails with `OS_FAILED`, and the root folder does not list them.

**Cards.** The card needs FAT16 or FAT32. One with exFAT or without a file system fails with `OS_FAILED`, a missing one with `OS_NO_CARD`. When the card is taken out, open files fail with `OS_NO_CARD` too.

**Speed.** Reading a few kilobytes takes milliseconds. Split larger work between several calls of `draw`.

**Open at a time:** 4 files and folders together. When the app closes, the native build and the simulator drop a file still open with `OS_WRITE`: the old content stays, and a new file stays empty. One open with `OS_APPEND` keeps what was written. The release system closes both as they are, so half a file can take the place of the old one. Close every file yourself: only then you see whether it arrived.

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

**Returns** the file, or `NULL` with the reason in [`os_error`](#os_error). The folder has to exist: [`os_make_folder`](#os_make_folder) creates it. A folder cannot be opened as a file: reading one gives `OS_NOT_FOUND`, writing one `OS_FAILED`.

A file is open for reading or for writing, not both. Close it with [`os_close`](#os_close) also after an error.

On the release system `OS_WRITE` empties the old file at once, so a crash before `os_close` loses it. Write to a second name and [rename](#os_rename) it for anything that matters. On the native build and in the simulator the file is replaced as a whole by an `os_close` that returns `true`, or not at all, so the card needs room for the old and the new content together. `OS_APPEND` works on a copy too.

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

**Returns** `true` when all were taken. `false` with `OS_FULL` when the card is full, in which case a part may have been written. On the native build and in the simulator every later write to this file fails too, and `os_close` returns `false` and keeps the old content. The bytes are safe only after [`os_close`](#os_close).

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

**Returns** `true` when everything written has arrived on the card. Check it: this is where a full card or one pulled out shows. On `false` the native build and the simulator keep the old content. Closing `NULL` returns `false` on the device and crashes the simulator.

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

**Returns** `false` with `OS_NOT_FOUND` when there is none. The root `/` gives `false` on the release system and in the simulator, and an entry without a name on the native build. Use [`os_space`](#os_space) to see whether there is a card.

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

**Returns** `false` with `OS_EXISTS` when `to` is taken: it never replaces a file, so remove the old one first. A folder cannot move into itself (`OS_FAILED`). On the native build it also fails for a file that is open.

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
