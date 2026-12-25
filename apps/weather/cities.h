/* The places the app knows without the internet. */
#pragma once

#include "reader.h"
#include "text.h"

typedef struct {
    place_t place;
    const char *region; /* NULL when the country says enough. */
    text_t country; /* TEXT_LANGUAGE when the region is the country. */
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

    /* Only in Russian, where they come before the ones above. */
    {{"Москва", 55752, 37616, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Санкт-Петербург", 59939, 30314, SEA}, "Россия", TEXT_LANGUAGE},
    {{"Новосибирск", 55041, 82934, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Екатеринбург", 56852, 60612, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Казань", 55789, 49122, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Нижний Новгород", 56328, 44002, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Челябинск", 55154, 61429, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Красноярск", 56018, 92867, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Самара", 53200, 50150, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Уфа", 54743, 55968, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Ростов-на-Дону", 47231, 39723, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Краснодар", 45045, 38976, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Омск", 54992, 73369, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Воронеж", 51672, 39184, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Пермь", 58010, 56250, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Волгоград", 48719, 44502, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Иркутск", 52298, 104296, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Хабаровск", 48483, 135084, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Владивосток", 43106, 131874, SEA}, "Россия", TEXT_LANGUAGE},
    {{"Калининград", 54706, 20511, CITY}, "Россия", TEXT_LANGUAGE},
    {{"Мурманск", 68979, 33093, SEA}, "Россия", TEXT_LANGUAGE},
    {{"Сочи", 43600, 39730, SEA}, "Россия", TEXT_LANGUAGE},
    {{"Минск", 53900, 27567, CITY}, "Беларусь", TEXT_LANGUAGE},
    {{"Алматы", 43250, 76917, HILLS}, "Казахстан", TEXT_LANGUAGE},
    {{"Астана", 51180, 71446, CITY}, "Казахстан", TEXT_LANGUAGE},
    {{"Ташкент", 41265, 69216, CITY}, "Узбекистан", TEXT_LANGUAGE},
    {{"Бишкек", 42870, 74590, HILLS}, "Киргизия", TEXT_LANGUAGE},
    {{"Ереван", 40181, 44514, HILLS}, "Армения", TEXT_LANGUAGE},
    {{"Тбилиси", 41694, 44834, HILLS}, "Грузия", TEXT_LANGUAGE},
    {{"Баку", 40378, 49892, SEA}, "Азербайджан", TEXT_LANGUAGE},
    {{"Киев", 50454, 30524, CITY}, "Украина", TEXT_LANGUAGE},
    {{"Кишинёв", 47006, 28858, CITY}, "Молдавия", TEXT_LANGUAGE},
    {{"Рига", 56946, 24106, SEA}, "Латвия", TEXT_LANGUAGE},
    {{"Вильнюс", 54689, 25280, CITY}, "Литва", TEXT_LANGUAGE},
    {{"Таллин", 59437, 24754, SEA}, "Эстония", TEXT_LANGUAGE},
    {{"Варшава", 52230, 21012, CITY}, NULL, TEXT_POLAND},
    {{"Лондон", 51507, -128, CITY}, NULL, TEXT_BRITAIN},
    {{"Берлин", 52520, 13405, CITY}, NULL, TEXT_GERMANY},
    {{"Париж", 48857, 2352, CITY}, NULL, TEXT_FRANCE},
    {{"Прага", 50076, 14438, CITY}, NULL, TEXT_CZECHIA},
    {{"Нью-Йорк", 40713, -74006, CITY}, NULL, TEXT_AMERICA},
    {{"Токио", 35677, 139650, CITY}, NULL, TEXT_JAPAN},
};

enum { CITIES = sizeof cities / sizeof *cities, RUSSIAN = 42, LATIN = CITIES - RUSSIAN };
static const uint8_t first_places[] = {0, 15, 1, 20, 21};
static const uint8_t first_russian[] = {LATIN, LATIN + 4, LATIN + 21, LATIN + 40, LATIN + 41};
_Static_assert(sizeof first_russian == sizeof first_places, "as many places in each language");

/* One letter without its case and accent, for ASCII, Polish and Russian. */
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
    if (c == 0x401 || c == 0x451) /* Ё is typed as Е. */
        return 0x435;
    return (c >= 'A' && c <= 'Z') || (c >= 0x410 && c <= 0x42f) ? c + 32 : c;
}

/* Whether the name, or a later word of it, starts with what was typed. */
static bool name_fits(const char *name, const char *typed)
{
    for (const char *word = name;; word++) {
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
        while (*word && *word != ' ' && *word != '-')
            word++;
        if (!*word)
            return false;
    }
}
