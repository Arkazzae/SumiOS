/* QEMU only: the package of the test app in app/, as tools/apps/build.py
 * made it, its network section for svc/app_http.c, and the account a
 * Portal form will save. */
#include "apps.h"
#include <string.h>
#include "app.h"
#include "app_account.h"
#include "../../../sdk/package.h"
#include "svc/access.h"
#include "svc/rules.h"
#include "sumios/connect.h"
#include "system/services.h"

static const _Alignas(16) unsigned char file[] = {
#include "asker.inc"
};

/* As app_host.c gives the section of the open app's package. */
const char *app_network(size_t *room, bool *official)
{
    *official = false; /* Nobody asked a gate here. */
    const os_package_t *p = (const os_package_t *)file;
    uint32_t at = os_package_network(p);
    const char *id = app_caller();
    if (!id || strcmp(id, p->id) || !at || at < p->header || at >= p->code)
        return NULL;
    *room = p->code - at;
    return (const char *)file + at;
}

/* Nothing is drawn over this app. */
void s3_app_account(int says)
{
    (void)says;
}

bool s3_app_account_ask(void)
{
    return false;
}

bool app_asker_account(void)
{
    return access_store("asker", "server=app.example.test:8443\nuser=anna\ntoken*=" ASKER_TOKEN "\n");
}

bool app_asker_agree(char *work)
{
    size_t room = 0;
    bool official;
    const char *section = app_network(&room, &official);
    return section && access_agree("asker", section, room, work);
}
