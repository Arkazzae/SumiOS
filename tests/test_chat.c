#include <string.h>

#include "../components/system/src/chat_wire.h"
#include "../components/system/src/fat.h"
#include "test.h"

static chat_profile_t profile;

static bool load(unsigned selected, const char *input)
{
    char copy[CHAT_CONFIG + 1];
    strcpy(copy, input);
    return chat_profile(&profile, selected, copy);
}

static void profiles(void)
{
    const char *all =
        "[google]\r\nmodel=gemini\r\nkey=abc\r\n\r\n"
        "[custom]\nurl=https://example.test/endpoint\nmodel=demo\n"
        "[openai]\nmodel=gpt\nkey=def\n"
        "[anthropic]\nmodel=claude\nkey=ghi\n"
        "[ollama]\nurl=http://192.168.1.20:11434/v1/chat/completions\nmodel=qwen3:8b";
    CHECK(load(OS_CHAT_GOOGLE, all));
    CHECK(!strcmp(profile.authorization, "Bearer abc"));
    CHECK(!strcmp(profile.settings.url,
                  "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions"));
    CHECK(load(OS_CHAT_CUSTOM, all));
    CHECK(!profile.settings.key && !*profile.authorization);
    CHECK(!strcmp(profile.settings.url, "https://example.test/endpoint"));
    CHECK(load(OS_CHAT_OPENAI, all));
    CHECK(!strcmp(profile.authorization, "Bearer def"));
    CHECK(!strcmp(profile.settings.url, "https://api.openai.com/v1/chat/completions"));
    CHECK(load(OS_CHAT_ANTHROPIC, all));
    CHECK(!strcmp(profile.authorization, "Bearer ghi"));
    CHECK(!strcmp(profile.settings.url, "https://api.anthropic.com/v1/chat/completions"));
    CHECK(load(OS_CHAT_OLLAMA, all));
    CHECK(!profile.settings.key && !*profile.authorization);
    CHECK(!strcmp(profile.settings.model, "qwen3:8b"));
    CHECK(!load(OS_CHAT_PROFILES, all));
    CHECK(!load(OS_CHAT_OPENAI, ""));
    CHECK(!load(OS_CHAT_OPENAI, "[openai]\nmodel=m\n[google]\nmodel=g\nkey=k"));
    CHECK(!load(OS_CHAT_OPENAI, "[openai]\nurl=https://evil.test/e\nmodel=m\nkey=k"));
    CHECK(!load(OS_CHAT_OPENAI, "[openai]\nmodel=m\nkey=k\n[openai]\nmodel=g\nkey=k"));
    CHECK(!load(OS_CHAT_CUSTOM, "url=http://192.168.1.1/c\nmodel=m"));
    CHECK(!load(OS_CHAT_CUSTOM, "url=https://a@b/c\nmodel=m"));
    CHECK(!load(OS_CHAT_CUSTOM, "url=https://a/b?key=k\nmodel=m"));
    CHECK(!load(OS_CHAT_CUSTOM, "url=https://a/b\nmodel=m\nkey=k\rX:y"));
    CHECK(!load(OS_CHAT_CUSTOM, "url=https://a/b\nmodel=m\nkey=k\nX:y"));
    CHECK(load(OS_CHAT_CUSTOM, "url=https://a/b\nmodel=m\nkey=k"));
    CHECK(!strcmp(profile.authorization, "Bearer k"));
    CHECK(!load(OS_CHAT_OLLAMA, "[ollama]\nurl=http://10.0.0.1/c\nmodel=m\nkey=k"));
    const char *bad[] = {"10.0.0.1@evil", "127.0.0.1", "172.32.0.1", "172.15.1.1", "169.254.0.1",
                         "192.168.1.2.evil", "10.1", "010.0.0.1", "10.0.0.256", "10.0.0.1:65536",
                         "10.0.0.1:0", "10.0.0.1#evil", "10.0.0.1%00", "192.168.1.a"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        char cfg[128];
        snprintf(cfg, sizeof cfg, "[ollama]\nurl=http://%s/c\nmodel=test", bad[i]);
        CHECK(!load(OS_CHAT_OLLAMA, cfg));
    }
    CHECK(load(OS_CHAT_OLLAMA, "[ollama]\nurl=http://172.31.0.1/c\nmodel=m"));
    CHECK(!path_usable("/chat.txt"));
    CHECK(!path_usable("/ChaT.TXT.   "));
    CHECK(!path_usable("/chat~1.txt"));
    CHECK(!path_usable("/link.txt"));
    CHECK(!path_usable("/ACCOUNTS"));
    CHECK(!path_usable("/accounts/mail.ini"));
    CHECK(!path_usable("/Accounts. /portal.key"));
    CHECK(!path_usable("/accoun~1/portal.crt"));
    CHECK(path_usable("/notes/accounts/test.txt"));
    CHECK(!path_usable("/LINK.TXT.   "));
    CHECK(!path_usable("/link~1.txt"));
    CHECK(path_usable("/notes/link.txt"));
    CHECK(!path_usable("/\\chat.txt"));
    CHECK(!path_usable("/chat.txt\t"));
    CHECK(path_usable("/chat/0-1.dat"));
}

