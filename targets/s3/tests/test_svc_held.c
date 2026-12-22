/* What the weather service does while the task pool is held for the arena
 * (../arena.h): it hears that there is no network before it takes a block of
 * the heap, which lies under the arena. Then once more with the pool free.
 * The service, the heap and the pool are the real ones. */
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "../svc/room.h"
#include "../svc/tasks.h"

void *svc_test_malloc(size_t size);
void svc_test_free(void *p);
#define malloc svc_test_malloc
#define free svc_test_free
#include "../svc/system.c"
#include "../../../components/system/src/weather.c"

/* ---- Stand-ins ---- */

static _Alignas(16) uint8_t stacks[SVC_ROOM_STACKS][SVC_TASK_STACK];
static bool allowed = true;
static unsigned downloads, holds;

uint8_t *svc_room_stack(unsigned index) { return stacks[index]; }
void *svc_room_lease(const s3_fiber_t *holder, size_t size)
{
    (void)holder, (void)size;
    return NULL;
}
void svc_room_return(void *lease) { (void)lease; }
void svc_room_forget(const s3_fiber_t *holder) { (void)holder; }

bool s3_wifi_allowed(void) { return allowed; }
void s3_wifi_hold(void) { ++holds; }
void s3_wifi_release(void) { --holds; }
unsigned s3_wifi_holds(void) { return holds; }
uint32_t s3_wifi_version(void) { return 7; }
uint8_t s3_wifi_state(void) { return RADIO_ONLINE; }
uint8_t s3_wifi_reason(void) { return 0; }
uint8_t s3_wifi_joins(void) { return 1; }

size_t s3_app_load(const char *id, const char *name, void *data, size_t capacity)
{
    (void)id, (void)name, (void)data, (void)capacity;
    return 0;
}
bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    (void)id, (void)name, (void)data, (void)size;
    return true;
}

download_result_t download(const char *url, uint32_t limit, uint32_t seconds, download_piece_t *piece,
                           void *context)
{
    (void)url, (void)limit, (void)seconds, (void)piece, (void)context;
    CHECK_EQ(svc_heap_used(), 1);
    ++downloads;
    return DOWNLOAD_FAILED;
}

int main(void)
{
    const os_place_t place = {.name = "Oslo", .latitude = 59900, .longitude = 10700};
    memset(small, 0x5a, sizeof small);
    memset(large, 0x5a, sizeof large);
    svc_tasks_hold(true, NULL);
    CHECK(svc_tasks_held() && !settings_current()->wifi);
    for (int i = 0; i < 2; ++i) {
        CHECK(os_weather_request(&place));
        CHECK_EQ(os_weather_read(NULL), OS_WEATHER_OFFLINE);
    }
    CHECK_EQ(svc_heap_used() + svc_heap_failures() + svc_tasks_step(0) + downloads, 0);
    for (size_t i = 0; i < sizeof small + sizeof large; ++i)
        if ((i < sizeof small ? small[i] : large[i - sizeof small]) != 0x5a) {
            CHECK(!"the heap was written");
            break;
        }

    svc_tasks_hold(false, NULL);
    CHECK(!svc_tasks_held() && settings_current()->wifi);
    CHECK(os_weather_request(&place));
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_LOADING);
    for (uint32_t now = 0; now < 5000 && svc_tasks_step(now); now += 100) {}
    CHECK_EQ(os_weather_read(NULL), OS_WEATHER_FAILED);
    CHECK_EQ(downloads, 1);
    CHECK_EQ(svc_heap_used() + holds, 0);
    allowed = false;
    CHECK(!settings_current()->wifi);
    TEST_END();
}
