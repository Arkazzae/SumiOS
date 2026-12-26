#include "test.h"
#include <string.h>
#include "stage/stage.h"
extern const os_app_t app_map;
enum { W = 257, H = 171, ROW = 772 };
static uint8_t bmp[54 + ROW * H] = {'B', 'M',      [10] = 54, [14] = 40, [18] = 1,
                                    1,   [22] = H, [26] = 1,  [28] = 24};
static void little(uint8_t *p, int value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint32_t)value >> (8 * i);
}

/* Different colors and odd dimensions exercise the offsets and padding of
 * both overviews. Use southern and western coordinates on the info screen. */
static void geo_map(void)
{
    enum { HALF = 388 * 86, QUARTER = 196 * 43 };
    static uint8_t geo[74 + ROW * H + HALF + QUARTER];
    memcpy(geo, bmp, 54);
    little(geo + 2, sizeof geo);
    little(geo + 10, 74);
    little(geo + 22, -H);
    memcpy(geo + 54, "OSM1", 4);
    little(geo + 58, -34008500);
    little(geo + 62, -58012800);
    little(geo + 66, -33991500);
    little(geo + 70, -57987200);
    memcpy(geo + 74, bmp + 54, H * ROW);
    memset(geo + 74 + ROW * H, 255, HALF);
    stage_forget();
    stage_card_in(true);
    stage_bytes("/maps/area.bmp", geo, sizeof geo);
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(400);
    stage_press(OS_KEY_ENTER, 0);
    stage_press('-', 0);
    stage_wait(400);
    CHECK_EQ(stage_pixels()[56 * GFX_W + 150], 0xffff);
    stage_press('-', 0);
    stage_wait(400);
    CHECK_EQ(stage_pixels()[56 * GFX_W + 150], 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press('i', 0);
    CHECK(stage_picture("coordinates"));
    stage_press(OS_KEY_ESC, 0);
    stage_press('p', 0);
    stage_press('+', 0);
    stage_press('+', 0);
    stage_wait(400);
    CHECK(stage_picture("overview-pin"));
    stage_close();
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(400);
    CHECK(stage_picture("overview-pin"));
    stage_close();
    for (int i = 0; i < 2; ++i) {
        if (i)
            little(geo + 66, -34008500); /* North equals south. */
        stage_bytes("/maps/area.bmp", geo, i ? sizeof geo : sizeof geo - 1);
        stage_open(&app_map);
        stage_press(OS_KEY_ENTER, 0);
        CHECK(stage_picture("invalid-geo"));
        stage_close();
    }
}

/* A single diagonal street per tile. The feature's geometry is MoveTo(0,0),
 * LineTo(4096,4096) with zigzag-encoded deltas. */
static const uint8_t tile[] = {
    26, 35, 10, 14, 't','r','a','n','s','p','o','r','t','a','t','i','o','n',
    18, 12, 24, 2, 34, 8, 9, 0, 0, 10, 128, 64, 128, 64, 40, 128, 32, 120, 2,
};
#define PLANET "https://tiles.openfreemap.org/planet"

static void scope(void)
{
    stage_open(&app_map);
    stage_press('d', 0);
    CHECK(stage_typing());
    stage_type("Łódź\n");
    CHECK(!stage_typing());
    const os_http_t *req = stage_http_sent(NULL);
    CHECK(req && strstr(req->url, "name=%C5%81%C3%B3d%C5%BA&count=4&language=pl"));
    stage_http_text(200, "application/json",
                    "{\"results\":[{\"name\":\"Łódź\",\"latitude\":51.76,\"longitude\":19.45,"
                    "\"country_code\":\"PL\",\"admin1\":\"Łódzkie\"},"
                    "{\"name\":\"Łódź\",\"latitude\":0,\"longitude\":0,\"country_code\":\"XX\"}]}");
    stage_wait(100);
    stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("choose-city"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("scope"));
    CHECK(strstr(stage_http_sent(NULL)->url, "geocoding-api.open-meteo.com"));
}

static void choose(void)
{
    scope();
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(stage_http_sent(NULL)->url, PLANET));
}

