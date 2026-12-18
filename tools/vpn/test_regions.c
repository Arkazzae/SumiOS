/* Compile the generated map reader and the actual packet filter against synthetic data. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cJSON.h>
#include "ml_filter.h"
#include "model.h"

typedef struct {
    ml_derp_region_t derp_regions[ML_MAX_DERP_REGIONS];
    uint8_t derp_region_count, vpn_ip6[16];
    uint32_t vpn_ip;
    bool has_vpn_ip6;
    struct { bool streaming_map_fetch; } config;
} microlink_t;

static bool no_stage;
static unsigned attempts, fail_at;
static size_t live, peak;

static void *ml_psram_calloc(size_t count, size_t size)
{
    return no_stage ? NULL : calloc(count, size);
}

static void *allocate(size_t n)
{
    if (++attempts == fail_at)
        return NULL;
    size_t *p = malloc(n + sizeof(max_align_t));
    assert(p);
    *p = n;
    live += n;
    if (live > peak)
        peak = live;
    return (char *)p + sizeof(max_align_t);
}

static void release(void *raw)
{
    if (raw) {
        size_t *p = (size_t *)((char *)raw - sizeof(max_align_t));
        assert(live >= *p);
        live -= *p;
        free(p);
    }
}

#define ESP_LOGD(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define log_map_health(...) ((void)0)
#define addresses_ip6(...) false
#define ml_wg_mgr_wake(...) ((void)0)
#define parse_peers_from_map_response(...) ((void)0)
#include "parser.h"

static bool permits_test_packet(void)
{
    /* Synthetic IPv4 UDP datagram. Nothing is sent to a socket. */
    const uint8_t packet[28] = {0x45, 0, 0, 28, 0, 0, 0, 0, 64, 17, 0, 0,
                                192, 0, 2, 1, 192, 0, 2, 2, 0, 42, 0, 53, 0, 8};
    return ml_filter_check_inbound(packet, sizeof packet, 0);
}

static unsigned rules(void)
{
    ml_filter_stats_t stats;
    ml_filter_get_stats(&stats);
    return stats.rules;
}

static void message(microlink_t *ml, const char *json, bool expected)
{
    assert(lp_handle_message(ml, json, strlen(json)) == expected);
}

int main(void)
{
    char input[65537] = {0};
    size_t n = fread(input, 1, sizeof input - 1, stdin);
    microlink_t ml = {.config.streaming_map_fetch = true};
    cJSON_Hooks hooks = {allocate, release};
    cJSON_InitHooks(&hooks);
    ml_filter_init(ML_FILTER_MODE_ENFORCE);
    ml_filter_set_local(0xc0000202, NULL, 0);
    assert(!permits_test_packet());

    cJSON *full = cJSON_ParseWithLength(input, n);
    assert(full);
    size_t original = peak;
    cJSON *derp = cJSON_GetObjectItem(full, "DERPMap");
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(derp, "Regions")) == 32);
    cJSON_Delete(full);
    assert(!live);
    peak = attempts = 0;
    cJSON *map = read_control_map(&ml, input, n);
    unsigned allocations = attempts;
    assert(map && peak < original / 4);
    assert(ml.derp_region_count == 32 && ml.derp_regions[31].region_id == 32);
    assert(!strcmp(ml.derp_regions[31].nodes[0].hostname, "node32-0.example.test"));
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(map, "Peers")) == 3);
    derp = cJSON_GetObjectItem(cJSON_GetObjectItem(map, "Other"), "DERPMap");
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(derp, "Regions")) == 1);
    assert(ml_filter_update_from_map(map) && rules() == 1);
    assert(permits_test_packet());
    cJSON_Delete(map);
    assert(!live);

    ml.derp_region_count = 1;
    ml.derp_regions[0].region_id = 99;
    microlink_t before = ml;
    assert(!read_control_map(&ml, input, n - 2));
    assert(!memcmp(&before, &ml, sizeof ml) && rules() == 1 && !live);
    no_stage = true;
    assert(!read_control_map(&ml, input, n));
    cJSON_Delete(read_control_map(NULL, input, n));
    no_stage = false;
    assert(!memcmp(&before, &ml, sizeof ml) && !live);
    for (fail_at = 1; fail_at <= allocations; fail_at++) {
        attempts = 0;
        assert(!read_control_map(&ml, input, n));
        assert(!memcmp(&before, &ml, sizeof ml) && !live);
    }
    fail_at = 0;
    message(&ml, "{\"KeepAlive\":true}", true);
    assert(rules() == 1 && !memcmp(&before, &ml, sizeof ml));
    message(&ml, "{\"DERPMap\":{\"Regions\":{\"3\":{\"RegionID\":3}}},\"PacketFilters\":{\"*\":null}}", true);
    assert(ml.derp_regions[0].region_id == 3 && !rules());
    message(&ml, input, true);
    assert(rules() == 1);
    message(&ml, "{\"DERPMap\":{\"Regions\":{}},\"PacketFilter\":[", false);
    assert(!rules() && ml.derp_region_count == 32 && !permits_test_packet());
    message(&ml, "{\"DERPMap\":{},\"derpMap\":{}}", false);
    message(&ml, "{\"DERPMap\":{\"Regions\":{\"1\":null}}}", false);
    assert(ml.derp_region_count == 32);
    message(&ml, "{\"DERPMap\":{\"Regions\":{}}}", true);
    assert(!ml.derp_region_count);
    ml_filter_reset();
    assert(!live);
    return 0;
}
