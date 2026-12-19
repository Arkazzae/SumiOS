#include <string.h>

#include "system/forecast.h"
#include "test.h"

static const os_place_t gdansk = {"Gdańsk", 54352, 18647};
static const char good[] =
    "{\"hourly_units\":{\"time\":\"unixtime\"},\"hourly\":{"
    "\"temperature_2m\":[-1.6,0.2,3.8,4,4,5],"
    "\"time\":[1800000000,1800003600,1800007200,1800010800,1800014400,1800018000],"
    "\"weather_code\":[61,63,0,1,2,3],"
    "\"precipitation_probability\":[80,95,10,5,0,0]}}";

static bool read_reply(forecast_reader_t *r, const char *data, size_t n, size_t piece)
{
    forecast_start(r, &gdansk);
    for (size_t i = 0; i < n; i += piece)
        if (!forecast_feed(r, (const uint8_t *)data + i, n - i < piece ? n - i : piece))
            return false;
    return forecast_end(r);
}

int main(void)
{
    forecast_reader_t r;
    size_t n = strlen(good);
    CHECK(forecast_place(&gdansk));
    CHECK(!forecast_place(&(os_place_t){"", 0, 0}));
    CHECK(!forecast_place(&(os_place_t){"Here", -90001, 0}));
    CHECK(!forecast_place(&(os_place_t){"Here", 0, 180001}));
    for (size_t i = 1; i <= n; i++) {
        CHECK(read_reply(&r, good, n, i));
        CHECK_EQ(r.result.first, 1800000000);
        CHECK_EQ(r.result.hours[0].temperature, -2);
        CHECK_EQ(r.result.hours[1].rain, 95);
        CHECK_EQ(r.result.hours[2].temperature, 4);
        CHECK_EQ(r.result.hours[5].code, 3);
    }
    for (size_t i = 0; i < n; i++)
        CHECK(!read_reply(&r, good, i, 7));
    char bad[sizeof good];
    memcpy(bad, good, sizeof good);
    memcpy(strstr(bad, "1800003600"), "1800000000", 10);
    CHECK(!read_reply(&r, bad, n, 9));
    memcpy(bad, good, sizeof good);
    memcpy(strstr(bad, "-1.6"), "null", 4);
    CHECK(!read_reply(&r, bad, n, n));
    CHECK(!read_reply(&r, "{}", 2, 1));
    TEST_END();
}
