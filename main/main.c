#include "esp_app_desc.h"
#include "gfx/assets.h"
#include "system/apps.h"
#include "system/screen.h"
#include "system/slots.h"

/* The installed apps in the order of their pages, then Settings, whose name the shell gives in the
 * language of the device. */
static ui_app_t list[CATALOG_APPS_MAX + 1];
static gfx_icon_t icons[CATALOG_APPS_MAX];

void app_main(void)
{
    static shell_config_t config;
    slots_start();
    apps_start();
    const catalog_t *c = apps_catalog();
    for (int i = 0; i < c->count; i++) {
        const os_package_t *p = catalog_app(c, i);
        icons[i].data = (const uint8_t *)p + p->icon;
        list[i] = (ui_app_t){p->name, p->icon ? &icons[i] : NULL};
    }
    list[c->count] = (ui_app_t){NULL, &gfx_icon_settings};
    config = (shell_config_t){.apps = list,
                              .count = c->count + 1,
                              .settings = c->count,
                              .version = esp_app_get_description()->version,
                              .radios = true};
    screen_start(&config);
}
