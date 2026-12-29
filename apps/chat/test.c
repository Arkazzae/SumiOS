#include <string.h>

#include "stage/stage.h"
#include "test.h"
#include "words.h"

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

static void expect_file(const char *path, const void *data, size_t n)
{
    size_t size;
    const void *bytes = stage_file_bytes(path, &size);
    CHECK(bytes && size == n && !memcmp(data, bytes, n));
}

static void delete_first(void)
{
    press(OS_KEY_TAB);
    press(OS_KEY_DELETE);
    press(OS_KEY_ENTER);
}

static void exchanged_card(void)
{
    static const char path[] = "/chat/4-1.dat", temp[] = "/chat/4-1.new";
    stage_forget();
    stage_chat("reply", OS_CHAT_DONE);
    CHECK(os_remove(path));
    CHECK(os_remove("/chat/4-2.dat"));
    CHECK(os_remove("/chat/4-3.dat"));
    stage_open(&app_chat);
    stage_type("question\n");
    size_t size;
    const void *bytes = stage_file_bytes(path, &size);
    char original[64], other[64];
    if (!bytes || size < 2 || size > sizeof original) {
        CHECK(false);
        return;
    }
    memcpy(original, bytes, size);
    memcpy(other, bytes, size);
    other[size - 2] = 'X'; /* Same header, same byte count, different text. */
    stage_bytes(path, other, size);
    stage_type("save\n");
    expect_file(path, other, size);
    size_t unused;
    CHECK(!stage_file_bytes(temp, &unused));
    stage_bytes(path, original, size);
    press(OS_KEY_TAB);
    press(OS_KEY_DELETE);
    stage_bytes(path, other, size);
    press(OS_KEY_ENTER);
    expect_file(path, other, size);
    stage_close();

    /* An absent file on another card must not receive the old transcript. */
    stage_open(&app_chat);
    CHECK(os_remove(path));
    stage_type("new card\n");
    CHECK(!stage_file_bytes(path, &unused));
    stage_close();

    /* A replacement card can also contain a pending recovery in a free slot. */
    stage_open(&app_chat);
    stage_bytes(temp, original, size);
    stage_type("new question\n");
    delete_first();
    expect_file(temp, original, size);
    CHECK(!stage_file_bytes(path, &unused));
    stage_close();

    /* A lone temporary record is recovered. A second one is a conflict. */
    stage_open(&app_chat);
    expect_file(path, original, size);
    CHECK(!stage_file_bytes(temp, &unused));
    stage_bytes(temp, other, size);
    stage_type("retry\n");
    delete_first();
    expect_file(path, original, size);
    expect_file(temp, other, size);
    stage_close();
    stage_open(&app_chat);
    stage_type("still protected\n");
    expect_file(temp, other, size);
    CHECK(os_remove(temp));
    stage_card_space(0);
    stage_type("full\n");
    expect_file(path, original, size);
    CHECK(!stage_file_bytes(temp, &unused));
    stage_card_space(32);
    stage_type("retry\n");
    CHECK(stage_file_bytes(path, &unused) && unused > size);
    delete_first();
    CHECK(!stage_file_bytes(path, &unused));
    stage_close();

    /* Even an unreadable record must match the one the user saw. */
    stage_file(path, "broken");
    stage_open(&app_chat);
    stage_file(path, "edited");
    delete_first();
    expect_file(path, "edited", 6);
    stage_file(path, "broken");
    press(OS_KEY_DELETE);
    press(OS_KEY_ENTER);
    CHECK(!stage_file_bytes(path, &unused));
    stage_close();
    stage_file(temp, "partial");
    stage_open(&app_chat);
    stage_file(temp, "changed");
    delete_first();
    expect_file(temp, "changed", 7);
    stage_file(temp, "partial");
    press(OS_KEY_DELETE);
    press(OS_KEY_ENTER);
    CHECK(!stage_file_bytes(temp, &unused));
    stage_close();

    char huge[8192] = {0};
    stage_bytes(path, huge, sizeof huge);
    stage_open(&app_chat);
    delete_first();
    expect_file(path, huge, sizeof huge);
    stage_close();
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_START, OS_FONT_19_BOLD, 224, 0},
        {TEXT_ASK, OS_FONT_15, 175, 0},
        {TEXT_MISSING, OS_FONT_14_BOLD, 216, 0},
        {TEXT_BUSY, OS_FONT_14_BOLD, 216, 0},
        {TEXT_OFFLINE, OS_FONT_14_BOLD, 216, 0},
        {TEXT_FAILED, OS_FONT_14_BOLD, 216, 0},
        {TEXT_AUTH, OS_FONT_14_BOLD, 216, 0},
        {TEXT_LIMIT, OS_FONT_14_BOLD, 216, 0},
        {TEXT_LENGTH, OS_FONT_14_BOLD, 216, 0},
        {TEXT_CANCEL, OS_FONT_14_BOLD, 216, 0},
        {TEXT_SAVE, OS_FONT_14_BOLD, 216, 0},
        {TEXT_PREFS, OS_FONT_14_BOLD, 216, 0},
        {TEXT_REMOVE, OS_FONT_14_BOLD, 216, 0},
        {TEXT_ERROR, OS_FONT_14_BOLD, 216, 0},
        {TEXT_PROFILE, OS_FONT_14_BOLD, 216, 0},
        {TEXT_FULL, OS_FONT_14_BOLD, 216, 0},
        {TEXT_SHORT, OS_FONT_14_BOLD, 216, 0},
        {TEXT_PROFILE_SAVE, OS_FONT_14_BOLD, 216, 0},
        {TEXT_CUSTOM, OS_FONT_12, 105, 0},
        {TEXT_HINT, OS_FONT_12, 110, 0},
        {TEXT_GO, OS_FONT_12, 110, 0},
        {TEXT_NEW, OS_FONT_12, 64, 0},
        {TEXT_DELETE, OS_FONT_12, 84, 0},
        {TEXT_DAMAGE, OS_FONT_15_BOLD, 148, 0},
        {TEXT_TODAY, OS_FONT_14, 60, 0},
        {TEXT_SETTINGS, OS_FONT_15_BOLD, 216, 0},
        {TEXT_SETTINGS, OS_FONT_19_BOLD, 216, 0},
        {TEXT_PROVIDER, OS_FONT_19_BOLD, 216, 0},
        {TEXT_PROVIDER, OS_FONT_15_BOLD, 87, 0},
        {TEXT_CUSTOM, OS_FONT_14, 121, 0},
        {TEXT_THEME, OS_FONT_15_BOLD, 100, 0},
        {TEXT_LIGHT, OS_FONT_14, 108, 0},
        {TEXT_DARK, OS_FONT_14, 108, 0},
        {TEXT_MORE, OS_FONT_14, 216, 0},
        {TEXT_WARN, OS_FONT_15, 216, 2},
        {TEXT_RELOAD, OS_FONT_12, 216, 0},
    };
    static const text_place_t date[] = {{TEXT_YESTERDAY, OS_FONT_14, 60, 0}};
    WORDS_FIT(places);
    WORDS_FIT_BUT("en", date);
    both_fit(TEXT_KEY, OS_FONT_15_BOLD, TEXT_FROM, OS_FONT_14, 216);
    both_fit(TEXT_KEY, OS_FONT_15_BOLD, TEXT_NONE, OS_FONT_14, 216);
    both_fit(TEXT_URL, OS_FONT_15_BOLD, TEXT_UNSET, OS_FONT_14, 216);
    both_fit(TEXT_MODEL, OS_FONT_15_BOLD, TEXT_UNSET, OS_FONT_14, 216);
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
    exchanged_card();
    words();
    TEST_END();
}
