#include "system/apps.h"

#include <sys/lock.h>

#include "esp_cache.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_mmu_map.h"
#include "esp_partition.h"
#include "system/play.h"
#include "system/screen.h"

#define READ    (MMU_MEM_CAP_READ | MMU_MEM_CAP_8BIT | MMU_MEM_CAP_32BIT)
#define EXECUTE (MMU_MEM_CAP_EXEC | MMU_MEM_CAP_32BIT)
#define FORGET  (ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_DATA)

enum { SUBTYPE = 0x40, LINE = 64 };

static const char TAG[] = "apps";
static const esp_partition_t *partition;
static catalog_t catalog;
static void *view;
static const os_package_t *mapped;
static _lock_t writing;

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
    catalog = (catalog_t){.flash = view,
                          /* The last page is kept for the list of the apps on the card. */
                          .pages = (uint16_t)(partition->size / OS_APP_PAGE - 1),
                          .erase = erase,
                          .write = write,
                          .going = going};
    catalog_scan(&catalog);
    ESP_LOGI(TAG, "%d apps in %d pages at %p", catalog.count, catalog.pages, view);
}

const catalog_t *apps_catalog(void)
{
    return &catalog;
}

catalog_t *apps_writable(void)
{
    return &catalog;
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

int apps_install(const void *package, uint32_t size, const char **why)
{
    if (!partition) {
        *why = "there is no partition for apps";
        return -1;
    }
    return catalog_install(&catalog, package, size, why);
}

void apps_map(int i)
{
    uint32_t page = catalog.first[i];
    uint32_t size = (catalog_app(&catalog, i)->size + OS_APP_PAGE - 1) & ~(OS_APP_PAGE - 1u);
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
    mapped = catalog_app(&catalog, i);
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
