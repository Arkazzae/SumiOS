/* The reader on the device, with books that run.py makes. It converts them, turns pages, opens a
 * book again, gives the app broken books and opens it ten times. run.py reads the result lines:
 * "ok" and "FAIL" are checks, "info" are measurements.
 *
 * The app runs as the system runs an installed one: run.c gives it its block, its stack and its
 * task, and its pictures go to the panel as the screens send them. Its package is not installed.
 * run.py writes it to the end of the slot this test runs from, and it is mapped from there, so the
 * apps on the device stay as they are. Every path the app names is moved into /sumios-test, and its
 * saved values stay in memory. /sumios-test must not exist before or must be one an earlier run
 * left, and it is removed at the end. Nothing plays a sound. */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board/panel.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_mmu_map.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gfx/stream.h"
#include "reader.h"
#include "system/apps.h"
#include "system/run.h"
#include "system/services.h"

#define ROOT  "/sumios-test"
#define OWNER ROOT "/owner"
#define SHELF ROOT "/books" /* What the app sees as /books. */
#define STORE ROOT "/store" /* Books that are not on the shelf. */
#define CAPS  (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

enum {
    TAIL = CATALOG_PAGES_MAX * OS_APP_PAGE, /* Where the package is, from the end of the slot. */
    TURNS = 200,
    LEFT_AT = 37, /* The page the book is left at, to be found again. */
    OPENS = 10,
    SLACK = 1024,   /* Bytes of heap that ten opens, or a broken book, may lose. */
    CALL_MS = 5000, /* A call that takes longer is stuck. */
    SHELF_MS = 30000,
    CONVERT_MS = 300000,
    VALUES = 4,
    PRIORITY = 5, /* Above the app's task, as the screen task is. */
};

extern const uint8_t made_novel_start[] asm("_binary_novel_epub_start");
extern const uint8_t made_novel_end[] asm("_binary_novel_epub_end");
extern const uint8_t made_chapters_start[] asm("_binary_chapters_epub_start");
extern const uint8_t made_chapters_end[] asm("_binary_chapters_epub_end");
extern const uint8_t made_plain_start[] asm("_binary_plain_txt_start");
extern const uint8_t made_plain_end[] asm("_binary_plain_txt_end");
extern const uint8_t made_xml_start[] asm("_binary_xml_epub_start");
extern const uint8_t made_xml_end[] asm("_binary_xml_epub_end");

static int failed;
static bool stuck; /* A call did not return: nothing more can be asked of the app. */

static bool check(bool ok, const char *name, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    printf("%s %s: ", ok ? "ok  " : "FAIL", name);
    vprintf(format, args);
    printf("\n");
    va_end(args);
    failed += !ok;
    return ok;
}

static void info(const char *name, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    printf("info %s: ", name);
    vprintf(format, args);
    printf("\n");
    va_end(args);
}

static int64_t now_us(void)
{
    return esp_timer_get_time();
}

static int ms(int64_t us)
{
    return (int)(us / 1000);
}

static void memory(const char *when)
{
    info("memory", "%-28s %7u free, largest %7u", when, (unsigned)heap_caps_get_free_size(CAPS),
         (unsigned)heap_caps_get_largest_free_block(CAPS));
}

/* --- The package, where the system looks for it --- */

static catalog_t catalog;
static const os_package_t *package;

const catalog_t *__wrap_apps_catalog(void);
void __wrap_apps_map(int i);
void __wrap_apps_unmap(void);
const os_package_t *__wrap_apps_mapped(void);
void __wrap_keyboard_wake(void);

const catalog_t *__wrap_apps_catalog(void)
{
    return &catalog;
}

/* It stays mapped from the start. */
void __wrap_apps_map(int i)
{
    (void)i;
}

void __wrap_apps_unmap(void)
{
}

const os_package_t *__wrap_apps_mapped(void)
{
    return package;
}

static TaskHandle_t tester;

/* The app's task says that a call has returned. Nothing else calls it in this test. */
void __wrap_keyboard_wake(void)
{
    xTaskNotifyGive(tester);
}

