# Data in flash

<!-- frame
typedef struct { int count; os_file_t *file; const char *book; uint32_t size; uint32_t copied; uint8_t step[OS_FLASH_STEP]; } state_t;
-->

[`sumios/flash.h`](../../sdk/include/sumios/flash.h): room for data that an app only reads and that is larger than its memory, such as a book of 300 KB that a search goes through again and again. The app copies it in pieces to pages of the flash where no app is, and then reads it there through an ordinary pointer.

```c
/* In key: the file says how large it is, and flash whether it has the room. */
os_entry_t entry;
os_folder_t *folder = os_folder_open("/books");
while (folder && os_folder_next(folder, &entry))
    if (!strcmp(entry.name, "sea.txt"))
        a->size = entry.size;
if (folder)
    os_folder_close(folder);
a->file = os_flash_start(a->size) ? os_open("/books/sea.txt", OS_READ) : NULL;
```

```c
/* In draw, once per picture, so that keys and the screen go on. */
if (a->file && a->copied < a->size) {
    uint32_t left = a->size - a->copied, n = left < OS_FLASH_STEP ? left : OS_FLASH_STEP;
    bool read = os_read(a->file, a->step, n) == n;
    const char *book = read ? os_flash_add(a->step, n) : NULL;
    a->copied += n;
    if (!book || a->copied == a->size) {
        a->book = book; /* All of it, with zeros behind, so strstr() works. */
        os_close(a->file);
        a->file = NULL;
    }
}
```

**For reading only.** Nothing can be written through the pointer. For data that changes there is the app's memory, and for data that has to last there are [files](files.md).

**How long.** A piece stays where it is until [`close`](app.md#close) has returned, and there can be several. After that the pages are free for anything, so no pointer goes into [`os_save`](system.md#os_save). The table that [`os_become`](app.md#os_become) opens next starts without any and makes its own. Like everything an app opens, they are gone after `G0` and a restart too.

**Time.** A step takes about 30 ms on the device when it is written: 16 ms to erase the place, 8 ms to write it, and the rest to read it back and from the card. So 350 KB take about 2.5 s and 1 MB about 7.5 s. What flash has there from the last time is only compared and not written. The same pieces in the same order are then ready in less than a tenth of that time. With a Bluetooth device connected it takes longer, because the radio has its turn before each erase. The simulator takes no time for it.

**Wear.** Flash lasts for a limited number of writes. The system starts at another place each time and leaves alone what is there already, so a few large pieces per start are fine. Do not use it for what changes every second.

## OS_FLASH_STEP

```c type
enum { OS_FLASH_STEP = 4096 };
```

The bytes of one [`os_flash_add`](#os_flash_add), and what each piece starts at a multiple of.

## os_flash_room

```c
size_t os_flash_room(size_t *longest);
```

**Returns** how many bytes are free for all pieces that are still to come. 0 when flash is full of apps, and then the app has to do without. `longest` gets the most that one piece can have, which is less when there are apps in between. It can be `NULL`.

A device without apps has 2.75 MB, and every app that is installed takes 64 KB or more of it. Each piece takes whole steps, 16 bytes for the zeros behind it included. The answer changes only with the calls on this page, as nobody installs an app while another one is open.

## os_flash_start

```c
bool os_flash_start(size_t size);
```

Begins a piece of `size` bytes. One that is not finished is given up, and its room is free again. Nothing is written yet.

**Returns** `false` when `size` is 0 or more than `longest` of [`os_flash_room`](#os_flash_room).

## os_flash_add

```c
const void *os_flash_add(const void *data, size_t size);
```

Adds the next `OS_FLASH_STEP` bytes of the piece, and in the last call what is left. `data` lies in the app's memory and can be used again after the call.

**Returns** where the piece begins. It is the same address in every call for this piece, a multiple of `OS_FLASH_STEP`. What has been added so far can be read there at once. After the last byte 16 zeros follow, and then the next call needs a new [`os_flash_start`](#os_flash_start).

It returns `NULL`, and the piece is gone, when

- flash did not keep the bytes. The next try goes to another place
- the piece has the word `CAPP` at a place where a page of 64 KB starts. That is how the package of an app begins, and no data may look like one. It can happen by chance, but hardly ever does
- `size` is not `OS_FLASH_STEP` or what is left. The simulator stops the app instead and says so
- no piece has begun

An app should still do something useful then, as it has to on a device full of apps.

[`stage_flash(0, 0)`](../guides/test-an-app.md) fills the flash in a test, and `stage_flash_fails(true)` breaks it.
