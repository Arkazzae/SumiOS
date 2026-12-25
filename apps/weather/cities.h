/* The places the app knows without the internet. */
#pragma once

#include "reader.h"
#include "text.h"

typedef struct {
    place_t place;
    const char *region; /* NULL when the country says enough. */
    text_t country;
} city_t;

static const city_t cities[] = {
    {{"Gdańsk", 54352, 18647, SEA}, "Pomorskie", TEXT_POLAND},
    {{"Warszawa", 52230, 21012, CITY}, "Mazowieckie", TEXT_POLAND},
    {{"Kraków", 50065, 19945, CITY}, "Małopolskie", TEXT_POLAND},
    {{"Wrocław", 51108, 17038, CITY}, "Dolnośląskie", TEXT_POLAND},
    {{"Poznań", 52407, 16925, CITY}, "Wielkopolskie", TEXT_POLAND},
    {{"Łódź", 51759, 19456, CITY}, "Łódzkie", TEXT_POLAND},
    {{"Katowice", 50265, 19024, CITY}, "Śląskie", TEXT_POLAND},
    {{"Gdynia", 54518, 18531, SEA}, "Pomorskie", TEXT_POLAND},
    {{"Szczecin", 53429, 14553, CITY}, "Zachodniopomorskie", TEXT_POLAND},
    {{"Lublin", 51247, 22568, CITY}, "Lubelskie", TEXT_POLAND},
    {{"Białystok", 53133, 23165, CITY}, "Podlaskie", TEXT_POLAND},
    {{"Bydgoszcz", 53123, 18008, CITY}, "Kujawsko-Pomorskie", TEXT_POLAND},
    {{"Toruń", 53013, 18611, CITY}, "Kujawsko-Pomorskie", TEXT_POLAND},
    {{"Olsztyn", 53778, 20480, CITY}, "Warmińsko-Mazurskie", TEXT_POLAND},
    {{"Rzeszów", 50042, 21999, CITY}, "Podkarpackie", TEXT_POLAND},
    {{"Zakopane", 49299, 19949, HILLS}, "Małopolskie", TEXT_POLAND},
    {{"London", 51507, -128, CITY}, NULL, TEXT_BRITAIN},
    {{"Berlin", 52520, 13405, CITY}, NULL, TEXT_GERMANY},
    {{"Paris", 48857, 2352, CITY}, NULL, TEXT_FRANCE},
    {{"Praha", 50076, 14438, CITY}, NULL, TEXT_CZECHIA},
    {{"New York", 40713, -74006, CITY}, NULL, TEXT_AMERICA},
    {{"Tokyo", 35677, 139650, CITY}, NULL, TEXT_JAPAN},
};

enum { CITIES = sizeof cities / sizeof *cities };
static const uint8_t first_places[] = {0, 15, 1, 20, 21};

/* One letter without its case and accent, for ASCII and Polish. */
static uint32_t plain_letter(uint32_t c)
{
    static const struct {
        uint16_t big, small;
        char plain;
    } marks[] = {{0x104, 0x105, 'a'}, {0x106, 0x107, 'c'}, {0x118, 0x119, 'e'},
                 {0x141, 0x142, 'l'}, {0x143, 0x144, 'n'}, {0xd3, 0xf3, 'o'},
                 {0x15a, 0x15b, 's'}, {0x179, 0x17a, 'z'}, {0x17b, 0x17c, 'z'}};
    for (unsigned i = 0; i < sizeof marks / sizeof *marks; i++)
        if (c == marks[i].big || c == marks[i].small)
            return (uint32_t)marks[i].plain;
    if (c == 0x401 || c == 0x451)
        return 0x435;
    if (c >= 0x410 && c <= 0x42F)
        return c + 32;
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* Whether the name, or a later word of it, starts with what was typed. */
static bool name_fits(const char *name, const char *typed)
{
    for (const char *word = name; word; word = strchr(word, ' ')) {
        word += *word == ' ';
        const char *a = word, *a_end = a + strlen(a), *b = typed, *b_end = b + strlen(b);
        while (b < b_end && a < a_end) {
            const char *was = a, *typed_at = b;
            if (plain_letter(gfx_utf8(&a, a_end)) != plain_letter(gfx_utf8(&b, b_end))) {
                a = was;
                b = typed_at;
                break;
            }
        }
        if (b == b_end)
            return true;
    }
    return false;
}
