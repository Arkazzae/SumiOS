#include "system/apps.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/lock.h>

#include "esp_cache.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mmu_map.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sumios/app.h"
#include "sumios/files.h"
#include "system/play.h"
#include "system/run.h"
#include "system/screen.h"
#include "system/services.h"

#include "files.h"

#define READ    (MMU_MEM_CAP_READ | MMU_MEM_CAP_8BIT | MMU_MEM_CAP_32BIT)
#define EXECUTE (MMU_MEM_CAP_EXEC | MMU_MEM_CAP_32BIT)
#define FORGET  (ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_DATA)

enum { SUBTYPE = 0x40, LINE = 64 };

static const char TAG[] = "apps";
static const esp_partition_t *partition;
static library_t library;
static catalog_t *const catalog = &library.catalog;
static uint16_t pages; /* Of the whole partition. */
static bool used_read;
static void *view;
static const os_package_t *mapped;
static _lock_t writing;
static void (*told)(const char *id, uint32_t done, uint32_t size);
static uint32_t copied; /* Bytes written by the last apps_open. */

/* Writing changes flash under the view, but not what the cache still holds of it. */
static void forget(uint32_t at, uint32_t size)
{
    uint32_t start = at & ~(LINE - 1u), end = (at + size + LINE - 1) & ~(LINE - 1u);
    esp_cache_msync((uint8_t *)view + start, end - start, FORGET);
}

static bool erase(uint32_t at, uint32_t size)
{
    play_forget((const uint8_t *)view + at, size);
    bool ok = esp_partition_erase_range(partition, at, size) == ESP_OK;
    forget(at, size);
    return ok;
}

/* Taking an app away writes over the start of its pages, so a list with pictures there stops. */
static bool write(uint32_t at, const void *data, uint32_t size)
{
    play_forget((const uint8_t *)view + at, size);
    bool ok = esp_partition_write(partition, at, data, size) == ESP_OK;
    forget(at, size);
    return ok;
}

/* A card on home may show a picture from the package. */
static void going(const os_package_t *p)
{
    screen_forget(p->id);
}

/* --- The folder on the card, through the same file layer as the apps' files --- */

static const char *root = "/apps";
static os_folder_t *listing;
static os_file_t *file;
static os_entry_t entry;
enum { FOLDER_MAX = 63 };
static char path[FOLDER_MAX + 1 + LIBRARY_NAME_MAX + 1]; /* The folder, then a file in it. */

static void stop_listing(void)
{
    if (listing)
        os_folder_close(listing);
    listing = NULL;
}

/* A card without the folder has an empty one. */
static bool folder(void)
{
    os_error_t why;
    stop_listing();
    listing = files_folder_open(root, &why);
    return listing || why == OS_NOT_FOUND;
}

static int next(library_file_t *f)
{
    if (!listing)
        return 0;
    int got = files_folder_next(listing, &entry);
    if (got <= 0) {
        stop_listing();
        return got;
    }
    *f = (library_file_t){entry.name, entry.size, entry.changed, entry.folder};
    return 1;
}

static bool open_file(const char *name)
{
    if ((size_t)snprintf(path, sizeof path, "%s/%s", root, name) >= sizeof path)
        return false;
    file = os_open(path, OS_READ);
    return file;
}

static uint32_t read_file(void *to, uint32_t size)
{
    return file ? (uint32_t)os_read(file, to, size) : 0;
}

static void close_file(void)
{
    if (file)
        os_close(file);
    file = NULL;
}

/* --- The library --- */

/* The order of use goes in the settings partition, which settings_load has started. */
static void read_used(void)
{
    nvs_handle_t store;
    size_t size = sizeof library.used;
    used_read = true;
    if (nvs_open_from_partition("settings", "apps", NVS_READONLY, &store) != ESP_OK)
        return;
    if (nvs_get_blob(store, "used", library.used, &size) != ESP_OK)
        memset(library.used, 0, sizeof library.used);
    nvs_close(store);
}

static void keep_used(void)
{
    nvs_handle_t store;
    if (!library.used_changed ||
        nvs_open_from_partition("settings", "apps", NVS_READWRITE, &store) != ESP_OK)
        return;
    if (nvs_set_blob(store, "used", library.used, sizeof library.used) == ESP_OK &&
        nvs_commit(store) == ESP_OK)
        library.used_changed = false;
    nvs_close(store);
}

/* Finds the apps again, from the whole partition. */
static void restart(void)
{
    catalog->pages = pages;
    library_start(&library);
}

/* Counts what a copy writes, for the log, and tells the owner. */
static void working(const char *id, uint32_t done, uint32_t size)
{
    if (id)
        copied = done;
    if (told)
        told(id, done, size);
}

