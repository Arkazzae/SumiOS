/* Integration test for the A/B decision, including NVS, the first frame and
 * the second timer. Only the platform and the bootloader are simulated. */
#include "ota_device.h"
#define TAG slots_tag
#include "../components/system/src/slots.c"
#undef TAG
#include "../components/system/src/update.c"

enum { IMAGE = 2 * UPDATE_SECTOR + 37 };
static uint8_t package[UPDATE_HEADER + UPDATE_TEXT_MAX + UPDATE_SIGNATURE + CAPACITY];
static uint8_t *image;
static size_t length, body;
static uint8_t charge;
static settings_t settings;
static download_result_t result;
static int holds;
static bool directory;
static size_t position;
static char announced[32], notes_out[NOTES_MAX];

static void advance(int64_t us)
{
    sim_now += us;
    if (sim_due && sim_now >= sim_due) {
        sim_due = 0;
        timer(NULL);
    }
}

uint8_t battery_percent(void) { return charge; }
void play_stop(void) {}
bool store_busy(void) { return false; }
bool vpn_busy(void) { return false; }
const settings_t *settings_current(void) { return &settings; }
void wifi_hold(void) { holds++; }
void wifi_release(void) { holds--; }

bool wifi_facts(wifi_facts_t *out)
{
    out->state = RADIO_ONLINE;
    out->synced = SUMIOS_BUILT;
    return true;
}

os_folder_t *os_folder_open(const char *path)
{
    CHECK(!strcmp(path, "/"));
    directory = true;
    return settings.wifi ? NULL : (os_folder_t *)(void *)&directory;
}

bool os_folder_next(os_folder_t *f, os_entry_t *entry)
{
    CHECK(f);
    if (!directory)
        return false;
    directory = false;
    *entry = (os_entry_t){.name = "sumios-2.0.0.update", .size = length};
    return true;
}

void os_folder_close(os_folder_t *f) { CHECK(f); }

os_file_t *os_open(const char *path, os_mode_t mode)
{
    CHECK(!strcmp(path, "/sumios-2.0.0.update") && mode == OS_READ);
    position = 0;
    return (os_file_t *)(void *)&position;
}

size_t os_read(os_file_t *f, void *out, size_t size)
{
    CHECK(f);
    size_t n = length - position < size ? length - position : size;
    memcpy(out, package + position, n);
    position += n;
    return n;
}

bool os_close(os_file_t *f) { return f != NULL; }

download_result_t download(const char *url, uint32_t limit, uint32_t seconds,
                           download_piece_t *piece, void *arg)
{
    CHECK(settings.wifi && holds == 1 && seconds);
    uint8_t *sig = image - UPDATE_SIGNATURE;
    uint8_t *text = package + UPDATE_HEADER;
    if (strstr(url, ".json")) {
        bool signature = strstr(url, ".sig") != NULL;
        return piece(arg, signature ? sig : text, signature ? UPDATE_SIGNATURE : (size_t)(sig - text))
                   ? DOWNLOAD_DONE : DOWNLOAD_STOPPED;
    }
    CHECK(!strcmp(url, "https://example.org/image") && limit == IMAGE);
    for (size_t at = 0; at < body;) {
        size_t n = body - at < 1301 ? body - at : 1301;
        if (!piece(arg, image + at, n))
            return DOWNLOAD_STOPPED;
        at += n;
    }
    return result;
}

static void prepare(const char *v, uint32_t size, uint8_t fill)
{
    uint8_t bytes[CAPACITY], digest[32];
    memset(bytes, fill, size);
    bytes[0] = 0xe9;
    memcpy(bytes + 0x20, "\x32\x54\xcd\xab", 4);
    strcpy((char *)bytes + 0x30, v);
    uint32_t crc = catalog_crc(0, bytes, size);
    size_t used;
    psa_hash_finish(&crc, digest, sizeof digest, &used);
    char sha[65];
    for (int i = 0; i < 32; i++)
        snprintf(sha + 2 * i, 3, "%02x", digest[i]);
    memcpy(package, "SUMIOSUP\1\0\0\0", 12);
    uint8_t *text = package + UPDATE_HEADER;
    int n = snprintf((char *)text, UPDATE_TEXT_MAX,
                     "{\"format\":1,\"board\":\"cardputer-adv\",\"version\":\"%s\","
                     "\"api_min\":1,\"api_max\":4,\"url\":\"https://example.org/image\","
                     "\"expires\":1800000000,\"notes\":[\"Test\"],\"size\":%u,\"sha256\":\"%s\"}",
                     v, (unsigned)size, sha);
    const uint32_t parts[] = {(uint32_t)n, UPDATE_SIGNATURE, size};
    for (int i = 0; i < 12; i++)
        package[12 + i] = (uint8_t)(parts[i / 4] >> (8 * (i % 4)));
    uint8_t *sig = text + n;
    sig[0] = 1;
    sig[1] = 0;
    crc = catalog_crc(0, text, n);
    psa_hash_finish(&crc, sig + 2, 32, &used);
    image = sig + UPDATE_SIGNATURE;
    memcpy(image, bytes, size);
    body = size;
    length = image - package + body;
}

