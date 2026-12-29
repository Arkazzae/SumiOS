#include "test.h"
#include "stage/stage.h"
extern const os_app_t app_search;
int main(void)
{
    static const char *const names[] = {"01-start", "02-ostatnie", "03-ostatnie-wybrane", "04-pisanie", "05-szukam", "06-szukam-dalej", "07-wyniki", "08-wyniki-wybrany", "09-wynik", "10-kod", "11-nic", "12-brak-sieci", "13-odmowa", "14-brak-odpowiedzi"};
    stage_language("pl");
    stage_open(&app_search);
    for (int i = 0; i < 14; i++) {
        stage_press((unsigned)('a' + i), 0);
        stage_picture(names[i]);
    }
    return 0;
}