static void start_download(void)
{
    choose();
    stage_http_text(200, "application/json",
                    "{\"tiles\":[\"" PLANET "/20261220_080001_pt/{z}/{x}/{y}.pbf\"]}");
    stage_wait(150);
    CHECK(!strcmp(stage_http_sent(NULL)->url, PLANET "/20261220_080001_pt/13/4095/4095.pbf"));
}

static void clean_card(void)
{
    int at = 0;
    bool folder;
    size_t size;
    const void *data;
    const char *path;
    while ((path = stage_card_next(&at, &folder, &data, &size)))
        CHECK(!strstr(path, ".part") && !strstr(path, ".tile"));
}

static void wifi_maps(void)
{
    static const char section[] = "hgeocoding-api.open-meteo.com\0hphoton.komoot.io\0htiles.openfreemap.org\0";
    stage_forget();
    stage_language("pl");
    stage_declares(section, sizeof section);
    stage_services(true);
    stage_card_in(false);
    stage_open(&app_map);
    stage_press('d', 0);
    CHECK(!stage_typing() && !stage_http_sent(NULL));
    stage_card_in(true);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_typing());
    stage_close();

    choose();
    stage_http_text(200, "application/json",
                    "{\"tiles\":[\"" PLANET "/../elsewhere/{z}/{x}/{y}.pbf\"]}");
    stage_wait(150);
    CHECK(!strcmp(stage_http_sent(NULL)->url, PLANET));
    clean_card();
    stage_close();

    for (int i = 0; i < 4; i++) {
        start_download();
        if (i == 0)
            stage_press(OS_KEY_ESC, 0);
        else if (i == 1)
            stage_close();
        else {
            stage_http(200, "application/octet-stream", tile, i == 2 ? (int)sizeof tile - 1 : OS_FAILED_REQUEST);
            stage_wait(200);
        }
        clean_card();
        size_t size;
        CHECK(!stage_file_bytes("/maps/Łódź.smap", &size));
        stage_close();
    }

    /* A completed download gets a unique name. Reopening from the list
     * with networking disabled shows exactly the same map. */
    stage_file("/maps/Łódź.smap", "keep");
    start_download();
    for (int i = 0; i < 4; i++) {
        char suffix[40];
        snprintf(suffix, sizeof suffix, "/13/%d/%d.pbf", 4095 + i % 2, 4095 + i / 2);
        CHECK(strstr(stage_http_sent(NULL)->url, suffix));
        stage_http(200, "application/octet-stream", tile, sizeof tile);
        stage_wait(200);
    }
    clean_card();
    CHECK(stage_picture("downloaded"));
    size_t size;
    const void *file = stage_file_bytes("/maps/Łódź-2.smap", &size);
    CHECK(file && size == 12 + 4 * 10 + 2 && !memcmp(file, "SMV1", 4));
    file = stage_file_bytes("/maps/Łódź.smap", &size);
    CHECK(file && size == 4 && !memcmp(file, "keep", 4));
    stage_services(false);
    stage_agrees(false);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(stage_picture("offline"));
    stage_close();
    stage_open(&app_map);
    for (int i = 0; i < 3; i++)
        stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(stage_picture("offline"));
    stage_close();
}

static void bounds(void)
{
    scope();
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(stage_http_sent(NULL)->url,
                  "https://photon.komoot.io/api/?q=%C5%81%C3%B3d%C5%BA&layer=city&lat=0.00000&lon=0.00000&limit=5"));
}

