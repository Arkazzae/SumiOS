#include "test.h"
#include "stage/stage.h"
extern const os_app_t app_news;
static void press(unsigned code)
{
    stage_press(code, 0);
}
int main(void)
{
    stage_language("pl");
    stage_reply(NULL, OS_OFFLINE);
    stage_open(&app_news);
    CHECK(stage_picture("offline"));
    stage_close();
    stage_reply_text("Rower w mieście\tNowy most dla pieszych otwarty już w sobotę\t9:40\tKładka "
                     "łączy oba brzegi rzeki i skraca drogę przez park o dwa kilometry. Przejazd "
                     "jest już otwarty.\nKuchnia Oli\tDlaczego chleb pęka\t8:15\tWoda\nNiebo nad "
                     "nami\tDziś widać zorzę na północy\twczoraj\tZorza");
    stage_open(&app_news);
    CHECK(stage_picture("sources"));
    press(OS_KEY_ENTER);
    CHECK(stage_picture("list"));
    press(OS_KEY_DOWN);
    CHECK(stage_picture("next"));
    press(OS_KEY_UP);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("read"));
    press(OS_KEY_DOWN);
    CHECK(stage_picture("continued"));
    press(OS_KEY_UP);
    CHECK(stage_picture("read"));
    stage_close();
    stage_open(&app_news);
    stage_reply_text("bad");
    press('r');
    press(OS_KEY_ENTER);
    CHECK(stage_picture("list"));
    press(OS_KEY_ESC);
    stage_reply(NULL, OS_OFFLINE);
    press('r');
    press(OS_KEY_ENTER);
    CHECK(stage_picture("list"));
    stage_close();
    TEST_END();
}