/* Maps the package at the app's window, as apps_map does from the apps partition. */
static bool map_package(void)
{
    const esp_partition_t *slot = esp_ota_get_running_partition();
    os_package_t head;
    void *at = NULL;
    if (esp_partition_read(slot, slot->size - TAIL, &head, sizeof head) != ESP_OK ||
        head.magic != OS_PACKAGE_MAGIC || head.size < sizeof head || head.size > TAIL)
        return check(false, "package", "none at the end of the slot");
    uint32_t size = (head.size + OS_APP_PAGE - 1) & ~(OS_APP_PAGE - 1u);
    esp_err_t err =
        esp_mmu_map_virt(OS_APP_CODE, slot->address + slot->size - TAIL, size, MMU_TARGET_FLASH0,
                         MMU_MEM_CAP_EXEC | MMU_MEM_CAP_32BIT, 0, &at);
    if (err != ESP_OK || at != (void *)OS_APP_CODE)
        return check(false, "package", "mapping gave %s at %p", esp_err_to_name(err), at);
    /* Mapping clears the cache for code only. */
    esp_cache_msync((void *)OS_APP_DATA, size,
                    ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
    const os_package_t *p = (const os_package_t *)OS_APP_DATA;
    const char *why = catalog_check(p, size, p->size);
    uint32_t from = offsetof(os_package_t, api);
    if (!why && catalog_crc(0, (const uint8_t *)p + from, p->size - from) != p->crc)
        why = "damaged";
    if (!why && strcmp(p->id, "reader"))
        why = "not the reader";
    catalog = (catalog_t){
        .flash = (const uint8_t *)OS_APP_DATA, .pages = (uint16_t)(size / OS_APP_PAGE), .count = 1};
    package = p;
    return check(!why, "package", "%s %s, %" PRIu32 " bytes%s%s", p->id, p->version, p->size,
                 why ? ": " : "", why ? why : "");
}

/* --- Where the app's files and values go --- */

/* What the app calls /books is SHELF. Any other path lands in ROOT as well, and is counted. Only
 * the app's task calls these, one at a time, so the paths can be static. */
static char path_a[sizeof ROOT + OS_PATH_MAX], path_b[sizeof ROOT + OS_PATH_MAX];
static int elsewhere;

static const char *moved(char *out, const char *path)
{
    size_t n = strnlen(path, OS_PATH_MAX);
    elsewhere += strncmp(path, "/books", 6) || (path[6] && path[6] != '/');
    memcpy(out, ROOT, sizeof ROOT - 1);
    memcpy(out + sizeof ROOT - 1, path, n);
    out[sizeof ROOT - 1 + n] = 0;
    return out;
}

static os_file_t *moved_open(const char *path, os_mode_t mode)
{
    return os_open(moved(path_a, path), mode);
}

static os_folder_t *moved_folder_open(const char *path)
{
    return os_folder_open(moved(path_a, path));
}

static bool moved_look(const char *path, os_entry_t *entry)
{
    return os_look(moved(path_a, path), entry);
}

static bool moved_make_folder(const char *path)
{
    return os_make_folder(moved(path_a, path));
}

static bool moved_rename(const char *from, const char *to)
{
    return os_rename(moved(path_a, from), moved(path_b, to));
}

static bool moved_remove(const char *path)
{
    return os_remove(moved(path_a, path));
}

static struct {
    char name[16];
    uint16_t size;
    uint8_t data[1024];
} values[VALUES];

static int value_at(const char *name)
{
    for (int i = 0; i < VALUES; i++)
        if (values[i].name[0] && !strncmp(values[i].name, name, sizeof values[i].name))
            return i;
    return -1;
}

static bool kept_save(const char *name, const void *data, size_t size)
{
    size_t n = strlen(name);
    int i = value_at(name);
    for (int k = 0; i < 0 && k < VALUES; k++)
        if (!values[k].name[0])
            i = k;
    if (!n || n >= sizeof values[0].name || size > sizeof values[0].data || i < 0)
        return false;
    memcpy(values[i].name, name, n + 1);
    values[i].size = (uint16_t)size;
    memcpy(values[i].data, data, size);
    return true;
}

static size_t kept_load(const char *name, void *data, size_t size)
{
    int i = value_at(name);
    if (i < 0)
        return 0;
    memcpy(data, values[i].data, size < values[i].size ? size : values[i].size);
    return values[i].size;
}

static void kept_forget(const char *name)
{
    int i = value_at(name);
    if (i >= 0)
        values[i].name[0] = 0;
}

#define EXPORT(name) AT_##name,
enum {
#include "exports.h"
    EXPORTS
};
#undef EXPORT

static struct {
    uint32_t count;
    void (*functions[EXPORTS])(void);
} table;

/* The system's table with the functions above in place of its own. */
static void redirect(void)
{
    table_start();
    const os_table_t *system = *(const os_table_t *const volatile *)OS_TABLE_AT;
    table.count = system->count;
    memcpy(table.functions, system->functions, sizeof table.functions);
    table.functions[AT_os_open] = (void (*)(void))moved_open;
    table.functions[AT_os_folder_open] = (void (*)(void))moved_folder_open;
    table.functions[AT_os_look] = (void (*)(void))moved_look;
    table.functions[AT_os_make_folder] = (void (*)(void))moved_make_folder;
    table.functions[AT_os_rename] = (void (*)(void))moved_rename;
    table.functions[AT_os_remove] = (void (*)(void))moved_remove;
    table.functions[AT_os_save] = (void (*)(void))kept_save;
    table.functions[AT_os_load] = (void (*)(void))kept_load;
    table.functions[AT_os_forget] = (void (*)(void))kept_forget;
    *(const void *volatile *)OS_TABLE_AT = &table;
}

/* --- Running the app, as the screens do --- */

static int64_t inside; /* Microseconds in the app's calls since it was last set to 0. */
static int pictures;
static bool fresh;  /* The first picture of the app is sent whole. */
static bool opened; /* run_start has given the app its task. */

static bool finish(void)
{
    int64_t start = now_us();
    while (!run_done()) {
        if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(CALL_MS)) && !run_done()) {
            stuck = true;
            return check(false, "answer", "a call of the app did not return in %d ms", CALL_MS);
        }
    }
    inside += now_us() - start;
    return true;
}