void apps_start(void)
{
    partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, SUBTYPE, "apps");
    if (!partition) {
        ESP_LOGE(TAG, "no partition for apps");
        return;
    }
    ESP_ERROR_CHECK(
        esp_mmu_map(partition->address, partition->size, MMU_TARGET_FLASH0, READ, 0, &view));
    /* The data view of the app window shares its entries with the code view. */
    uint32_t start = (uint32_t)view, end = start + partition->size;
    assert(end <= OS_APP_DATA || start >= OS_APP_DATA + CATALOG_PAGES_MAX * OS_APP_PAGE);
    pages = (uint16_t)(partition->size / OS_APP_PAGE);
    assert(pages <= LIBRARY_PAGES_MAX);
    library =
        (library_t){.catalog = {.flash = view, .erase = erase, .write = write, .going = going},
                    .folder = folder,
                    .next = next,
                    .open = open_file,
                    .read = read_file,
                    .close = close_file,
                    .working = working,
                    .api_min = RUN_API_MIN,
                    .api_max = SUMIOS_API};
    restart();
    ESP_LOGI(TAG, "%d apps in %d pages at %p, %d listed, the shelf %s", catalog->count,
             catalog->pages, view, library_count(&library),
             library.waiting ? "waits for its page"
             : library.shelf ? "read"
                             : "empty");
}

void apps_folder(const char *path)
{
    assert(strlen(path) <= FOLDER_MAX);
    root = path;
}

bool apps_holds(const char *path)
{
    size_t n = strlen(root);
    return !strncasecmp(root, path, n) && (!path[n] || path[n] == '/');
}

const catalog_t *apps_catalog(void)
{
    return catalog;
}

const library_t *apps_library(void)
{
    return &library;
}

catalog_t *apps_writable(void)
{
    return catalog;
}

/* The view steps aside while an app is mapped, so nothing reads it meanwhile. */
void apps_lock(void)
{
    _lock_acquire(&writing);
}

void apps_unlock(void)
{
    _lock_release(&writing);
}

void apps_changed(void)
{
    apps_lock();
    restart();
    apps_unlock();
}

void apps_working(void (*working)(const char *id, uint32_t done, uint32_t size))
{
    told = working;
}

