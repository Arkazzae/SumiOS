/* Only the second pass over flow.raw. The keyboard reports each press
 * after that screen reached the panel. No hooks in the production board. */
#include "../../boot/loader/menu.h"
#include "../../boot/uart.h"
#include "../../keys.h"
#include "../start.h"

static unsigned key, waits;

bool s3_keys_init(void) { return true; }
bool s3_button(void) { return false; }
bool s3_keys_lost(void) { return false; }
uint16_t s3_keys_boot(void) { return 0; }
bool s3_keys_waiting(void) { return key != 0; }
bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out)
{
    (void)map;
    (void)now;
    *out = (os_key_t){.code = (uint16_t)key, .kind = OS_PRESS};
    key = 0;
    return out->code != 0;
}

bool __real_loader_draw(const loader_menu_t *menu, unsigned state);
bool __wrap_loader_draw(const loader_menu_t *menu, unsigned state)
{
    if (!__real_loader_draw(menu, state))
        return false;
    if (menu->returning)
        return true;
    if (menu->starting) {
        /* Cancel a start requested by the running system. Choose the guest
         * afresh in the same boot, with the original request discarded. */
        if (state == MENU_WAIT && ++waits == 1) {
            key = S3_KEY_ESC;
            emit("@pick-cancel\n");
        } else if (state == MENU_SECOND) {
            key = S3_KEY_ENTER;
        }
    } else {
        /* After removal: open Settings. The rest of the keys belong to flow.c. */
        if (state == MENU_HINT)
            key = S3_KEY_ESC;
        else
            key = state == MENU_THIRD ? S3_KEY_ENTER : S3_KEY_DOWN;
    }
    return true;
}

uint32_t __real_loader_menu_pick(void);
uint32_t __wrap_loader_menu_pick(void)
{
    uint32_t result = __real_loader_menu_pick();
    if (result == PICK_GUEST) {
        /* Prove the RAM choice alone can launch a guest on a cold boot. */
        GUEST_STORE = 0;
        emit("@pick-direct\n");
    }
    if (result == PICK_SETTINGS)
        emit("@pick-settings\n");
    return result;
}
