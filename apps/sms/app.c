/* Both Sega handheld and home cartridges live in /sms. */
#include "../common/ui.h"
#include "builtin.h"
#include "sms/sms.h"

typedef sms_t console_t;
#define APP_ID   app_sms
#define APP_NAME "Sega 8-bit"
#define FOLDER   "/sms"
#define DEMO     "Star Tide"
#define FRAME    sms_frame
enum { MAX_ROM = 4194304, ACCENT = 0x65dafa, HIGHLIGHT = 0x086681 };
static bool gear(const char *name)
{
    const char *ext = strrchr(name, '.');
    return ext && strlen(ext) == 3 && lower(ext[1]) == 'g' && lower(ext[2]) == 'g';
}
static bool game_name(const char *name)
{
    const char *ext = strrchr(name, '.');
    return name[0] != '.' && ext &&
           (gear(name) || (strlen(ext) == 4 && lower(ext[1]) == 's' && lower(ext[2]) == 'm' &&
                           lower(ext[3]) == 's'));
}
static bool boot_game(console_t *s, void *user, sms_page_t page, unsigned bytes, const char *name)
{
    /* The first region counts: "(Europe, Brazil)" is PAL, "(USA, Europe)" is not. */
    if (!sms_init(s, user, page, bytes, gear(name),
                  strstr(name, "(Europe") || strstr(name, "(E)")))
        return false;
    /* A BIOS holds the same header as a cartridge, so only its name tells it apart. */
    if (strstr(name, "[BIOS]"))
        sms_bios(s);
    return true;
}
static unsigned lcd_width(const console_t *s)
{
    return s->gg ? 150 : 180;
}
static bool has_save(const console_t *s)
{
    return !s->codemasters;
}
static const char *format_name(const char *name)
{
    return gear(name) ? "GG" : "SMS";
}
static const char *pad_name(const console_t *s, unsigned key)
{
    static const char *const labels[] = {"1", "2", "Pau", "Esc"};
    return key == 2 && s->gg ? "Sta" : labels[key];
}
static uint16_t button(unsigned code)
{
    switch (lower((int)code)) {
    case OS_KEY_UP:
        return SMS_UP;
    case OS_KEY_DOWN:
        return SMS_DOWN;
    case OS_KEY_LEFT:
        return SMS_LEFT;
    case OS_KEY_RIGHT:
        return SMS_RIGHT;
    case OS_KEY_ENTER:
        return SMS_START;
    case 'z':
        return SMS_1;
    case 'x':
        return SMS_2;
    default:
        return 0;
    }
}
#include "../common/console.h"

const os_app_t app_sms = {
    SUMIOS_API, OS_LARGE(sizeof(app_t), OS_BLOCK_MAX), open_app, close_app, key, draw};
