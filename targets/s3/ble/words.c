/* See words.h. */
#include "words.h"
#ifdef S3_BLE
#include "../preferences.h"
#include "gfx/assets.h"
#include "gfx/text.h"
#include <string.h>

enum { WHITE = 0xffff, DIM = 0xbdf7 };

/* The columns below. Any other language gets the first. */
enum { LANGUAGES = 6 };
static const char codes[LANGUAGES][3] = {"en", "pl", "ru", "es", "fr", "de"};

const char *s3_ble_words(s3_ble_says_t what)
{
    static const char *const words[][LANGUAGES] = {
        [S3_BLE_SAYS_NOTHING] = {"", "", "", "", "", ""},
        [S3_BLE_SAYS_WIFI] = {"Wi-Fi is using the radio", "Radia używa teraz Wi-Fi", "Радиомодуль занят Wi-Fi",
                              "El Wi-Fi usa la radio", "Le Wi-Fi utilise la radio", "WLAN belegt den Funk"},
        [S3_BLE_SAYS_GAVE_WAY] = {"Stopped, an app needs Wi-Fi", "Przerwany, aplikacja używa Wi-Fi",
                                  "Прерван, приложению нужен Wi-Fi", "Una app necesita el Wi-Fi",
                                  "Une app a besoin du Wi-Fi", "Gestoppt, eine App braucht WLAN"},
        [S3_BLE_SAYS_NOT_STARTED] = {"The radio did not start", "Radio się nie uruchomiło",
                                     "Радиомодуль не запустился", "No se pudo iniciar la radio",
                                     "Démarrage radio impossible", "Funkstart fehlgeschlagen"},
        [S3_BLE_SAYS_UNSAVED] = {"This was not saved", "Nie udało się tego zapisać", "Не удалось сохранить",
                                 "No se pudo guardar", "Enregistrement impossible", "Nicht gespeichert"},
    };
    _Static_assert(sizeof words / sizeof *words == S3_BLE_SAYINGS, "a line for each");
    unsigned language = LANGUAGES - 1;
    while (language && strcmp(s3_preferences()->language, codes[language]))
        --language;
    return words[what < S3_BLE_SAYINGS ? what : 0][language];
}

static void line(gfx_surface_t *s, int y, const char *text, const gfx_font_t *font, unsigned color)
{
    gfx_text(s, 120, y, text, strlen(text), &(gfx_style_t){font, GFX_CENTER, 0, {(uint16_t)color, 255}});
}

void s3_ble_cover(gfx_surface_t *s)
{
    if (s3_ble_says() == S3_BLE_SAYS_NOTHING)
        return;
    gfx_clear(s, 0);
    line(s, 56, "Bluetooth", &gfx_font_inter_15_600, WHITE);
    line(s, 78, s3_ble_words(s3_ble_says()), &gfx_font_inter_12_600, WHITE);
    line(s, 111, s3_text(TEXT_BACK), &gfx_font_inter_12_600, DIM);
}
#endif
