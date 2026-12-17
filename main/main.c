#include "esp_app_desc.h"
#include "system/apps.h"
#include "system/screen.h"
#include "system/slots.h"

/* An installed app. Its name is the same in every language, and no app is in a group yet. */
static void app(int i, const char *language, shell_app_t *out)
{
    (void)language;
    const os_package_t *p = catalog_app(apps_catalog(), i);
    *out = (shell_app_t){p->name, p->name, p->icon ? (const uint8_t *)p + p->icon : NULL, 0};
}

void app_main(void)
{
    static shell_config_t config;
    slots_start();
    apps_start();
    config = (shell_config_t){.app = app,
                              .count = apps_catalog()->count,
                              .version = esp_app_get_description()->version,
                              .radios = true};
    screen_start(&config);
}
