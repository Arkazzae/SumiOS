#include "test.h"
#include "stage/stage.h"
#include <string.h>

extern const os_app_t app_toolkit;

static const char connected[] =
    "name\tStudio 24\nrssi\t-55\nchannel\t6\nsecurity\twpa3\naddress\t192.0.2.15\n"
    "mask\t255.255.255.0\ngateway\t192.0.2.1\ndns\t192.0.2.53\n";

static void key(unsigned code)
{
    stage_press(code, 0);
}

static void asked(const char *action, const char *input)
{
    const char *sent;
    const char *data = stage_request(&sent, NULL);
    CHECK(!strcmp(sent, action));
    CHECK(!strcmp(data, input));
}

static void wifi(void)
{
    stage_language("pl");
    stage_open(&app_toolkit);
    CHECK(stage_picture("wifi-pl"));
    stage_reply_text(connected);
    key(OS_KEY_ENTER);
    asked("info", "");
    CHECK(stage_picture("connection-pl"));
    unsigned drawn = stage_drawn();
    stage_wait(3000);
    CHECK_EQ(stage_drawn(), drawn);
    stage_reply(NULL, OS_OFFLINE);
    key(OS_KEY_ENTER);
    CHECK(stage_picture("offline-pl"));
    stage_reply_text(connected);
    key(OS_KEY_ENTER);
    CHECK(stage_picture("connection-pl"));
    key(OS_KEY_ESC);
    key(OS_KEY_DOWN);
    stage_reply_text("6\t-43\twpa3\tStudio 24\n11\t-47\twpa2\t\n1\t-58\twpa2\tA\n"
                     "2\t-63\twpa2\tB\n6\t-70\topen\tC\n13\t-79\twpa2\tD\n9\t-85\twpa2\tE\n");
    key(OS_KEY_ENTER);
    asked("scan", "");
    CHECK(stage_picture("channels-pl"));
    key(OS_KEY_RIGHT);
    key(OS_KEY_LEFT);
    CHECK(stage_picture("channels-pl"));
    stage_reply_text("15\t-200\twpa2\tX\n");
    key(OS_KEY_ENTER);
    CHECK(stage_picture("invalid-pl"));
    stage_reply_text("");
    key(OS_KEY_ENTER);
    CHECK(stage_picture("empty-pl"));
    key(OS_KEY_ESC);
    key(OS_KEY_DOWN);
    stage_reply_text(connected);
    key(OS_KEY_ENTER);
    for (int i = 0; i < 62; i++) {
        char level[8];
        snprintf(level, sizeof level, "-%d", 46 + i % 7 + (i / 9 % 3) * 12);
        if (i == 32 || i == 33)
            stage_reply(NULL, OS_OFFLINE);
        else
            stage_reply_text(i == 34 ? connected : level);
        stage_wait(1000);
        asked(i == 33 || i == 34 ? "info" : "signal", "");
    }
    CHECK(stage_picture("monitor-pl"));
    stage_reply(NULL, OS_OFFLINE);
    stage_wait(1000);
    CHECK(stage_picture("disconnected-pl"));
    stage_reply_text(connected);
    key(OS_KEY_ENTER);
    stage_reply(NULL, OS_DENIED);
    stage_wait(1000);
    asked("signal", "");
    stage_reply_text(connected);
    stage_wait(1000);
    asked("info", "");
    key(OS_KEY_ESC);
    key(OS_KEY_ESC);
    CHECK(!stage_is_open());
}

