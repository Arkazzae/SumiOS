#include <string.h>
#include "test.h"
#include "stage/stage.h"
#include "text.h"
#include "light.h"

extern const os_app_t app_torch;
static torch_light_t *light;

static void start(void *memory, int64_t now)
{
    app_torch.open(memory, now);
    light = memory;
    CHECK_EQ(light->version, TORCH_V1);
    light->version = TORCH_PWM;
}

static void field(uint16_t pixel)
{
    const uint16_t *p = stage_pixels();
    for (unsigned i = 0; i < GFX_W * GFX_H; ++i)
        if (p[i] != pixel) {
            CHECK_EQ(p[i], pixel);
            break;
        }
    unsigned drawn = stage_drawn();
    stage_wait(60000);
    CHECK_EQ(stage_drawn(), drawn);
}

static void press(unsigned code)
{
    stage_press(code, 0);
}

int main(void)
{
    os_app_t app = app_torch;
    app.open = start;
    unsigned changes = stage_changes();
    stage_language("pl");
    stage_open(&app);
    CHECK_EQ(light->level, 10);
    CHECK(stage_picture("white"));
    stage_wait(1900);
    CHECK(stage_picture("white"));
    stage_wait(100);
    field(0xffff);

    press(OS_KEY_RIGHT);
    for (unsigned i = 0; i < 3; i++)
        press(OS_KEY_DOWN);
    CHECK_EQ(light->level, 7);
    CHECK(stage_picture("warm"));
    stage_wait(1500);
    press(OS_KEY_RIGHT);
    stage_wait(600);
    CHECK(stage_pixels()[12 + 33 * GFX_W] != 0xf800);
    stage_wait(1500);
    field(0xf800);
    CHECK(stage_picture("red"));

    press(OS_KEY_ENTER);
    CHECK_EQ(light->level, 1);
    CHECK(stage_picture("off"));
    stage_hold(OS_KEY_RIGHT, 600);
    stage_wait(2100);
    field(0);
    CHECK_EQ(light->level, 0);
    stage_hold(OS_KEY_ENTER, 700);
    CHECK_EQ(light->level, 7);
    stage_wait(2100);
    field(0xf800);
    press(OS_KEY_RIGHT);
    stage_hold(OS_KEY_DOWN, 2000);
    CHECK_EQ(light->level, 1);
    stage_wait(2100);
    field(0xffff);
    stage_hold(OS_KEY_UP, 2000);
    CHECK_EQ(light->level, 10);
    press(OS_KEY_LEFT);
    stage_wait(2100);
    field(0xf800);
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    stage_open(&app);
    CHECK(stage_picture("white"));
    stage_close();

    /* With no backlight control, the same keys dim the pixels. */
    stage_open(&app_torch);
    press(OS_KEY_DOWN);
    stage_wait(2100);
    field(gfx_rgb(229, 229, 229));
    stage_close();
    CHECK_EQ(stage_changes(), changes);

    for (int i = 0; i < TEXT_LANGUAGES; ++i) {
        const char *lang = text_codes[i];
        stage_language(lang);
        stage_open(&app);
        CHECK(stage_picture(!strcmp(lang, "pl") ? "white" : lang));
        stage_close();
    }
    TEST_END();
}
