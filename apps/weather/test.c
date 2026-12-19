#include "test.h"
#include "stage/stage.h"

extern const os_app_t app_weather;

int main(void)
{
    stage_language("pl");
    stage_weather(NULL, OS_WEATHER_IDLE);
    stage_open(&app_weather);
    CHECK(stage_picture("choose"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("offline"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    os_forecast_t f = {.place = {"Gdańsk", 54352, 18647},
                       .first = 1797512400,
                       .hours = {{4, 90, 61}, {4, 88, 61}, {4, 75, 61},
                                 {3, 60, 61}, {3, 25, 3}, {2, 0, 0}}};
    stage_weather(&f, OS_WEATHER_IDLE);
    stage_time(&(os_time_t){2026, 12, 17, 3, 14, 5, 0, 60});
    stage_open(&app_weather);
    CHECK(stage_picture("rain"));
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("other"));
    stage_press(OS_KEY_LEFT, 0);
    CHECK(stage_picture("rain"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("cached"));
    stage_close();

    stage_language("en");
    stage_weather(&f, OS_WEATHER_IDLE);
    stage_time(&(os_time_t){2026, 12, 17, 3, 21, 0, 0, 60});
    stage_open(&app_weather);
    CHECK(stage_picture("old"));
    stage_close();
    stage_language("pl");
    static const struct {
        const char *name;
        int hour, code;
    } scenes[] = {{"sun", 12, 0}, {"dusk", 19, 0}, {"night", 23, 0}, {"storm", 15, 95},
                  {"snow", 11, 71}, {"fog", 9, 45}, {"cloud", 10, 3}};
    for (unsigned i = 0; i < sizeof scenes / sizeof *scenes; i++) {
        int hour = scenes[i].hour;
        f.first = 1797512400 + (hour - 14) * 3600;
        for (int j = 0; j < OS_WEATHER_HOURS; j++)
            f.hours[j] = (os_hour_t){(scenes[i].code == 71 ? -2 : 18) - j,
                                      scenes[i].code >= 50 ? 95 - j * 9 : 0, scenes[i].code};
        stage_weather(&f, OS_WEATHER_IDLE);
        stage_time(&(os_time_t){2026, 12, 17, 3, hour, 0, 0, 60});
        stage_open(&app_weather);
        CHECK(stage_picture(scenes[i].name));
        stage_close();
    }
    stage_language("en");
    stage_weather(NULL, OS_WEATHER_LOADING);
    stage_open(&app_weather);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("loading"));
    stage_weather(NULL, OS_WEATHER_OFFLINE);
    stage_wait(300);
    CHECK(stage_picture("retry"));
    stage_close();
    TEST_END();
}
