#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_github;
static void press(unsigned code)
{
    stage_press(code, 0);
}
int main(void)
{
    stage_language("pl");
    stage_reply(NULL, OS_OFFLINE);
    stage_open(&app_github);
    CHECK(stage_picture("offline"));
    stage_close();
    stage_reply_text("Arkazzae/SumiOS\ti\tOkładki w Nami\t#42\t42\t@ola\t12 min "
                     "temu\nArkazzae/SumiOS\tp\tWidok albumu\t#43\t43\t@ola\t4 min "
                     "temu\nArkazzae/SumiOS\tx\tTesty firmware\tmain\t123\t@ola\t5 min temu");
    stage_open(&app_github);
    CHECK(stage_picture("list"));
    stage_reply_text("Dajmy okładce 96 × 96 px.\nPasek czasu zmieści się niżej.");
    press(OS_KEY_ENTER);
    CHECK(stage_picture("issue"));
    CHECK(!strcmp(stage_request(NULL, NULL), "0\ti\t42"));
    press(OS_KEY_ESC);
    press(OS_KEY_DOWN);
    stage_reply_text("nami/app.c\t+1\t−1\n  int x = 12;\n- int cover = 76;\n+ int cover = 96;\n  "
                     "draw_art(x, 10, cover);\n  return true;");
    press('d');
    CHECK(stage_picture("code"));
    press(OS_KEY_DOWN);
    press(OS_KEY_UP);
    CHECK(stage_picture("code"));
    press(OS_KEY_ESC);
    stage_reply_text("malformed");
    press('r');
    press(OS_KEY_TAB);
    CHECK(!strcmp(stage_request(NULL, NULL), "1"));
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    stage_language("ru");
    stage_reply_text("a-long-owner/SumiOS\ti\tКлавиатура\t#7\t7\t@ola\t1 ч\n"
                     "a-long-owner/SumiOS\tp\tИсправить поиск в Календаре\t#8\t8\t@ola\t1 ч\n"
                     "a-long-owner/SumiOS\tx\tСборка\tmain\t123\t@ola\t1 ч\n"
                     "a-long-owner/SumiOS\ti\tРадио\t#9\t9\t@ola\t2 ч");
    stage_open(&app_github);
    press(OS_KEY_DOWN);
    CHECK(stage_picture("list-ru"));
    stage_close();
    TEST_END();
}