/* Model the bootloader's rollback before starting either real firmware timer. */
static void boot(esp_reset_reason_t reset)
{
    sim_cut = operations = sim_now = sim_due = 0;
    timer = NULL;
    news = UPDATE_NEWS_NONE;
    news_notes[0] = 0;
    stop = busy = false;
    facts = (link_update_t){0};
    sim_reason = reset;
    if (banks[selected].state == ESP_OTA_IMG_PENDING_VERIFY) {
        banks[selected].state = ESP_OTA_IMG_ABORTED;
        selected = 1 - selected;
    }
    sim_running = selected;
    if (banks[sim_running].state == ESP_OTA_IMG_NEW)
        banks[sim_running].state = ESP_OTA_IMG_PENDING_VERIFY;
    memcpy(description.version, banks[sim_running].bytes + 0x30, sizeof description.version);
    slots_start();
    update_start(NULL);
}

static update_news_t message(void)
{
    return update_news(announced, notes_out, sizeof notes_out);
}

static void fresh(bool network)
{
    memset(&nv, 0, sizeof nv);
    banks[0] = (esp_partition_t){.size = CAPACITY, .label = "A", .state = ESP_OTA_IMG_VALID};
    banks[1] = (esp_partition_t){.size = CAPACITY, .label = "B"};
    strcpy((char *)banks[0].bytes + 0x30, "1.0.0");
    settings.wifi = network;
    selected = state_error = erases = sim_checked = restart_count = choices = holds = 0;
    stop_last = fail_choose = fail_commit = fail_confirm = same_slot = false;
    fail_open = fail_pending = false;
    charge = BATTERY_MIN;
    result = DOWNLOAD_DONE;
    boot(ESP_RST_POWERON);
    prepare("2.0.0", IMAGE, 0x5a);
    update_look();
    CHECK_EQ(facts.state, LINK_UPDATE_FOUND);
    CHECK_EQ(facts.card, !network);
    CHECK_EQ(holds, 0);
    CHECK_EQ(erases, 0);
}

static void refused(void)
{
    update_install();
    CHECK_EQ(facts.state, LINK_UPDATE_FAILED);
    CHECK_EQ(selected, 0);
    CHECK_EQ(restart_count, 0);
    CHECK_EQ(holds, 0);
    CHECK(!nv.pending[0]);
}

static void broken(void)
{
    for (int net = 0; net <= 1; net++) {
        const size_t sizes[] = {0, 1, UPDATE_HEAD - 1, UPDATE_SECTOR, IMAGE - 1, IMAGE + 1};
        for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
            fresh(net);
            body = sizes[i];
            length = image - package + body;
            refused();
        }
        fresh(net);
        image[IMAGE - 1] ^= 1;
        refused();
        fresh(net);
        stop_last = true;
        refused();
        fresh(net);
        charge--;
        refused();
        CHECK_EQ(erases, 0);
        fresh(net);
        same_slot = true;
        refused();
        CHECK_EQ(erases, 0);
        fresh(net);
        banks[1].size = 2 * UPDATE_SECTOR;
        refused();
        CHECK_EQ(facts.why, LINK_UPDATE_TOO_LARGE);
        CHECK_EQ(erases, 0);
        fresh(net);
        fail_choose = true;
        refused();
        CHECK_EQ(choices, 1);
        fresh(net);
        fail_commit = true;
        refused();
        CHECK_EQ(choices, 0);
    }
    /* Another signed card file at the same path cannot replace the offer. */
    fresh(false);
    prepare("2.0.1", IMAGE, 0x5a);
    refused();
    CHECK_EQ(erases, 0);
    fresh(false);
    prepare("2.0.0", IMAGE + 1, 0x5a);
    refused();
    CHECK_EQ(erases, 0);
    fresh(false);
    prepare("2.0.0", IMAGE, 0x5b);
    refused();
    CHECK_EQ(erases, 0);
    fresh(true);
    body = 0;
    result = DOWNLOAD_STOPPED;
    refused();
    fresh(true);
    result = DOWNLOAD_TIMEOUT;
    refused();
}

/* Lose power partway through and after each erase/write, during readback,
 * between each NVS write and immediately after choosing the next slot. */
static void lose_power(void)
{
    if (!setjmp(power)) {
        update_install();
        CHECK(false);
    }
}

static void cuts(bool network)
{
    fresh(network);
    update_install();
    int total = operations;
    CHECK(total > 15 && restart_count == 1);
    for (int i = 1; i <= total; i++) {
        fresh(network);
        esp_partition_t previous = banks[0];
        sim_cut = i;
        lose_power();
        CHECK(!memcmp(&previous, &banks[0], sizeof previous));
        CHECK_EQ(selected, i == total);
        if (selected) {
            CHECK_EQ(sim_checked, IMAGE);
            CHECK(!memcmp(image, banks[1].bytes, IMAGE));
        }
        boot(ESP_RST_POWERON);
        CHECK_EQ(message(), UPDATE_NEWS_NONE);
        CHECK_EQ(slots_on_trial(), i == total);
        if (!sim_running)
            CHECK(!nv.pending[0]);
    }
}

