#include "test.h"
#include <string.h>
#include "picker.h"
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
    CHECK(stage_picture("detail"));
    CHECK(strstr(stage_http_sent(NULL)->url, "geocoding-api.open-meteo.com"));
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
    CHECK(stage_picture("detail"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(stage_http_sent(NULL)->url, PLANET));
    stage_close();
    clean_card();

    /* Very large bounds must not silently lower the zoom. */
    bounds();
    stage_http_text(200, "application/json",
                    "{\"features\":[{\"properties\":{\"countrycode\":\"XX\",\"osm_type\":\"R\","
                    "\"name\":\"Łódź\",\"extent\":[-15,15,15,-15]},"
                    "\"geometry\":{\"coordinates\":[0,0]}}]}");
    stage_wait(150);
    CHECK(stage_picture("area-limit"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("scope"));
    stage_close();
    clean_card();

    /* A 50 x 50 area needs a center x above 65535 and an index larger than
     * the 4 KiB path buffer. Every tile must still be at the center zoom. */
    bounds();
    stage_http_text(200, "application/json",
                    "{\"features\":[{\"properties\":{\"countrycode\":\"XX\",\"osm_type\":\"R\","
                    "\"name\":\"Łódź\",\"extent\":[-1.08,1.08,1.08,-1.08]},"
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
    enum { COLS = 50, ROWS = 50, COUNT = COLS * ROWS };
    /* Pad each tile with one ignored length-delimited field (20439 bytes)
     * so the last part needs explicit confirmation before 50 MB. */
    static uint8_t padded[20480];
    memcpy(padded, tile, sizeof tile);
    const uint8_t padding[] = {34, 0xd7, 0x9f, 1};
    memcpy(padded + sizeof tile, padding, sizeof padding);
    for (int i = 0; i < COUNT; ++i) {
        char suffix[40];
        snprintf(suffix, sizeof suffix, "/13/%d/%d.pbf", 4071 + i % COLS, 4071 + i / COLS);
        if (i == 2392) { /* First tile is empty, then 2391 * 20480 bytes. */
            stage_wait(1000);
            CHECK(!strstr(stage_http_sent(NULL)->url, suffix));
            CHECK(stage_picture("next-part"));
            stage_press(OS_KEY_ENTER, 0);
        }
        CHECK(strstr(stage_http_sent(NULL)->url, suffix));
        stage_http(200, "application/octet-stream", padded, i == 0 ? 0 : (int)sizeof padded);
        stage_wait(340);
    }
    clean_card();
    size_t size;
    const uint8_t *map = stage_file_bytes("/maps/Łódź - miasto.smap", &size);
    enum { END = 20 + (COUNT - 1) * 10, SIZE = END + (COUNT + 1) * 4 };
    CHECK(map && size == SIZE && !memcmp(map, "SMV3", 4));
    if (!map || size != SIZE) {
        stage_close();
        return;
    }
    CHECK(map[16] == COLS && map[17] == ROWS && map[18] == 13);
    CHECK(map[8] == 0 && map[9] == 0x90 && map[10] == 1); /* Center x = 102400. */
    CHECK(map[END] == 20 && map[END + 4] == 20);
    uint8_t last[4];
    little(last, END);
    CHECK(!memcmp(map + SIZE - 4, last, 4));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(stage_picture("offline"));
    stage_press('d', 0);
    stage_press('i', 0);
    CHECK(stage_picture("jump-detailed"));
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

    /* Map 1.3 stored a 16-bit center and sometimes used zoom 12. */
    uint8_t legacy[16 + 8 * 10 + 9 * 4] = {
        'S', 'M', 'V', '2', 254, 7, 255, 7, 0, 32, 0, 16, 4, 2, 12, 0
    };
    static const uint8_t street[] = {5, 2, 0, 0, 0, 0, 0, 16, 0, 16};
    for (int i = 0; i < 8; ++i)
        memcpy(legacy + 16 + i * 10, street, sizeof street);
    for (int i = 0; i <= 8; ++i)
        little(legacy + 96 + i * 4, 16 + i * 10);
    stage_bytes("/maps/0.smap", legacy, sizeof legacy);
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(stage_picture("offline"));
    stage_press('d', 0);
    stage_press('i', 0);
    CHECK(stage_picture("jump-east"));
    stage_close();
}

static void detail_levels(void)
{
    stage_services(true);
    stage_agrees(true);

    /* A tighter card changes the warning, not the chosen source zoom.
     * Recheck free space on confirmation, before creating any files. */
    stage_card_space(1500);
    scope();
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("low-space"));
    stage_card_space(300);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(strstr(stage_http_sent(NULL)->url, "geocoding-api.open-meteo.com"));
    clean_card();
    stage_close();
    stage_card_space(1u << 20);

    /* At the equator and prime meridian the four original tiles become
     * a 4 x 4 grid at zoom 14. Going back never starts the transfer. */
    scope();
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("scope"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("maximum"));
    CHECK(strstr(stage_http_sent(NULL)->url, "geocoding-api.open-meteo.com"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(stage_http_sent(NULL)->url, PLANET));
    stage_http_text(200, "application/json",
                    "{\"tiles\":[\"" PLANET "/test/{z}/{x}/{y}.pbf\"]}");
    stage_wait(150);
    for (int i = 0; i < 16; ++i) {
        char suffix[40];
        snprintf(suffix, sizeof suffix, "/14/%d/%d.pbf", 8190 + i % 4, 8190 + i / 4);
        CHECK(strstr(stage_http_sent(NULL)->url, suffix));
        stage_http(200, "application/octet-stream", tile, sizeof tile);
        stage_wait(200);
    }
    clean_card();
    size_t size;
    const uint8_t *map = stage_file_bytes("/maps/Łódź z14.smap", &size);
    CHECK(map && size == 20 + 16 * 10 + 17 * 4 && !memcmp(map, "SMV3", 4));
    CHECK(map && map[16] == 4 && map[17] == 4 && map[18] == 14);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(stage_picture("offline"));
    stage_close();

    /* Only the overview fits. Enter cannot silently switch levels.
     * Reopening the estimates reuses the already confirmed bounds. */
    bounds();
    stage_http_text(200, "application/json",
                    "{\"features\":[{\"properties\":{\"countrycode\":\"XX\",\"osm_type\":\"R\","
                    "\"name\":\"Łódź\",\"extent\":[-2,2,2,-2]},"
                    "\"geometry\":{\"coordinates\":[0,0]}}]}");
    stage_wait(150);
    CHECK(stage_picture("limit-details"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("limit-details"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("limit-details"));
    stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("overview"));
    CHECK(strstr(stage_http_sent(NULL)->url, "photon.komoot.io"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(stage_http_sent(NULL)->url, PLANET));
    stage_http_text(200, "application/json",
                    "{\"tiles\":[\"" PLANET "/test/{z}/{x}/{y}.pbf\"]}");
    stage_wait(150);
    CHECK(!strcmp(stage_http_sent(NULL)->url, PLANET "/test/11/1012/1012.pbf"));
    stage_press(OS_KEY_ESC, 0);
    clean_card();
    stage_close();
}

static void no_maps(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_map);
    CHECK(pictured("no-card", language));
    stage_press('d', 0);
    CHECK(pictured("needs-card", language));
    stage_close();
    stage_card_in(true);
    stage_open(&app_map);
    CHECK(pictured("empty", language));
    stage_close();
}

static void nothing(void)
{
    for (int i = 0; i < LANGUAGES; i++)
        no_maps(languages[i]);
    stage_language("en");
    stage_open(&app_map);
    CHECK(stage_picture("empty"));
    stage_close();
}

static void searching(void)
{
    /* The key stays named until the search takes long enough for a word. */
    stage_language("pl");
    stage_services(true);
    stage_agrees(true);
    stage_open(&app_map);
    stage_press('d', 0);
    stage_type("Atlantyda\n");
    CHECK(stage_picture("search"));
    stage_wait(500);
    CHECK(stage_picture("searching"));
    stage_http_text(200, "application/json", "{}");
    stage_wait(100);
    CHECK(stage_picture("not-found"));
    stage_services(false);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("\n");
    CHECK(stage_picture("no-wifi"));
    stage_close();
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_NOCARD, OS_FONT_17_BOLD, 148, 2},
        {TEXT_FULL, OS_FONT_17_BOLD, 148, 2},
        {TEXT_STORAGE, OS_FONT_17_BOLD, 148, 2},
        {TEXT_CROWDED, OS_FONT_17_BOLD, 148, 2},
        {TEXT_INSERT, OS_FONT_14, 148, 2},
        {TEXT_MAKE_ROOM, OS_FONT_14, 148, 2},
        {TEXT_CHECK_CARD, OS_FONT_14, 148, 2},
        {TEXT_REMOVE, OS_FONT_14, 148, 2},
        {TEXT_NOT_FOUND, OS_FONT_17_BOLD, 132, 2},
        {TEXT_MISSING, OS_FONT_17_BOLD, 132, 2},
        {TEXT_AREA_LIMIT, OS_FONT_17_BOLD, 132, 2},
        {TEXT_LARGE, OS_FONT_17_BOLD, 132, 2},
        {TEXT_OFFLINE, OS_FONT_17_BOLD, 132, 2},
        {TEXT_DENIED, OS_FONT_17_BOLD, 132, 2},
        {TEXT_BUSY, OS_FONT_17_BOLD, 132, 2},
        {TEXT_FORMAT, OS_FONT_17_BOLD, 132, 2},
        {TEXT_NETWORK, OS_FONT_17_BOLD, 132, 2},
        {TEXT_SPELLING, OS_FONT_14, 132, 2},
        {TEXT_USE_CENTER, OS_FONT_14, 132, 2},
        {TEXT_LESS, OS_FONT_14, 132, 2},
        {TEXT_SETTINGS, OS_FONT_14, 132, 2},
        {TEXT_ALLOW, OS_FONT_14, 132, 2},
        {TEXT_LATER, OS_FONT_14, 132, 2},
        {TEXT_AGAIN, OS_FONT_12_BOLD, 216, 0},
        {TEXT_SAVE, OS_FONT_12_BOLD, 88, 0},
        {TEXT_PIN, OS_FONT_12_BOLD, 88, 0},
        {TEXT_JUMP, OS_FONT_12_BOLD, 88, 0},
        {TEXT_SAVED, OS_FONT_12_BOLD, 88, 0},
        {TEXT_POSITION, OS_FONT_14_BOLD, 216, 0},
        {TEXT_MOVE, OS_FONT_12_BOLD, 216, 0},
        {TEXT_BACK, OS_FONT_12_BOLD, 216, 0},
        {TEXT_CITY, OS_FONT_17_BOLD, 216, 0},
        {TEXT_LOOKING, OS_FONT_14_BOLD, 216, 0},
        {TEXT_FIND, OS_FONT_14_BOLD, 216, 0},
        {TEXT_CHOOSE, OS_FONT_15_BOLD, 216, 0},
        {TEXT_RANGE, OS_FONT_12_BOLD, 216, 0},
        {TEXT_CHECKING, OS_FONT_12, 216, 0},
        {TEXT_CANCEL, OS_FONT_12_BOLD, 130, 0},
        {TEXT_DETAIL, OS_FONT_12_BOLD, 216, 0},
        {TEXT_CHECK, OS_FONT_12_BOLD, 216, 0},
        {TEXT_WHOLE, OS_FONT_15_BOLD, 120, 0},
        {TEXT_CENTER, OS_FONT_15_BOLD, 120, 0},
        {TEXT_FULL, OS_FONT_12_BOLD, 216, 0},
        {TEXT_AREA_LIMIT, OS_FONT_12_BOLD, 216, 0},
        {TEXT_PART, OS_FONT_15_BOLD, 216, 0},
        {TEXT_CONTINUE, OS_FONT_14_BOLD, 216, 0},
        {TEXT_READY, OS_FONT_17_BOLD, 216, 0},
        {TEXT_OPEN, OS_FONT_14_BOLD, 216, 0},
        {TEXT_DRAWING, OS_FONT_14, 216, 0},
        {TEXT_GETTING, OS_FONT_14, 216, 0},
    };
    picker_fits();
    WORDS_FIT(places);
    both_fit(TEXT_OVERVIEW, OS_FONT_14_BOLD, TEXT_TOO_WIDE, OS_FONT_14_BOLD, 213);
    both_fit(TEXT_DETAILED, OS_FONT_14_BOLD, TEXT_TOO_WIDE, OS_FONT_14_BOLD, 213);
    both_fit_but("ru", TEXT_MAXIMUM, OS_FONT_14_BOLD, TEXT_TOO_WIDE, OS_FONT_14_BOLD,
                 213);
    both_fit(TEXT_LOW_SPACE, OS_FONT_12_BOLD, TEXT_GET, OS_FONT_12_BOLD, 218);
}

int main(void)
{
    nothing();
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
    detail_levels();
    searching();
    words();
    TEST_END();
}