/* Memory for the work of the library, only while it works. */
static uint8_t *work_start(void)
{
    if (!used_read)
        read_used();
    library.table = (uint16_t)table_count();
    uint8_t *work = heap_caps_malloc(LIBRARY_WORK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    apps_lock();
    return work;
}

/* The library closes only what it opened: the card may be in use by another task, such as an
 * update read from it. Nothing names a file in the log. */
static void work_end(uint8_t *work)
{
    stop_listing();
    close_file();
    apps_unlock();
    heap_caps_free(work);
    keep_used();
    files_rest();
}

/* --- Reading the folder or a cover on a task of its own --- */

/* The screen may already have given the picture memory back when the card answers. */
typedef struct {
    library_cover_file_t file;
    int index;
    uint32_t generation;
    void (*done)(void);
    bool ok;
    uint8_t bytes[OS_COVER_BYTES];
} cover_t;

static cover_t *cover;
static atomic_bool cover_done;

/* Its memory, from apps_look_start until apps_look_end; `looked` says that the task is done. */
static uint8_t *look_work;
static atomic_bool looked;
static bool look_card;
static int64_t look_began, look_took;
static void (*look_done)(void);
static unsigned look_stack; /* Bytes of its stack it never used. */

enum { LOOK_STACK = 8192, LOOK_PRIORITY = 3, LOOK_CORE = 0 };

static void look_task(void *unused)
{
    (void)unused;
    look_card = library_look(&library, look_work);
    stop_listing();
    close_file();
    files_rest();
    look_took = esp_timer_get_time() - look_began;
    look_stack = (unsigned)uxTaskGetStackHighWaterMark(NULL);
    void (*done)(void) = look_done;
    atomic_store(&looked, true);
    done();
    vTaskDelete(NULL);
}

bool apps_look_start(void (*done)(void))
{
    if (!partition || look_work || cover)
        return false;
    if (!used_read)
        read_used();
    look_work = heap_caps_malloc(LIBRARY_WORK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!look_work)
        return false;
    look_began = esp_timer_get_time();
    apps_lock();
    library_look_start(&library, look_work);
    apps_unlock();
    atomic_store(&looked, false);
    look_done = done;
    if (xTaskCreatePinnedToCore(look_task, "look", LOOK_STACK, NULL, LOOK_PRIORITY, NULL,
                                LOOK_CORE) == pdPASS)
        return true;
    heap_caps_free(look_work);
    look_work = NULL;
    return false;
}

bool apps_looking(void)
{
    return look_work;
}

bool apps_look_done(void)
{
    return look_work && atomic_load(&looked);
}

void apps_look_wait(void)
{
    while (look_work && !atomic_load(&looked))
        vTaskDelay(1);
}

void apps_look_drop(void)
{
    apps_look_wait();
    heap_caps_free(look_work);
    look_work = NULL;
}

bool apps_look_end(bool *changed, bool *again)
{
    apps_look_wait();
    int64_t start = esp_timer_get_time();
    apps_lock();
    library.table = (uint16_t)table_count();
    library_shelf_t shelf = library_look_end(&library, look_work);
    apps_unlock();
    apps_look_drop();
    keep_used();
    *changed = shelf != LIBRARY_KEPT;
    *again = shelf == LIBRARY_AGAIN;
    int64_t here = (esp_timer_get_time() - start) / 1000;
    if (*again)
        ESP_LOGI(TAG, "a look at the card was not used, as the list changed meanwhile");
    else
        ESP_LOGI(TAG,
                 "card %s, %d listed in %lld ms here and %lld ms on the side, the shelf %s, %u "
                 "bytes of stack never used",
                 look_card ? "read" : "not read", library_count(&library), here, look_took / 1000,
                 shelf == LIBRARY_KEPT   ? "kept"
                 : shelf == LIBRARY_MADE ? "made"
                                         : "waits for its page",
                 look_stack);
    return look_card;
}

library_open_t apps_open(int i, int *index)
{
    if (!partition)
        return LIBRARY_GONE;
    /* An app in flash that the card does not replace opens without the card or the memory. */
    if (library_app(&library, i, "en").flash) {
        if (!used_read)
            read_used();
        library.table = (uint16_t)table_count();
        return library_open(&library, i, NULL, index);
    }
    /* A read in the background uses the same handles. */
    apps_cover_drop();
    apps_look_wait();
    int64_t start = esp_timer_get_time();
    copied = 0;
    uint8_t *work = work_start();
    library_open_t why = work ? library_open(&library, i, work, index) : LIBRARY_FULL;
    work_end(work);
    ESP_LOGI(TAG, "from the card: %d, %lu bytes copied in %lld ms", why, (unsigned long)copied,
             (esp_timer_get_time() - start) / 1000);
    return why;
}

static void cover_task(void *arg)
{
    cover_t *job = arg;
    void (*done)(void) = job->done;
    int64_t start = esp_timer_get_time();
    job->ok = library_read_cover(&library, &job->file, job->bytes);
    files_rest();
    ESP_LOGI(TAG, "a cover from the card %s in %lld ms", job->ok ? "read" : "not read",
             (esp_timer_get_time() - start) / 1000);
    atomic_store(&cover_done, true);
    done();
    vTaskDelete(NULL);
}

void apps_cover_start(int i, void (*done)(void))
{
    library_cover_file_t file;
    if (!partition || cover || look_work || !library_cover_file(&library, i, &file))
        return;
    cover = heap_caps_malloc(sizeof *cover, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!cover)
        return;
    cover->file = file;
    cover->index = i;
    cover->generation = library.generation;
    cover->done = done;
    atomic_store(&cover_done, false);
    if (xTaskCreatePinnedToCore(cover_task, "cover", LOOK_STACK, cover, LOOK_PRIORITY, NULL,
                                LOOK_CORE) != pdPASS) {
        heap_caps_free(cover);
        cover = NULL;
    }
}

void apps_cover_drop(void)
{
    if (!cover)
        return;
    while (!atomic_load(&cover_done))
        vTaskDelay(1);
    heap_caps_free(cover);
    cover = NULL;
}

bool apps_cover_busy(void (*show)(int i, const uint8_t *cover))
{
    if (!cover)
        return false;
    if (!atomic_load(&cover_done))
        return true;
    if (cover->ok && cover->generation == library.generation)
        show(cover->index, cover->bytes);
    apps_cover_drop();
    return false;
}

void apps_keep(void)
{
    keep_used();
}

int apps_install(const void *package, uint32_t size, const char **why)
{
    if (!partition) {
        *why = "there is no partition for apps";
        return -1;
    }
    apps_lock();
    int i = catalog_install(catalog, package, size, why);
    restart();
    apps_unlock();
    return i < 0 ? -1 : catalog_find(catalog, ((const os_package_t *)package)->id);
}

void apps_map(int i)
{
    uint32_t page = catalog->first[i];
    uint32_t size = (catalog_app(catalog, i)->size + OS_APP_PAGE - 1) & ~(OS_APP_PAGE - 1u);
    void *at;
    /* The driver refuses to map pages again inside a mapping that encloses them, but lets a new
     * mapping overlap older ones. So the view of the partition steps aside and comes back to the
     * same addresses. */
    apps_lock();
    ESP_ERROR_CHECK(esp_mmu_unmap(view));
    ESP_ERROR_CHECK(esp_mmu_map_virt(OS_APP_CODE, partition->address + page * OS_APP_PAGE, size,
                                     MMU_TARGET_FLASH0, EXECUTE, 0, &at));
    ESP_ERROR_CHECK(esp_mmu_map_virt((uint32_t)view, partition->address, partition->size,
                                     MMU_TARGET_FLASH0, READ, ESP_MMU_MMAP_FLAG_PADDR_SHARED, &at));
    apps_unlock();
    /* Mapping clears the cache for code only. */
    esp_cache_msync((void *)OS_APP_DATA, size, FORGET);
    mapped = catalog_app(catalog, i);
}

void apps_unmap(void)
{
    ESP_ERROR_CHECK(esp_mmu_unmap((void *)OS_APP_CODE));
    mapped = NULL;
}

const os_package_t *apps_mapped(void)
{
    return mapped;
}