static void network(void)
{
    stage_open(&app_toolkit);
    key(OS_KEY_RIGHT);
    CHECK(stage_picture("network-pl"));
    key(OS_KEY_ENTER);
    CHECK(stage_typing());
    CHECK(stage_picture("host-pl"));
    stage_type("bad/name\n");
    CHECK(stage_typing());
    stage_press(OS_KEY_BACKSPACE, OS_CTRL);
    CHECK(stage_picture("host-pl"));
    stage_reply_text(connected);
    key(OS_KEY_ENTER);
    CHECK(!stage_typing());
    asked("ping", "192.0.2.1");
    for (int i = 0; i < 4; i++) {
        const char *replies[] = {"192.0.2.1\t8\t\n", "192.0.2.1\t-\t\n", "192.0.2.1\t12\t\n",
                                 "192.0.2.1\t7\t\n"};
        stage_reply_text(replies[i]);
        stage_wait(i ? 1000 : 50);
        asked("ping", "192.0.2.1");
    }
    CHECK(stage_picture("ping-pl"));
    unsigned drawn = stage_drawn();
    stage_wait(5000);
    CHECK_EQ(stage_drawn(), drawn);
    key(OS_KEY_ESC);
    CHECK(stage_typing());
    stage_reply_text("192.0.2.11\t-\t\n");
    stage_type("studio.test\n");
    for (int i = 0; i < 3; i++) {
        stage_reply_text("192.0.2.11\t-\t\n");
        stage_wait(1000);
    }
    CHECK(stage_picture("loss-pl"));
    key(OS_KEY_ENTER);
    stage_reply_text("192.0.2.11\t5\t\n");
    key(OS_KEY_ENTER);
    asked("ping", "studio.test");
    stage_wait(1050);
    asked("ping", "192.0.2.11");
    key(OS_KEY_ESC);
    key(OS_KEY_ESC);
    CHECK(!stage_typing());
    key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    stage_reply_text("192.0.2.11\n");
    key(OS_KEY_ENTER);
    asked("dns", "studio.test");
    CHECK(stage_picture("dns-pl"));
    key(OS_KEY_ENTER);
    stage_reply_text("192.0.2.11\t5\t\n");
    key(OS_KEY_ENTER);
    CHECK(stage_picture("dns-failure-pl"));
    key(OS_KEY_ESC);
    key(OS_KEY_ESC);
    key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    stage_type("000000000000\n");
    CHECK(stage_typing());
    for (int i = 0; i < 12; i++)
        key(OS_KEY_BACKSPACE);
    stage_type("02:00:00:AB:cd:9f");
    stage_hold(OS_KEY_ENTER, 500);
    CHECK(!stage_typing());
    asked("dns", "studio.test");
    CHECK(stage_picture("confirm-pl"));
    key(OS_KEY_ESC);
    CHECK(stage_typing());
    key(OS_KEY_ENTER);
    stage_reply_text("sent");
    stage_hold(OS_KEY_ENTER, 500);
    asked("wake", "02:00:00:ab:cd:9f");
    CHECK(stage_picture("wake-pl"));
    stage_close();
}

/* What a tool shows while it waits, and when it fails. */
static void subject(unsigned downs, const char *text, int answer, const char *waits,
                    const char *fails)
{
    stage_open(&app_toolkit);
    if (text)
        key(OS_KEY_RIGHT);
    while (downs--)
        key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    if (text)
        stage_type(text);
    if (text && strchr(text, ':'))
        key(OS_KEY_ENTER);
    stage_wait(700);
    CHECK(stage_picture(waits));
    stage_reply(NULL, answer);
    stage_wait(100);
    CHECK(stage_picture(fails));
    stage_close();
}

static void subjects(void)
{
    stage_language("ru");
    subject(0, NULL, OS_OFFLINE, "connection-waits-ru", "connection-offline-ru");
    subject(1, NULL, OS_IN_USE, "channels-wait-ru", "channels-busy-ru");
    subject(2, NULL, OS_FAILED_REQUEST, "monitor-waits-ru", "monitor-failed-ru");
    subject(0, "nas.test\n", OS_OFFLINE, "ping-waits-ru", "ping-offline-ru");
    subject(1, "nas.test\n", OS_DENIED, "dns-waits-ru", "dns-denied-ru");
    subject(2, "02:00:00:ab:cd:9f\n", OS_FAILED_REQUEST, "wake-waits-ru", "wake-failed-ru");
}

static void cancel(void)
{
    stage_language("en");
    stage_open(&app_toolkit);
    key(OS_KEY_ENTER);
    CHECK(stage_picture("first"));
    stage_wait(500);
    CHECK(stage_picture("waiting"));
    key(OS_KEY_ESC);
    stage_reply_text(connected);
    key(OS_KEY_ENTER);
    CHECK(stage_picture("connection"));
    key(OS_KEY_ESC);
    key(OS_KEY_ENTER);
    stage_close();
    stage_language("ru");
    stage_open(&app_toolkit);
    key(OS_KEY_DOWN);
    key(OS_KEY_DOWN);
    CHECK(stage_picture("wifi-ru"));
    stage_reply_text(connected);
    key(OS_KEY_ENTER);
    asked("info", "");
    stage_reply_text("-42");
    stage_wait(1000);
    asked("signal", "");
    key(OS_KEY_ESC);
    key(OS_KEY_TAB);
    key(OS_KEY_UP);
    key(OS_KEY_UP);
    key(OS_KEY_UP);
    stage_reply_text("name\tTest very long network name ABCD\nrssi\t-127\nchannel\t14\n"
                     "security\tother\naddress\t192.168.144.151\nmask\t255.255.255.128\n"
                     "gateway\t192.168.144.129\ndns\t192.168.144.130\n");
    key(OS_KEY_ENTER);
    CHECK(stage_picture("connection-ru"));
    stage_close();
}

int main(void)
{
    stage_services(true);
    wifi();
    network();
    subjects();
    cancel();
    TEST_END();
}