static void show(void)
{
    gfx_surface_t *layer = run_layer();
    int x0 = fresh ? 0 : layer->dirty_x0 & ~7, x1 = fresh ? GFX_W : (layer->dirty_x1 + 7) & ~7;
    fresh = false;
    if (x0 >= x1)
        return;
    gfx_scene_t scene = {.app = run_scene_layer()};
    panel_window(x0, x1 - x0);
    for (int x = x0; x < x1; x += GFX_STREAM_COLUMNS) {
        int n = x1 - x < GFX_STREAM_COLUMNS ? x1 - x : GFX_STREAM_COLUMNS;
        gfx_stream(&scene, x, n, panel_buffer());
        panel_send(n);
    }
}

/* One picture. 1 when the app wants the next one at once, 0 when later, -1 when it is stuck. */
static int draw(void)
{
    int64_t now = now_us();
    run_draw(now);
    if (!finish())
        return -1;
    pictures++;
    show();
    return run_next() <= now;
}

/* Draws until the app waits for something later, for at most `limit` ms. */
static bool settle(int limit)
{
    int64_t end = now_us() + limit * 1000LL;
    int more;
    while ((more = draw()) > 0 && now_us() < end) {
    }
    return !more;
}

static bool key(unsigned code, os_key_kind_t kind)
{
    run_key(&(os_key_t){(uint16_t)code, 0, kind}, now_us());
    return finish() && draw() >= 0;
}

/* Pressed and let go, each followed by a picture. */
static bool press(unsigned code)
{
    return key(code, OS_PRESS) && key(code, OS_RELEASE);
}

static bool open_app(void)
{
    fresh = true;
    run_start_t started = run_start(0);
    if (started != RUN_OPENED)
        return check(false, "open", "the system said %d", started);
    opened = true;
    run_open(now_us());
    return finish();
}

/* Closes the app as the system does, or takes it away when it is stuck. Returns the bytes of its
 * stack it never used. */
static unsigned close_app(void)
{
    if (!opened)
        return 0;
    if (!stuck) {
        run_close();
        finish();
    }
    TaskHandle_t task = xTaskGetHandle("app");
    unsigned unused = task ? (unsigned)uxTaskGetStackHighWaterMark(task) : 0;
    run_end();
    opened = false;
    return unused;
}

static uint32_t picture_crc(void)
{
    return catalog_crc(0, run_layer()->pixels, GFX_W * GFX_ROWS * 2);
}

/* --- The card --- */

static const char mark[] = "Made by the reader test of SumiOS.\n";

static bool write_file(const char *path, const void *data, size_t size)
{
    os_file_t *f = os_open(path, OS_WRITE);
    bool ok = f && os_write(f, data, size);
    return f && os_close(f) && ok;
}