static void trial(bool network)
{
    fresh(network);
    update_install();
    CHECK_EQ(facts.state, LINK_UPDATE_RESTARTING);
    CHECK_EQ(restart_count, 1);
    boot(ESP_RST_SW);
    CHECK(slots_on_trial());
    advance(19999999);
    CHECK_EQ(restart_count, 1);
    slots_confirm();
    advance(19999999);
    CHECK_EQ(message(), UPDATE_NEWS_NONE);
    CHECK(slots_on_trial() && nv.pending[0]);
    advance(1);
    CHECK(!slots_on_trial());
    CHECK_EQ(message(), UPDATE_NEWS_DONE);
    CHECK(!strcmp(announced, "2.0.0") && !strcmp(notes_out, "Test."));
    CHECK(!nv.pending[0] && !nv.notes[0]);
    CHECK_EQ(message(), UPDATE_NEWS_NONE);
    boot(ESP_RST_SW);
    CHECK_EQ(sim_running, 1);
    CHECK_EQ(message(), UPDATE_NEWS_NONE);
}

static void rollback(void)
{
    fresh(false);
    update_install();
    boot(ESP_RST_SW);
    advance(20000000);
    CHECK_EQ(restart_count, 2);
    boot(ESP_RST_SW);
    CHECK_EQ(sim_running, 0);
    CHECK_EQ(message(), UPDATE_NEWS_FAILED);
    CHECK(!strcmp(nv.failed, "2.0.0"));
    update_look();
    CHECK(facts.failed);

    fresh(true);
    for (int i = 0; i < 2; i++) {
        update_install();
        boot(ESP_RST_SW);
        slots_confirm();
        advance(19000000);
        boot(ESP_RST_POWERON);
        CHECK_EQ(sim_running, 0);
        CHECK_EQ(message(), i ? UPDATE_NEWS_FAILED : UPDATE_NEWS_LOST_POWER);
        CHECK_EQ(message(), UPDATE_NEWS_NONE);
        update_look();
        CHECK_EQ(facts.failed, i);
    }

    fresh(false);
    update_install();
    boot(ESP_RST_SW);
    slots_confirm();
    fail_confirm = true;
    if (!setjmp(power)) {
        advance(20000000);
        CHECK(false);
    }
    CHECK_EQ(message(), UPDATE_NEWS_NONE);
    boot(ESP_RST_PANIC);
    CHECK_EQ(message(), UPDATE_NEWS_FAILED);
    CHECK_EQ(sim_running, 0);
}

static void uncertain(void)
{
    /* A missing record is different from a failed read. Never erase even
     * the inactive partition when we already know we cannot choose it. */
    for (int i = 0; i < 5; i++) {
        fresh(true);
        fail_open = i == 0 || i == 1;
        fail_pending = i == 2;
        if (i == 1 || i == 3)
            state_error = ESP_ERR_NOT_SUPPORTED;
        if (i == 4)
            state_error = ESP_ERR_INVALID_ARG;
        boot(ESP_RST_POWERON);
        update_look();
        refused();
        CHECK_EQ(erases, 0);
        CHECK_EQ(choices, 0);
    }
    /* A fresh full installation can have no OTA state at all. */
    fresh(false);
    state_error = ESP_ERR_NOT_FOUND;
    boot(ESP_RST_POWERON);
    CHECK(!slots_on_trial());
    update_look();
    update_install();
    CHECK_EQ(selected, 1);
    CHECK_EQ(restart_count, 1);
    /* If there is a pending OTA for exactly this image, the same error
     * cannot stand in for confirmation. Never overwrite the backup. */
    const int errors[] = {ESP_ERR_NOT_FOUND, ESP_ERR_INVALID_ARG, ESP_ERR_NOT_SUPPORTED, ESP_OK};
    for (size_t i = 0; i < sizeof errors / sizeof *errors; i++) {
        state_error = errors[i];
        banks[1].state = state_error == ESP_OK ? ESP_OTA_IMG_UNDEFINED : ESP_OTA_IMG_NEW;
        boot(ESP_RST_SW);
        CHECK_EQ(message(), UPDATE_NEWS_NONE);
        CHECK(nv.pending[0]);
        prepare("3.0.0", IMAGE, 0x66);
        update_look();
        CHECK_EQ(facts.state, LINK_UPDATE_FOUND);
        int before = erases;
        update_install();
        CHECK_EQ(facts.state, LINK_UPDATE_FAILED);
        CHECK_EQ(erases, before);
        CHECK_EQ(restart_count, 1);
    }
    /* Reset after keeping B but before displaying the news. */
    banks[1].state = ESP_OTA_IMG_VALID;
    boot(ESP_RST_POWERON);
    CHECK_EQ(message(), UPDATE_NEWS_DONE);
    CHECK_EQ(message(), UPDATE_NEWS_NONE);
    update_look();
    update_install();
    CHECK_EQ(selected, 0);
    CHECK_EQ(restart_count, 2);
}

int main(void)
{
    broken();
    cuts(false);
    cuts(true);
    trial(false);
    trial(true);
    rollback();
    uncertain();
    TEST_END();
}
