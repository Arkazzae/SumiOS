/* PC Engine and TurboGrafx-16 HuCards. */
#include "../common/ui.h"
#include "builtin.h"
#include "pce/pce.h"

typedef pce_t console_t;
#define APP_ID   app_pce
#define APP_NAME "PC Engine"
#define FOLDER   "/pce"
#define DEMO     "Firefly"
#define FRAME    pce_frame
#define TURNED   PCE_TURNED
#define TURN     pce_turn
enum { MAX_ROM = 0x280000, ACCENT = 0xffac62, HIGHLIGHT = 0x9c4015 };
static bool game_name(const char *name)
{
    const char *ext = strrchr(name, '.');
    return name[0] != '.' && ext && strlen(ext) == 4 && lower(ext[1]) == 'p' &&
           lower(ext[2]) == 'c' && lower(ext[3]) == 'e';
}
static bool boot_game(console_t *s, void *user, pce_page_t page, unsigned bytes, const char *name)
{
    return pce_init(s, user, page, bytes, strstr(name, "(USA)") || strstr(name, "(U)"));
}
static unsigned lcd_width(const console_t *s)
{
    (void)s;
    return 180;
}
static bool has_save(const console_t *s)
{
    return s->cart_ram;
}
static const char *format_name(const char *name)
{
    (void)name;
    return "PCE";
}
static const char *pad_name(const console_t *s, unsigned key)
{
    (void)s;
    static const char *const labels[] = {"II", "I", "Run", "Sel"};
    return labels[key];
}
static uint16_t button(unsigned code)
{
    switch (lower((int)code)) {
    case OS_KEY_UP:
        return PCE_UP;
    case OS_KEY_DOWN:
        return PCE_DOWN;
    case OS_KEY_LEFT:
        return PCE_LEFT;
    case OS_KEY_RIGHT:
        return PCE_RIGHT;
    case OS_KEY_ENTER:
        return PCE_RUN;
    case OS_KEY_TAB:
        return PCE_SELECT;
    case 'z':
        return PCE_II;
    case 'x':
        return PCE_I;
    default:
        return 0;
    }
}
#include "../common/console.h"

const os_app_t app_pce = {
    SUMIOS_API, OS_LARGE(sizeof(app_t), OS_BLOCK_MAX), open_app, close_app, key, draw};