/* Whether ROOT is a folder that an earlier run made: OWNER holds exactly `mark`. */
static bool ours(void)
{
    char text[sizeof mark];
    os_file_t *f = os_open(OWNER, OS_READ);
    size_t n = f ? os_read(f, text, sizeof text) : 0;
    if (f)
        os_close(f);
    return n == sizeof mark - 1 && !memcmp(text, mark, n);
}

/* Removes the folder in `path`, a buffer of OS_PATH_MAX + 1 bytes, with everything in it. One
 * folder is open at a time, and none while something is removed. */
static bool remove_tree(char *path)
{
    size_t n = strlen(path);
    for (;;) {
        os_entry_t e;
        os_folder_t *folder = os_folder_open(path);
        if (!folder)
            return false;
        bool more = os_folder_next(folder, &e);
        os_folder_close(folder);
        if (!more)
            break;
        snprintf(path + n, OS_PATH_MAX + 1 - n, "/%s", e.name);
        bool ok = e.folder ? remove_tree(path) : os_remove(path);
        path[n] = 0;
        if (!ok)
            return false;
    }
    return os_remove(path);
}

static bool prepare_card(void)
{
    const struct {
        const char *name;
        const uint8_t *start, *end;
    } books[] = {
        {"novel.epub", made_novel_start, made_novel_end},
        {"chapters.epub", made_chapters_start, made_chapters_end},
        {"plain.txt", made_plain_start, made_plain_end},
        {"xml.epub", made_xml_start, made_xml_end},
        /* A ZIP cut short: no end of its directory. */
        {"cut.epub", made_novel_start, made_novel_start + (made_novel_end - made_novel_start) / 2},
    };
    char path[OS_PATH_MAX + 1] = ROOT;
    os_entry_t e;
    if (os_look(ROOT, &e)) {
        bool left = ours();
        if (!check(left, "card folder", "%s",
                   left ? ROOT " is one an earlier run left"
                        : ROOT " is somebody else's: the test cannot run"))
            return false;
        if (!check(remove_tree(path), "card folder", "emptying what an earlier run left"))
            return false;
    } else if (os_error() != OS_NOT_FOUND) {
        return check(false, "card", "none, error %d: the test cannot run", os_error());
    }
    bool ok = os_make_folder(ROOT) && write_file(OWNER, mark, sizeof mark - 1) &&
              os_make_folder(SHELF) && os_make_folder(STORE);
    size_t bytes = 0;
    for (size_t i = 0; ok && i < sizeof books / sizeof *books; i++) {
        snprintf(path, sizeof path, STORE "/%s", books[i].name);
        ok = write_file(path, books[i].start, (size_t)(books[i].end - books[i].start));
        bytes += (size_t)(books[i].end - books[i].start);
    }
    return check(ok, "card files", "%u books, %u KB, in " ROOT,
                 (unsigned)(sizeof books / sizeof *books), (unsigned)(bytes / 1024));
}

static void clean_card(void)
{
    char path[OS_PATH_MAX + 1] = ROOT;
    os_entry_t e;
    check(remove_tree(path) && !os_look(ROOT, &e), "card cleanup", ROOT " is gone");
    files_end();
}

/* Puts a book on the shelf or takes it off, so that the shelf has one book at most. */
static bool shelve(const char *name, bool on)
{
    char from[64], to[64];
    snprintf(from, sizeof from, "%s/%s", on ? STORE : SHELF, name);
    snprintf(to, sizeof to, "%s/%s", on ? SHELF : STORE, name);
    return os_rename(from, to);
}

/* What the app keeps about a book, from its folder of converted files. */
static bool book_info(const char *name, info_t *out)
{
    char path[64];
    uint32_t h = HASH_START;
    for (const char *c = name; *c; c++)
        h = (h ^ (uint8_t)*c) * 16777619u; /* FNV-1a, as files.c names the folder. */
    snprintf(path, sizeof path, SHELF "/.reader/%08" PRIx32 "/info", h);
    os_file_t *f = os_open(path, OS_READ);
    bool ok = f && os_read(f, out, sizeof *out) == sizeof *out && out->version == INFO_VERSION;
    if (f)
        os_close(f);
    return ok;
}

/* --- The tests --- */

