#include "esp_app_desc.h"
#include "system/apps.h"
#include "system/screen.h"
#include "system/slots.h"

static void app(int i, const char *language, shell_app_t *out)
{
    const os_package_t *p = catalog_app(apps_catalog(), i);
    out->name = catalog_name(p, language);
    out->english = p->name;
    out->icon = p->icon ? (const uint8_t *)p + p->icon : NULL;
    out->group = os_package_group(p) == OS_GROUP_GAMES ? SHELL_GAMES : 0;
    out->id = p->id;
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
