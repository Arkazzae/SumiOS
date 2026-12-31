#pragma once
#include "catalogue.h"

enum { FIRST_FIGURE = BODIES + ITEMS(named), OBJECTS = FIRST_FIGURE + ITEMS(figures) };
static const text_t bodies[] = {TEXT_MOON,   TEXT_VENUS,   TEXT_JUPITER, TEXT_MARS,
                                TEXT_SATURN, TEXT_MERCURY, TEXT_URANUS,  TEXT_NEPTUNE};

static const char *const polish[] = {"Andromeda",
                                     "Pompa",
                                     "Ptak Rajski",
                                     "Wodnik",
                                     "Orzeł",
                                     "Ołtarz",
                                     "Baran",
                                     "Woźnica",
                                     "Wolarz",
                                     "Rylec",
                                     "Żyrafa",
                                     "Rak",
                                     "Psy Gończe",
                                     "Wielki Pies",
                                     "Mały Pies",
                                     "Koziorożec",
                                     "Kil",
                                     "Kasjopeja",
                                     "Centaur",
                                     "Cefeusz",
                                     "Wieloryb",
                                     "Kameleon",
                                     "Cyrkiel",
                                     "Gołąb",
                                     "Warkocz Bereniki",
                                     "Korona Południowa",
                                     "Korona Północna",
                                     "Kruk",
                                     "Puchar",
                                     "Krzyż Południa",
                                     "Łabędź",
                                     "Delfin",
                                     "Złota Ryba",
                                     "Smok",
                                     "Źrebię",
                                     "Erydan",
                                     "Piec",
                                     "Bliźnięta",
                                     "Żuraw",
                                     "Herkules",
                                     "Zegar",
                                     "Hydra",
                                     "Wąż Wodny",
                                     "Indianin",
                                     "Jaszczurka",
                                     "Lew",
                                     "Mały Lew",
                                     "Zając",
                                     "Waga",
                                     "Wilk",
                                     "Ryś",
                                     "Lutnia",
                                     "Góra Stołowa",
                                     "Mikroskop",
                                     "Jednorożec",
                                     "Mucha",
                                     "Węgielnica",
                                     "Oktant",
                                     "Wężownik",
                                     "Orion",
                                     "Paw",
                                     "Pegaz",
                                     "Perseusz",
                                     "Feniks",
                                     "Malarz",
                                     "Ryby",
                                     "Ryba Południowa",
                                     "Rufa",
                                     "Kompas",
                                     "Sieć",
                                     "Strzała",
                                     "Strzelec",
                                     "Skorpion",
                                     "Rzeźbiarz",
                                     "Tarcza",
                                     "Głowa Węża",
                                     "Ogon Węża",
                                     "Sekstant",
                                     "Byk",
                                     "Luneta",
                                     "Trójkąt",
                                     "Trójkąt Południowy",
                                     "Tukan",
                                     "Wielka Niedźwiedzica",
                                     "Mała Niedźwiedzica",
                                     "Żagiel",
                                     "Panna",
                                     "Ryba Latająca",
                                     "Lisek"};
_Static_assert(ITEMS(polish) == ITEMS(figures), "One label per figure");

static const char *object_name(int i, const char *lang)
{
    if (i < BODIES)
        return text_in(lang, bodies[i]);
    bool pl = !strcmp(lang, "pl");
    if (i >= FIRST_FIGURE)
        return pl ? polish[i - FIRST_FIGURE] : figures[i - FIRST_FIGURE].name;
    const char *name = named[i - BODIES].name;
    if (pl) {
        if (!strcmp(name, "Sirius"))
            return "Syriusz";
        if (!strcmp(name, "Vega"))
            return "Wega";
        if (!strcmp(name, "Polaris"))
            return "Gwiazda Polarna";
        if (!strcmp(name, "Arcturus"))
            return "Arktur";
        if (!strcmp(name, "Betelgeuse"))
            return "Betelgeza";
    }
    return name;
}

/* Decode the octahedron once on opening. Store the Cartesian directions
 * at 16 bits per component so all 5,044 stars fit in ordinary app RAM. */
static void unpack(int16_t xyz[3], uint32_t code)
{
    float x = (int)(code >> 20) * 2 - 4095, y = (int)(code >> 8 & 4095) * 2 - 4095;
    float z = 4095 - fabsf(x) - fabsf(y);
    if (z < 0) {
        x += x < 0 ? -z : z;
        y += y < 0 ? -z : z;
    }
    ray_t v = scale(unit((ray_t){x, y, z}), 32767);
    xyz[0] = (int16_t)v.x;
    xyz[1] = (int16_t)v.y;
    xyz[2] = (int16_t)v.z;
}

static inline ray_t direction(const int16_t p[3])
{
    return (ray_t){p[0], p[1], p[2]};
}