/* Opens the app on a shelf with only `name` on it, then the book, and waits for its first page. */
static void convert(const char *name, bool cover, bool contents)
{
    info("step", "converting %s", name);
    info_t book = {0};
    memset(values, 0, sizeof values); /* The app opens on the shelf. */
    if (stuck)
        return;
    if (!shelve(name, true)) {
        check(false, name, "could not be put on the shelf");
        return;
    }
    files_end();
    size_t before = heap_caps_get_free_size(CAPS);
    heap_caps_monitor_local_minimum_free_size_start();
    int64_t start = now_us();
    bool ok = open_app() && settle(SHELF_MS);
    int shelf = ms(now_us() - start);
    inside = 0;
    pictures = 0;
    start = now_us();
    ok = ok && press(OS_KEY_ENTER) && settle(CONVERT_MS);
    int ready = ms(now_us() - start), work = ms(inside), made = pictures;
    start = now_us();
    ok = ok && press(OS_KEY_ENTER) && settle(1000);
    int page = ms(now_us() - start), toc = -1;
    if (ok && contents) {
        start = now_us();
        ok = press(OS_KEY_TAB) && settle(1000);
        toc = ms(now_us() - start);
        ok = ok && press(OS_KEY_ESC) && settle(1000);
    }
    size_t low = heap_caps_get_minimum_free_size(CAPS);
    heap_caps_monitor_local_minimum_free_size_stop();
    unsigned unused = close_app();
    bool known = book_info(name, &book);
    check(ok && known && book.stage == STAGE_READY && book.trouble == FINE && book.pages &&
              book.cover == (cover ? COVER_MADE : COVER_NONE),
          name, "%" PRIu32 " bytes of text, %" PRIu32 " pages, %u chapters, %s", book.text_size,
          book.pages, book.chapters,
          book.cover == COVER_MADE ? "a cover from its picture" : "no cover picture");
    info(name,
         "shelf drawn %d ms after opening; Enter to the book ready %d ms, %d pictures, %d ms "
         "inside the app; Enter to the first page %d ms",
         shelf, ready, made, work, page);
    if (contents)
        info(name, "Tab to the contents %d ms", toc);
    info(name, "heap %u free before, lowest %u while open; app's stack: %u of %d bytes unused",
         (unsigned)before, (unsigned)low, unused, 12 * 1024);
    if (strcmp(name, "novel.epub"))
        shelve(name, false);
}