static void whole_city(void)
{
    stage_services(true);
    stage_agrees(true);
    bounds();
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("scope"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("choose-city"));
    stage_close();

    /* The same name abroad, a point, and bounds that miss the chosen
     * center are all unusable. The small area is still available. */
    bounds();
    stage_http_text(200, "application/json",
                    "{\"features\":[{\"properties\":{\"name\":\"Łódź\",\"countrycode\":\"PL\","
                    "\"osm_type\":\"R\",\"extent\":[-1,1,1,-1]},\"geometry\":{\"coordinates\":[0,0]}},"
                    "{\"properties\":{\"countrycode\":\"XX\",\"osm_type\":\"N\"},"
                    "\"geometry\":{\"coordinates\":[0,0]}},"
                    "{\"properties\":{\"countrycode\":\"XX\",\"osm_type\":\"R\","
                    "\"extent\":[12,15,13,14]},\"geometry\":{\"coordinates\":[12.5,14.5]}}]}");
    stage_wait(120);
    CHECK(stage_picture("no-bounds"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("scope"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(stage_http_sent(NULL)->url, PLANET));
    stage_close();
    clean_card();

    /* 60 tiles at z13 become 24 at z12. Do not fetch any tiles until the
     * user confirms. Toggle the selection without repeating the lookup. */
    bounds();
    stage_http_text(200, "application/json",
                    "{\"features\":[{\"properties\":{\"countrycode\":\"XX\",\"osm_type\":\"R\","
                    "\"name\":\"Łódź\",\"extent\":[-0.2,0.12,0.2,-0.12]},"
                    "\"geometry\":{\"coordinates\":[0,0]}}]}");
    stage_wait(150);
    CHECK(stage_picture("whole"));
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("whole"));
    CHECK(strstr(stage_http_sent(NULL)->url, "photon.komoot.io"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(stage_http_sent(NULL)->url, PLANET));
    stage_http_text(200, "application/json",
                    "{\"tiles\":[\"" PLANET "/20261220_080001_pt/{z}/{x}/{y}.pbf\"]}");
    stage_wait(150);
    for (int i = 0; i < 24; ++i) {
        char suffix[40];
        snprintf(suffix, sizeof suffix, "/12/%d/%d.pbf", 2045 + i % 6, 2046 + i / 6);
        CHECK(strstr(stage_http_sent(NULL)->url, suffix));
        stage_http(200, "application/octet-stream", tile, i == 0 ? 0 : (int)sizeof tile);
        stage_wait(150);
    }
    clean_card();
    size_t size;
    const uint8_t *map = stage_file_bytes("/maps/Łódź - miasto.smap", &size);
    enum { END = 16 + 23 * 10, SIZE = END + 25 * 4 };
    CHECK(map && size == SIZE && !memcmp(map, "SMV2", 4));
    if (!map || size != SIZE) {
        stage_close();
        return;
    }
    CHECK(map[12] == 6 && map[13] == 4 && map[14] == 12);
    CHECK(map[END] == 16 && map[END + 4] == 16 && map[SIZE - 4] == END);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(stage_picture("offline"));
    stage_press('d', 0);
    stage_press('i', 0);
    CHECK(stage_picture("jump-east"));
    stage_press(OS_KEY_ESC, 0);
    stage_press('c', 0);
    stage_wait(300);
    CHECK(stage_picture("offline"));
    stage_close();

    stage_services(false);
    stage_agrees(false);
    stage_open(&app_map);
    for (int i = 0; i < 3; ++i)
        stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(stage_picture("offline"));
    stage_close();

    /* A corrupt tile index must never send the renderer past EOF. */
    uint8_t bad[SIZE];
    memcpy(bad, map, SIZE);
    little(bad + END + 4, SIZE + 10);
    stage_bytes("/maps/0.smap", bad, SIZE);
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("bad-index"));
    stage_close();
}

int main(void)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint8_t *p = bmp + 54 + (H - 1 - y) * ROW + x * 3;
            bool street = x % 53 < 5 || y % 41 < 5;
            bool water = x > y + 42 && x < y + 67;
            p[0] = water ? 255 : street ? 240 : 162;
            p[1] = water ? 178 : street ? 248 : 206;
            p[2] = water ? 68 : street ? 248 : 148;
        }
    stage_card_in(true);
    stage_bytes("/maps/demo.bmp", bmp, sizeof bmp);
    stage_bytes("/maps/invalid.bmp", bmp, sizeof bmp - 1);
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(400);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("center"));
    stage_press(OS_KEY_LEFT, 0);
    stage_press('+', 0);
    stage_wait(400);
    CHECK(stage_picture("zoom"));
    stage_close();
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(400);
    CHECK(stage_picture("center"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("invalid"));
    stage_close();
    geo_map();
    wifi_maps();
    whole_city();
    TEST_END();
}
