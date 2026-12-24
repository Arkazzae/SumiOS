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
int main(void)
{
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
