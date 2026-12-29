#include "test.h"
#include "stage/stage.h"
#include <string.h>
extern const os_app_t app_ftp;
static void press(unsigned code)
{
    stage_press(code, 0);
}
static void list(void)
{
    stage_reply_text("Praca\tdir\t0\nnotatki.txt\tfile\t3\nzdjecie.bmp\tfile\t42770");
}
static void longest_path(void)
{
    char folder[129], file[129], row[160], expected[420];
    memset(folder, 'd', 128);
    memset(file, 'f', 128);
    folder[128] = file[128] = 0;
    stage_reply_text("Dom\tFTPS");
    stage_open(&app_ftp);
    /* A 255-byte directory, a 128-byte filename and a 16 MiB transfer. */
    snprintf(row, sizeof row, "%s\tdir\t0", folder);
    stage_reply_text(row);
    press(OS_KEY_ENTER);
    snprintf(row, sizeof row, "%.126s\tdir\t0", folder);
    stage_reply_text(row);
    press(OS_KEY_ENTER);
    snprintf(row, sizeof row, "%s\tfile\t16777216", file);
    stage_reply_text(row);
    press(OS_KEY_ENTER);
    press(OS_KEY_ENTER);
    press(OS_KEY_ENTER);
    snprintf(expected, sizeof expected, "0\n%s/%.126s/%s\n16777216", folder, folder, file);
    const char *op;
    const char *args = stage_request(&op, NULL);
    CHECK(!strcmp(op, "get") && !strcmp(args, expected));
    stage_close();
}
/* Opens the app and lets it wait: no word before 0.4 s, then the reason. */
static void waits(const os_app_t *app)
{
    stage_services(true);
    stage_open(app);
    CHECK(stage_picture("first"));
    stage_wait(350);
    CHECK(stage_picture("first"));
    stage_wait(100);
    CHECK(stage_picture("loading"));
    press(OS_KEY_ESC); /* Stops waiting, and does not claim that there is nothing. */
    CHECK(stage_is_open() && stage_picture("cancelled"));
    stage_services(false);
    stage_close();
}
static void opened(const os_app_t *app, const char *language, int answer, const char *picture)
{
    stage_language(language);
    stage_reply(NULL, answer);
    stage_open(app);
    CHECK(stage_picture(picture));
    stage_close();
}
/* The folder of a server, and the one on the card. */
static void bare_folders(void)
{
    stage_language("ru");
    stage_services(true);
    stage_reply_text("Dom\tFTPS\nNAS\tFTPS");
    stage_open(&app_ftp);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("folder-first"));
    stage_wait(450);
    CHECK(stage_picture("folder-loading-ru"));
    stage_reply(NULL, OS_FAILED_REQUEST);
    stage_wait(150);
    CHECK(stage_picture("folder-failed-ru"));
    stage_reply_text("");
    press('r');
    stage_wait(150);
    CHECK(stage_picture("folder-empty-ru"));
    press(OS_KEY_TAB);
    CHECK(stage_picture("card-empty-ru"));
    stage_card_in(false);
    press('r');
    CHECK(stage_picture("no-card-ru"));
    stage_close();
    stage_card_in(true);
    stage_services(false);
}
int main(void)
{
    waits(&app_ftp);
    opened(&app_ftp, "pl", OS_UNCONFIGURED, "setup-pl");
    opened(&app_ftp, "en", OS_OFFLINE, "offline");
    bare_folders();
    stage_language("pl");
    stage_services(true);
    stage_reply_text("Dom\tFTPS");
    stage_open(&app_ftp);
    /* The only server opens by itself. */
    const char *op;
    CHECK(!strcmp(stage_request(&op, NULL), "0\n") && !strcmp(op, "list"));
    list();
    press(OS_KEY_ENTER);
    CHECK(stage_picture("folder"));
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("get"));
    press(OS_KEY_ENTER);
    const char *args = stage_request(&op, NULL);
    CHECK(!strcmp(op, "get") && !strcmp(args, "0\nnotatki.txt\n3"));
    /* File IO now belongs to the service, just as on a Portal transfer. */
    stage_file("/ftp/notatki.txt", "abc");
    stage_reply_text("");
    stage_wait(140);
    list();
    stage_wait(140);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    press(OS_KEY_ENTER);
    CHECK(!strcmp(stage_file_text("/ftp/notatki.txt"), "abc"));
    press(OS_KEY_DELETE);
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    press(OS_KEY_ENTER);
    args = stage_request(&op, NULL);
    CHECK(!strcmp(op, "put") && !strcmp(args, "0\nnotatki.txt\n3"));
    stage_reply_text("");
    stage_wait(140);
    stage_close();
    longest_path();
    TEST_END();
}
