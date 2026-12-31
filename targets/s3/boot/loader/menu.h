#pragma once
#include "pick.h"

enum { MENU_HINT, MENU_HOME, MENU_SECOND, MENU_THIRD, MENU_FOURTH, MENU_WAIT };
enum { MENU_SHORT_MS = 1500, MENU_LONG_MS = 2000, MENU_IDLE_MS = 10000, MENU_CANCEL_MS = 950 };

typedef struct {
    bool guest, files, locked, starting, returning;
    char language[3];
} loader_menu_t;

/* The logo is already on the glass. All other states replace it. */
bool loader_draw(const loader_menu_t *menu, unsigned state);
uint32_t loader_choose(const loader_menu_t *menu, uint32_t since);
uint32_t loader_menu_clock(void);
