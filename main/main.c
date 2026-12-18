#include "esp_app_desc.h"
#include "system/apps.h"
#include "system/screen.h"
#include "system/slots.h"

void app_main(void)
{
    static shell_config_t config;
    slots_start();
    apps_start();
    /* The screens list the apps themselves, from flash and the card. */
    config = (shell_config_t){.version = esp_app_get_description()->version, .radios = true};
    screen_start(&config);
}
