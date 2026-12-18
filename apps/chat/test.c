#include <string.h>

#include "stage/stage.h"
#include "test.h"

extern const os_app_t app_chat;

static void press(unsigned code)
{
    stage_press(code, 0);
}

static void down(unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        press(OS_KEY_DOWN);
}

static void setup(unsigned chats)
{
    press(OS_KEY_TAB);
    down(chats);
    press(OS_KEY_ENTER);
}

static void conversation(void)
{
    stage_language("pl");
    stage_open(&app_chat);
    CHECK(stage_picture("start"));
    CHECK(stage_typing());
    stage_type("Ile gotować jajko?\n");
    CHECK_EQ(stage_chat_sent(NULL), 0);
    setup(0);
    CHECK(stage_picture("setup"));
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("help"));
    press(OS_KEY_ESC);
    press(OS_KEY_ESC);
    press(OS_KEY_ESC);
    stage_chat("Cztery minuty od wrzenia, jeśli jest prosto z lodówki. Potem", OS_CHAT_LOADING);
    press(OS_KEY_ENTER);
    CHECK(!stage_typing());
    CHECK(stage_picture("talk"));
    os_chat_message_t messages[OS_CHAT_MESSAGES];
    CHECK_EQ(stage_chat_sent(messages), 1);
    CHECK(!strcmp(messages[0].text, "Ile gotować jajko?"));
    stage_chat("Cztery minuty od wrzenia, jeśli jest prosto z lodówki. Potem zimna woda.",
               OS_CHAT_DONE);
    stage_wait(120);
    CHECK(stage_typing());
    setup(1);
    CHECK(stage_picture("configured"));
    down(4);
    press(OS_KEY_ENTER);
    stage_close();
    stage_open(&app_chat);
    CHECK(stage_picture("light"));
    stage_chat(NULL, OS_CHAT_OFFLINE);
    stage_type("A w gołrach?");
    for (int i = 0; i < 5; i++)
        press(OS_KEY_LEFT);
    press(OS_KEY_BACKSPACE);
    press(OS_KEY_BACKSPACE);
    stage_type("ó");
    press(OS_KEY_ENTER);
    CHECK_EQ(stage_chat_sent(messages), 3);
    CHECK(!messages[0].assistant && messages[1].assistant && !messages[2].assistant);
    CHECK(!strcmp(messages[2].text, "A w górach?"));
    CHECK(stage_picture("offline"));
    stage_chat("Partial", OS_CHAT_LOADING);
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    CHECK(stage_typing());
    CHECK_EQ(os_chat_read(NULL, 0), OS_CHAT_IDLE);
    stage_chat("Dłużej.", OS_CHAT_DONE);
    press(OS_KEY_ENTER);
    CHECK_EQ(stage_chat_sent(messages), 3);
    CHECK(!strcmp(messages[2].text, "A w górach?"));
    setup(1);
    down(4);
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    stage_type("nTrasa na rower\n");
    CHECK_EQ(stage_chat_sent(NULL), 1);
    press(OS_KEY_TAB);
    stage_type("nPrezent dla Oli\n");
    press(OS_KEY_TAB);
    CHECK(stage_picture("list"));
    press('n');
    CHECK(!stage_typing());
    press(OS_KEY_DELETE);
    press(OS_KEY_ESC);
    CHECK(stage_picture("list"));
    press(OS_KEY_DELETE);
    press(OS_KEY_ENTER);
    size_t size;
    CHECK(!stage_file_bytes("/chat/4-3.dat", &size));
    press(OS_KEY_ENTER);
    stage_type("more\n");
    CHECK_EQ(stage_chat_sent(messages), 3);
    CHECK(!strcmp(messages[0].text, "Trasa na rower"));
    stage_close();
}

static void profiles(void)
{
    stage_language("en");
    stage_open(&app_chat);
    for (unsigned i = 0; i < OS_CHAT_PROFILES; i++) {
        setup(i ? 1 : 2);
        press(OS_KEY_ENTER);
        if (!i)
            CHECK(stage_picture("providers"));
        press(OS_KEY_DOWN);
        press(OS_KEY_ENTER);
        stage_close();
        stage_open(&app_chat);
        uint8_t provider;
        CHECK_EQ(os_load("provider", &provider, 1), 1);
        CHECK_EQ(provider, i);
        stage_type("Hello\n");
        CHECK_EQ(stage_chat_sent(NULL), i == OS_CHAT_CUSTOM ? 5 : 1);
        char path[24];
        snprintf(path, sizeof path, "/chat/%u-1.dat", i);
        size_t size;
        CHECK(stage_file_bytes(path, &size) && size > 16);
    }
    stage_chat_profile(OS_CHAT_CUSTOM, "https://another.test/api", "demo", false);
    stage_type("Never send\n");
    CHECK_EQ(stage_chat_sent(NULL), 5);
    CHECK(stage_picture("changed"));
    stage_close();
    stage_forget();
}

static void limits(void)
{
    stage_chat("OK", OS_CHAT_DONE);
    stage_open(&app_chat);
    press(OS_KEY_TAB);
    press('n');
    for (int i = 0; i < 260; i++)
        press(0x105);
    press(OS_KEY_ENTER);
    os_chat_message_t messages[OS_CHAT_MESSAGES];
    CHECK_EQ(stage_chat_sent(messages), 1);
    CHECK_EQ(strlen(messages[0].text), 512);
    for (int i = 0; i < 20; i++)
        stage_type("again\n");
    CHECK_EQ(stage_chat_sent(messages), OS_CHAT_MESSAGES);
    char reply[OS_CHAT_REPLY];
    memset(reply, 'x', sizeof reply - 1);
    reply[sizeof reply - 1] = 0;
    stage_chat(reply, OS_CHAT_DONE);
    for (int i = 0; i < 4; i++)
        stage_type("long\n");
    CHECK_EQ(stage_chat_sent(messages), 1);
    press(OS_KEY_UP);
    CHECK(stage_picture("scroll"));
    press(OS_KEY_ESC);
    stage_card_space(0);
    stage_chat("Short", OS_CHAT_DONE);
    stage_type("no space\n");
    CHECK(stage_picture("full"));
    stage_close();
    stage_card_space(32);
    stage_file("/chat/4-3.dat", "SC01invalid data and no terminator");
    stage_open(&app_chat);
    press(OS_KEY_TAB);
    CHECK(stage_picture("damaged"));
    stage_close();
}

int main(void)
{
    conversation();
    profiles();
    limits();
    stage_forget();
    stage_chat("Local", OS_CHAT_DONE);
    for (unsigned i = 1; i < OS_CHAT_PROFILES; i++)
        stage_chat_profile(i, NULL, NULL, false);
    stage_open(&app_chat);
    stage_type("Only Ollama\n");
    CHECK_EQ(stage_chat_sent(NULL), 3);
    stage_close();
    TEST_END();
}