static void body(void)
{
    char request[CHAT_BODY];
    os_chat_message_t m[] = {{false, "A"}, {true, "Ż"}, {false, "a\n\t\"\\"}};
    CHECK(chat_body(request, "m", m, 3));
    CHECK(!strcmp(request, "{\"model\":\"m\",\"stream\":true,\"messages\":["
                           "{\"role\":\"user\",\"content\":\"A\"},"
                           "{\"role\":\"assistant\",\"content\":\"Ż\"},"
                           "{\"role\":\"user\",\"content\":\"a\\n\\t\\\"\\\\\"}]}"));
    CHECK(!chat_body(request, "m", m, 0));
    CHECK(!chat_body(request, "m", m, 2));
    CHECK(!chat_body(request, "m", m, OS_CHAT_MESSAGES + 1));
    char text[OS_CHAT_CONTEXT + 2];
    memset(text, '"', sizeof text);
    text[sizeof text - 1] = 0;
    m->text = text;
    CHECK(!chat_body(request, "m", m, 1));
    text[OS_CHAT_CONTEXT] = 0;
    CHECK(chat_body(request, "m", m, 1));
    m->text = "\xc0\xaf";
    CHECK(!chat_body(request, "m", m, 1));
}

static os_chat_state_t parse(chat_reader_t *r, const char *input, size_t step)
{
    memset(r, 0, sizeof *r);
    size_t n = strlen(input);
    for (size_t i = 0; i < n; i += step) {
        os_chat_state_t state = chat_feed(r, input + i, n - i < step ? n - i : step);
        if (state != OS_CHAT_LOADING)
            return state;
    }
    return chat_end(r);
}

#define DELTA(x) "data: {\"choices\":[{\"delta\":{\"content\":\"" x "\"}}]}\r\n\r\n"
#define FINISH "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
#define STOP "data: [DONE]\n\n"

static void response(void)
{
    chat_reader_t r;
    const char *good = ": keep-alive\n\n" DELTA("ż") DELTA("\\ud83c\\udf0d") STOP;
    for (size_t i = 1; i <= strlen(good); ++i) {
        CHECK_EQ(parse(&r, good, i), OS_CHAT_DONE);
        CHECK(!strcmp(r.reply, "ż🌍"));
    }
    CHECK_EQ(parse(&r, DELTA("x"), 1), OS_CHAT_FAILED);
    CHECK_EQ(parse(&r, DELTA("x") FINISH, 1), OS_CHAT_DONE);
    CHECK_EQ(parse(&r, DELTA("x") FINISH "data: {", 1), OS_CHAT_FAILED);
    CHECK_EQ(parse(&r, DELTA("\xff") STOP, 1), OS_CHAT_FAILED);
    CHECK_EQ(parse(&r, DELTA("x") "data: {\"error\":{}}\n" STOP, 1), OS_CHAT_FAILED);
    CHECK_EQ(parse(&r, STOP, 1), OS_CHAT_FAILED);
    CHECK_EQ(parse(&r, "{\"error\":{}}", 1), OS_CHAT_FAILED);
    CHECK_EQ(parse(&r, "{\"choices\":[{\"message\":{\"content\":\"Zażółć\"}}]}", 1), OS_CHAT_DONE);
    CHECK(!strcmp(r.reply, "Zażółć"));
    char big[4096];
    snprintf(big, sizeof big, "{\"choices\":[{\"message\":{\"content\":\"%02047d\"}}]}", 1);
    CHECK_EQ(parse(&r, big, 7), OS_CHAT_DONE);
    CHECK_EQ(r.used, OS_CHAT_REPLY - 1);
    snprintf(big, sizeof big, DELTA("%02047d") DELTA("x") STOP, 1);
    CHECK_EQ(parse(&r, big, 7), OS_CHAT_LIMIT);
    memset(&r, 0, sizeof r);
    CHECK_EQ(chat_feed(&r, "", CHAT_WIRE + 1), OS_CHAT_LIMIT);
}

int main(void)
{
    profiles();
    body();
    response();
    TEST_END();
}
