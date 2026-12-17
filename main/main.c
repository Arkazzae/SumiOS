#include "esp_app_desc.h"
#include "gfx/assets.h"
#include "system/screen.h"
#include "system/slots.h"

/* The official apps. Only Settings exists so far. */
static const ui_app_t apps[] = {
    {"Clock", &gfx_icon_clock},           {"Weather", &gfx_icon_weather},
    {"Files", &gfx_icon_files},           {"Music", &gfx_icon_music},
    {"Notes", &gfx_icon_notes},           {"Snake", &gfx_icon_snake},
    {"Calculator", &gfx_icon_calculator}, {"Terminal", &gfx_icon_terminal},
    {"Recorder", &gfx_icon_recorder},     {"Remote", &gfx_icon_remote},
    {"Store", &gfx_icon_store},           {"Settings", &gfx_icon_settings},
};

void app_main(void)
{
    static shell_config_t config = {apps, sizeof apps / sizeof *apps, 11, NULL};
    slots_start();
    config.version = esp_app_get_description()->version;
    screen_start(&config);
}
