/* What Settings says when a join with the closed driver fails: the shell with its
 * switch on and the texts of vendor/text, in every language. */
#include <string.h>

#include "../../../components/shell/src/editors.c"
#include "gfx/assets.h"
#include "gfx/font.h"
#include "test.h"
#include "ui/theme.h"

static shell_t sh;
static link_t state;

static ui_field_t after(const char *language, link_reason_t reason, uint8_t code)
{
    static const shell_config_t config = {.wifi = true, .link = &state};
    shell_settings_t s = {.done = true};
    strcpy(s.language, language);
    state = (link_t){.wifi = {.on = true, .connected = -1, .state = LINK_FAILED, .reason = (uint8_t)reason, .code = code}};
    shell_start(&sh, &config, &s);
    sh.edit = EDIT_PASSWORD;
    sh.joining = JOIN_ASKED;
    editor_link(&sh);
    ui_field_t f = {0};
    lines(&sh, &f);
    CHECK(f.alert);
    CHECK(f.line && *f.line && f.note && *f.note);
    int wide = gfx_text_width(UI_FONT_VALUE, f.line, strlen(f.line), 0);
    if (wide > 216)
        printf("%s: \"%s\" is %d px wide\n", language, f.line, wide);
    CHECK(wide <= 216);
    return f;
}

int main(void)
{
    static const struct {
        const char *language, *doubt, *weak, *busy, *refused, *password;
    } said[] = {
        {"en", "Wrong password or poor signal", "Signal too weak, move closer", "The router is busy (5)",
         "The router refused (17)", "That password does not work"},
        {"de", "Passwort oder Signal prüfen", "Signal schwach, näher heran", "Router belegt (5)",
         "Router lehnt ab (17)", "Passwort falsch"},
        {"pl", "Złe hasło albo słaby sygnał", "Za słaby sygnał, podejdź bliżej", "Router jest zajęty (5)",
         "Router odmówił (17)", "To hasło nie pasuje"},
        {"ru", "Неверный пароль или помехи", "Сигнал слаб, подойдите ближе", "Роутер занят (5)",
         "Роутер отказал (17)", "Пароль не подходит"},
        {"es", "Falla la contraseña o la señal", "Señal muy débil, acércate más", "Router ocupado (5)",
         "El router lo rechazó (17)", "Contraseña incorrecta"},
        {"fr", "Mot de passe ou signal à revoir", "Signal faible, rapprochez-vous", "Routeur occupé (5)",
         "Le routeur a refusé (17)", "Ce mot de passe est refusé"},
    };
    for (size_t i = 0; i < sizeof said / sizeof *said; i++) {
        const char *l = said[i].language;
        ui_field_t f = after(l, LINK_DOUBT, 15);
        CHECK(!strcmp(f.line, said[i].doubt));
        const char *fix = f.note;
        /* What is known to be the password alone keeps its own sentence. */
        f = after(l, LINK_WRONG_PASSWORD, 0);
        CHECK(!strcmp(f.line, said[i].password) && f.note == fix);
        f = after(l, LINK_WEAK, 0);
        CHECK(!strcmp(f.line, said[i].weak) && f.note != fix);
        f = after(l, LINK_REFUSED, 5);
        CHECK(!strcmp(f.line, said[i].busy) && f.note != fix);
        f = after(l, LINK_REFUSED, 17);
        CHECK(!strcmp(f.line, said[i].refused));
        after(l, LINK_REFUSED, 255);
        for (int r = 0; r <= LINK_SLOW_CLOCK; r++)
            after(l, (link_reason_t)r, 0);
    }
    TEST_END();
}