static int compare(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

static void spread(const char *name, int *us, int n)
{
    qsort(us, (size_t)n, sizeof *us, compare);
    info(name, "median %d.%02d ms, slowest %d.%02d ms", us[n / 2] / 1000, us[n / 2] % 1000 / 10,
         us[n - 1] / 1000, us[n - 1] % 1000 / 10);
}

static uint32_t left_crc; /* The picture of the page the book was left at. */

/* The second open of novel.epub, which opens at its first page, and 400 page turns. */
static void paging(void)
{
    info("step", "turning pages");
    static int app[TURNS], sent[TURNS];
    if (stuck)
        return;
    int64_t start = now_us();
    bool ok = open_app() && settle(SHELF_MS);
    info("open again", "the first page drawn %d ms after opening", ms(now_us() - start));
    for (int way = 0; ok && way < 2; way++) {
        unsigned code = way ? OS_KEY_LEFT : OS_KEY_RIGHT;
        for (int i = 0; ok && i < TURNS; i++) {
            start = now_us();
            inside = 0;
            ok = key(code, OS_PRESS);
            panel_wait();
            app[i] = (int)inside;
            sent[i] = (int)(now_us() - start);
            ok = ok && key(code, OS_RELEASE);
        }
        if (ok) {
            spread(way ? "page back, in the app" : "page forward, in the app", app, TURNS);
            spread(way ? "page back, on the panel" : "page forward, on the panel", sent, TURNS);
        }
    }
    for (int i = 0; ok && i < LEFT_AT; i++)
        ok = press(OS_KEY_RIGHT);
    left_crc = ok ? picture_crc() : 0;
    /* The place is saved a moment after the last turn. */
    int64_t due = run_next();
    if (ok && due < OS_NEVER) {
        int wait = ms(due - now_us()) + 2;
        if (wait > 0)
            vTaskDelay(pdMS_TO_TICKS(wait));
        inside = 0;
        ok = draw() >= 0;
        info("place", "saved in %d ms", ms(inside));
    }
    unsigned unused = close_app();
    check(ok, "pages", "%d forward, %d back, %d forward; app's stack: %u bytes unused", TURNS,
          TURNS, LEFT_AT, unused);
}

/* The third open, which goes straight to the page the book was left at, then the same page from
 * the shelf. */
static void again(void)
{
    info("step", "opening again");
    if (stuck)
        return;
    int64_t start = now_us();
    bool ok = open_app() && settle(SHELF_MS);
    int shown = ms(now_us() - start);
    bool same = ok && picture_crc() == left_crc;
    check(same, "open at the place", "page %d drawn %d ms after opening, %s", LEFT_AT, shown,
          same ? "as it was left" : "not the picture it was left with");
    ok = ok && press(OS_KEY_ESC) && settle(1000) && press(OS_KEY_ESC) && settle(SHELF_MS);
    start = now_us();
    ok = ok && press(OS_KEY_ENTER) && settle(1000);
    int book = ms(now_us() - start);
    start = now_us();
    ok = ok && press(OS_KEY_ENTER) && settle(1000);
    int page = ms(now_us() - start);
    same = ok && picture_crc() == left_crc;
    check(same, "open from the shelf", "Enter to the book %d ms, Enter to page %d %d ms, %s", book,
          LEFT_AT, page, same ? "as it was left" : "not the picture it was left with");
    close_app();
}

static void opens(void)
{
    info("step", "ten opens");
    if (stuck)
        return;
    size_t heap[OPENS], largest[OPENS];
    bool ok = true;
    files_end();
    memory("before ten opens");
    for (int i = 0; ok && i < OPENS; i++) {
        ok = open_app() && settle(SHELF_MS) && press(OS_KEY_RIGHT) && press(OS_KEY_LEFT);
        close_app();
        heap[i] = heap_caps_get_free_size(CAPS);
        largest[i] = heap_caps_get_largest_free_block(CAPS);
        info("memory", "after closing %2d: %7u free, largest %7u", i + 1, (unsigned)heap[i],
             (unsigned)largest[i]);
    }
    int lost = ok ? (int)heap[0] - (int)heap[OPENS - 1] : 0;
    check(ok && lost <= SLACK, "ten opens", "heap after the first %u, after the tenth %u (%+d)",
          (unsigned)heap[0], (unsigned)(ok ? heap[OPENS - 1] : 0), -lost);
}

/* A book that cannot be read is refused, and the app stays open with the heap as it was. */
static void broken(const char *label, const char *name)
{
    info("step", "%s", label);
    info_t book = {0};
    memset(values, 0, sizeof values);
    if (stuck)
        return;
    if (!shelve(name, true)) {
        check(false, label, "could not be put on the shelf");
        return;
    }
    files_end();
    size_t before = heap_caps_get_free_size(CAPS);
    bool ok = open_app() && settle(SHELF_MS) && press(OS_KEY_ENTER) && settle(CONVERT_MS);
    close_app();
    size_t after = heap_caps_get_free_size(CAPS);
    bool known = book_info(name, &book);
    check(ok && known && book.trouble == BROKEN && (int)before - (int)after <= SLACK, label,
          "%s; heap %u free before, %u after", known ? "refused" : "nothing known about it",
          (unsigned)before, (unsigned)after);
    shelve(name, false);
}

static void run(void *unused)
{
    tester = xTaskGetCurrentTaskHandle();
    panel_start();
    panel_backlight(96);
    memory("start");
    if (map_package() && prepare_card()) {
        memory("before the first open");
        convert("chapters.epub", false, true);
        convert("plain.txt", false, false);
        convert("novel.epub", true, false);
        paging();
        again();
        opens();
        if (!stuck)
            shelve("novel.epub", false);
        broken("cut zip", "cut.epub");
        broken("broken xml", "xml.epub");
        check(!elsewhere, "paths", "%d outside /books", elsewhere);
        close_app();
        clean_card();
    }
    memory("end");
    info("stack", "the test's own task: %u bytes unused",
         (unsigned)uxTaskGetStackHighWaterMark(NULL));
    printf("reader: done, %d failed\n", failed);
    vTaskDelete(NULL);
}

void app_main(void)
{
    redirect();
    /* Like the screens: on core 1, above the app. */
    xTaskCreatePinnedToCore(run, "test", 16384, NULL, PRIORITY, NULL, 1);
}
