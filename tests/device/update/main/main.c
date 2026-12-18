/* System updates from the card, on the device. run.py reads the result lines: "ok" and "FAIL".
 *
 * The installer runs from slot A and installs into slot B. run.py leaves the update files in slot
 * B, and the installer first copies them to /sumios-test on the card, which must not exist before
 * and is removed at the end. Each case has a folder of its own. A good update starts, says so and
 * goes back to slot A; one that crashes on trial comes back to slot A, which must remember it.
 * Restarts in between are counted in the settings, under "update-test".
 *
 * Built as "release", the installer takes one real update instead, signed with the daily key and
 * trusted by the keys in the source alone. It starts from slot B, and run.py writes the installer
 * back to remove what is left. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "board/battery.h"
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "radio/radio.h"
#include "sumios/files.h"
#include "system/settings.h"
#include "system/slots.h"
#include "system/update.h"

#define ROOT "/sumios-test"

enum { COPY, CRASH, REMEMBERED, RELEASED };

static int failed;
static nvs_handle_t steps;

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

/* Waits until the update is no longer looked for or written. */
static link_update_t settle(void)
{
    static link_update_t u;
    for (int i = 0; i < 1200; i++) {
        update_facts(&u);
        if (u.state != LINK_UPDATE_LOOKING && u.state != LINK_UPDATE_INSTALLING)
            break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    vTaskDelay(pdMS_TO_TICKS(500)); /* Until the job has ended and another can start. */
    return u;
}

static void look_in(const char *name)
{
    static char folder[48];
    snprintf(folder, sizeof folder, ROOT "/%s", name);
    update_folder(folder);
    update_look();
    vTaskDelay(pdMS_TO_TICKS(50));
}

static void next(int step)
{
    nvs_set_u8(steps, "step", (uint8_t)step);
    nvs_commit(steps);
}

/* The files run.py left at the start of slot B: "UPDTEST1", a count, then for each a name of 48
 * bytes, a size and the bytes. */
static bool copy_files(void)
{
    const esp_partition_t *b = esp_ota_get_next_update_partition(NULL);
    static uint8_t piece[4096];
    char head[12], name[48], path[80];
    uint32_t at = sizeof head, count, size;
    esp_partition_read(b, 0, head, sizeof head);
    memcpy(&count, head + 8, 4);
    if (!check(!memcmp(head, "UPDTEST1", 8) && count < 16, "files", "%lu in slot B",
               (unsigned long)count))
        return false;
    /* A folder left on the card belongs to someone else. Never write into it or clean it up. */
    if (!check(os_make_folder(ROOT), "files", "create " ROOT))
        return false;
    for (uint32_t i = 0; i < count; i++) {
        esp_partition_read(b, at, name, sizeof name);
        esp_partition_read(b, at + sizeof name, &size, 4);
        at += sizeof name + 4;
        name[sizeof name - 1] = 0;
        char *slash = strchr(name, '/');
        if (!slash)
            break;
        snprintf(path, sizeof path, ROOT "/%.*s", (int)(slash - name), name);
        os_make_folder(path);
        snprintf(path, sizeof path, ROOT "/%s", name);
        os_file_t *f = os_open(path, OS_WRITE);
        bool ok = f != NULL;
        for (uint32_t done = 0; ok && done < size; done += sizeof piece) {
            uint32_t n = size - done < sizeof piece ? size - done : sizeof piece;
            ok = esp_partition_read(b, at + done, piece, n) == ESP_OK && os_write(f, piece, n);
        }
        ok = f && os_close(f) && ok;
        check(ok, "files", "%s, %lu bytes", name, (unsigned long)size);
        at += size;
    }
    return true;
}

static void remove_all(void)
{
    static os_entry_t entry, inner;
    char path[80], file[160];
    os_folder_t *top = os_folder_open(ROOT);
    while (top && os_folder_next(top, &entry)) {
        snprintf(path, sizeof path, ROOT "/%.48s", entry.name);
        os_folder_t *in = os_folder_open(path);
        while (in && os_folder_next(in, &inner)) {
            snprintf(file, sizeof file, "%s/%.64s", path, inner.name);
            os_remove(file);
        }
        if (in)
            os_folder_close(in);
        os_remove(path);
    }
    if (top)
        os_folder_close(top);
    check(os_remove(ROOT), "files", "removed " ROOT);
}

/* A file that is refused as soon as it is looked at. */
static void refused(const char *name, link_update_why_t why)
{
    look_in(name);
    link_update_t u = settle();
    check(u.state == LINK_UPDATE_FAILED && u.why == why, name, "state %d, why %d", u.state, u.why);
}

/* A file that is found, then fails while it is written or checked. */
static void broken(const char *name)
{
    look_in(name);
    link_update_t u = settle();
    if (!check(u.state == LINK_UPDATE_FOUND, name, "found %s", u.version))
        return;
    update_install();
    vTaskDelay(pdMS_TO_TICKS(50));
    u = settle();
    check(u.state == LINK_UPDATE_FAILED && u.why == LINK_UPDATE_DAMAGED, name, "state %d, why %d",
          u.state, u.why);
}

/* Found, written and chosen: the device restarts into it, and the step after it goes on. False
 * when it did not get that far. */
static bool installed(const char *name, int after)
{
    look_in(name);
    link_update_t u = settle();
    if (!check(u.state == LINK_UPDATE_FOUND, name, "found %s", u.version))
        return false;
    next(after);
    update_install();
    vTaskDelay(pdMS_TO_TICKS(50));
    u = settle();
    check(u.state == LINK_UPDATE_RESTARTING, name, "state %d, why %d", u.state, u.why);
    if (u.state == LINK_UPDATE_RESTARTING)
        vTaskDelay(portMAX_DELAY);
    return false;
}

/* Leaves nothing behind: no files, no records of updates and no step. */
static void finish(void)
{
    remove_all();
    nvs_handle_t update;
    if (nvs_open_from_partition("settings", "update", NVS_READWRITE, &update) == ESP_OK) {
        nvs_erase_all(update);
        nvs_commit(update);
        nvs_close(update);
    }
    nvs_erase_all(steps);
    nvs_commit(steps);
    printf("update: done, %d failed\n", failed);
}

/* The step this start is at. Files left in slot B mean a new run, whatever an earlier one that was
 * cut off left. */
static uint8_t step_now(void)
{
    uint8_t step = COPY;
    nvs_open_from_partition("settings", "update-test", NVS_READWRITE, &steps);
    nvs_get_u8(steps, "step", &step);
    char head[8];
    esp_partition_read(esp_ota_get_next_update_partition(NULL), 0, head, sizeof head);
    if (!memcmp(head, "UPDTEST1", 8))
        step = COPY;
    printf("update: step %d\n", step);
    return step;
}

__attribute__((unused)) static void installer(void)
{
    switch (step_now()) {
    case COPY:
        if (!copy_files())
            return;
        refused("signature", LINK_UPDATE_UNTRUSTED);
        refused("board", LINK_UPDATE_OTHER_BOARD);
        broken("hash");
        broken("cut");
        installed("good", CRASH);
        break;
    case CRASH:
        installed("crash", REMEMBERED);
        break;
    case REMEMBERED: {
        char version[LINK_VERSION_MAX + 1], notes[64];
        update_news_t n = update_news(version, notes, sizeof notes);
        check(n == UPDATE_NEWS_FAILED && !strcmp(version, "99.0.1"), "crash", "news %d for %s", n,
              version);
        look_in("crash");
        link_update_t u = settle();
        check(u.state == LINK_UPDATE_FOUND && u.failed, "remembered", "found %s, failed %d",
              u.version, u.failed);
        break;
    }
    default:
        break;
    }
    finish();
}

/* A release from GitHub: found, written and started. run.py starts this again once the release has
 * kept itself. */
__attribute__((unused)) static void release(void)
{
    if (step_now() == COPY) {
        if (!copy_files())
            return;
        installed("release", RELEASED);
    }
    finish();
}

/* Online with the stored network: the channel answers, and with nothing published says so. */
__attribute__((unused)) static void network(void)
{
    static settings_t s;
    settings_load(&s);
    radio_start(&(radio_config_t){.wifi = true, .clock = true, .keep = true});
    wifi_facts_t w = {0};
    for (int i = 0; i < 300 && w.state != RADIO_ONLINE; i++) {
        wifi_facts(&w);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (check(w.state == RADIO_ONLINE, "network", "online"))
        update_look();
    vTaskDelay(pdMS_TO_TICKS(50));
    link_update_t u = settle();
    check(u.state == LINK_UPDATE_NEWEST || u.state == LINK_UPDATE_FOUND, "network",
          "state %d, why %d, version %s", u.state, u.why, u.version);
    printf("update: done, %d failed\n", failed);
}

/* The update that starts: it waits for its trial to end, says what it was told, and goes back. */
__attribute__((unused)) static void good(void)
{
    char version[LINK_VERSION_MAX + 1], notes[96];
    update_news_t n = update_news(version, notes, sizeof notes);
    check(n == UPDATE_NEWS_DONE && !strcmp(version, esp_app_get_description()->version), "good",
          "news %d, %s: %s", n, version, notes);
    check(update_news(version, notes, sizeof notes) == UPDATE_NEWS_NONE, "good", "said once");
    ESP_ERROR_CHECK(esp_ota_set_boot_partition(esp_ota_get_next_update_partition(NULL)));
    esp_restart();
}

void app_main(void)
{
    slots_start();
#if !BEHAVIOUR_crash
    /* Whatever starts on trial is kept first: an update cannot be installed from a trial, and
     * a system kept from one can go back to slot A. */
    slots_confirm();
    while (slots_on_trial())
        vTaskDelay(pdMS_TO_TICKS(100));
#endif
    nvs_flash_init_partition("settings");
    battery_start();
    update_start(NULL);
#if BEHAVIOUR_good
    good();
#elif BEHAVIOUR_crash
    __asm__ volatile("ill");
#elif BEHAVIOUR_network
    network();
#elif BEHAVIOUR_release
    radio_start(&(radio_config_t){0});
    release();
#else
    /* With Wi-Fi off in the settings, updates are looked for only on the card. */
    radio_start(&(radio_config_t){0});
    installer();
#endif
}
