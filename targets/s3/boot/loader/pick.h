#pragma once
#include <stdbool.h>
#include <stdint.h>

/* An optional extension of S3MAP001. The loader only writes this word in
 * the verified RAM copy. An old loader, an old primary and a new boot
 * without a usable keyboard all leave the normal shell shortcut in charge. */
enum {
    PICK_LATER = 0, PICK_HOME = 0x534d4801, PICK_MENU = 0x534d4d02,
    PICK_FILES = 0x534d4603, PICK_SETTINGS = 0x534d5304, PICK_GUEST = 0x534d4705,
};
#ifdef S3_RAM_PLAN
extern volatile uint32_t s3_boot_pick;
#endif

#ifdef S3_BOOT_PICKER
void loader_menu_init(uint32_t cause);
extern bool loader_trial;
/* Between checking the resident and the mapping, and after both passed. */
void loader_menu_hint(uint32_t slot);
uint32_t loader_menu_pick(void);
#endif
