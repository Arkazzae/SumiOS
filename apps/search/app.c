/* Screens only, to choose from. */
#define field qr_field
#include "../qr/qr.c"
#undef field
#include "look.h"
typedef struct { int state; qr_t qr; } app_t;
static const char asked[] = "zegar słoneczny";
static const char *const recent[] = {"rozkład jazdy kraków", "m5stack cardputer adv", "pogoda w tatrach"};
static const char summary[] = "Przyrząd, który wskazuje porę dnia położeniem cienia rzucanego przez wskazówkę na tarczę z godzinami.";
static const hit_t hits[] = {
    {"Jak zbudować zegar słoneczny", "ogrodowezegary.example", "Tarcza, gnomon i ustawienie na północ krok po kroku, razem z tabelą poprawek dla polskich miast."},
    {"Najstarsze zegary słoneczne w Polsce", "szlakizegarow.example", "Mapa zegarów na kościołach i ratuszach wraz z opisem tarcz."},
    {"Zegar słoneczny do ogrodu", "sklep.example", "Mosiężne i kamienne modele."},
    {"Równanie czasu", "astronomia.example", "Dlaczego cień spieszy się w listopadzie, a spóźnia w lutym."},
};
static void start(void *app, int64_t now) { (void)now; ((app_t *)app)->state = 0; }
static void finish(void *app) { (void)app; }
static bool key(void *app, const os_key_t *k, int64_t now) { (void)now; if (k->code >= 'a' && k->code <= 'z') { ((app_t *)app)->state = (int)k->code - 'a'; return true; } return false; }
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    app_t *a = app;
    (void)now;
    switch (a->state) {
    case 0: draw_start(s, "", NULL, 0, -1); break;
    case 1: draw_start(s, "", recent, 3, -1); break;
    case 2: draw_start(s, "", recent, 3, 1); break;
    case 3: draw_start(s, "jak zrobić zegar słoneczny z drewna", recent, 0, -1); break;
    case 4: draw_waiting(s, asked, 350000); break;
    case 5: draw_waiting(s, asked, 1500000); break;
    case 6: draw_results(s, asked, "Mwmbl", "Zegar słoneczny", summary, hits, 4, -1); break;
    case 7: draw_results(s, asked, "Mwmbl", "Zegar słoneczny", summary, hits, 4, 1); break;
    case 8: draw_hit(s, &hits[0], "https://ogrodowezegary.example/poradnik/jak-zbudowac-zegar-sloneczny", &a->qr, false); break;
    case 9: draw_hit(s, &hits[0], "https://ogrodowezegary.example/poradnik/jak-zbudowac-zegar-sloneczny", &a->qr, true); break;
    case 10: draw_nothing(s, "zegar słonrczny"); break;
    case 11: draw_offline(s, asked); break;
    case 12: draw_refused(s, asked); break;
    case 13: draw_failed(s, asked); break;
    }
    return INT64_MAX;
}
const os_app_t app_search = {SUMIOS_API, sizeof(app_t), start, finish, key, draw};
