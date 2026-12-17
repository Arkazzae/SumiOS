/* The stage itself, where a mistake would hide mistakes in every app. */
#include <math.h>
#include <string.h>

#include "stage/stage.h"
#include "test.h"

typedef struct {
    char text[64];
    int64_t opened;
} probe_t;

static os_key_t last;

static void open(void *app, int64_t now)
{
    probe_t *p = app;
    CHECK(!*p->text);
    p->opened = now;
    os_typing(true);
}

static void close(void *app)
{
    probe_t *p = app;
    os_save("text", p->text, sizeof p->text);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    probe_t *p = app;
    char text[4] = "";
    (void)now;
    last = *key;
    if (os_key_text(key, text))
        strcat(p->text, text);
    return key->code != OS_KEY_ESC;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    probe_t *p = app;
    (void)s;
    return now < p->opened + 1000000 ? now : OS_NEVER;
}

static const os_app_t probe = {SUMIOS_API, sizeof(probe_t), open, close, key, draw};

static void test_life(void)
{
    char text[64] = "";
    stage_open(&probe);
    stage_wait(3000);
    CHECK(stage_drawn() >= 59 && stage_drawn() <= 61); /* One second of frames, then rest. */

    stage_type("Zażółć, Ł");
    CHECK_EQ(last.held, OS_ALT | OS_SHIFT);
    CHECK_EQ(last.kind, OS_RELEASE);
    stage_press(OS_KEY_UP, 0);
    CHECK_EQ(last.held, OS_FN); /* Arrows need Fn while typing. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK_EQ(os_load("text", text, sizeof text), sizeof text);
    CHECK(!strcmp(text, "Zażółć, Ł"));
}

static void test_card(void)
{
    os_entry_t entry;
    stage_file("/a/b.txt", "hello");
    CHECK(os_look("/a/b.txt", &entry) && entry.size == 5);
    CHECK_EQ(entry.changed, 1797516300); /* 17 December 2026, 14:05. */
    stage_time(&(os_time_t){2024, 2, 29, 3, 23, 59, 59, 60});
    stage_file("/a/c.txt", "");
    CHECK(os_look("/a/c.txt", &entry) && entry.size == 0);
    CHECK_EQ(entry.changed, 1709251199);
    stage_time(NULL);
    stage_file("/a/d.txt", "");
    CHECK(os_look("/a/d.txt", &entry) && entry.changed == 0);

    CHECK(os_rename("/a", "/z"));
    CHECK(!os_look("/a/b.txt", &entry) && os_error() == OS_NOT_FOUND);
    CHECK(!strcmp(stage_file_text("/z/b.txt"), "hello"));
    CHECK(!os_remove("/z"));

    char data[2048] = {0};
    stage_card_space(1);
    os_file_t *file = os_open("/z/big", OS_WRITE);
    CHECK(file && !os_write(file, data, sizeof data) && os_error() == OS_FULL);
    stage_card_in(false);
    CHECK(!os_close(file) && os_error() == OS_NO_CARD);
    CHECK(!os_open("/z/b.txt", OS_READ) && os_error() == OS_NO_CARD);
}

/* Every function that apps are promised exists. */
static void test_exports(void)
{
#define EXPORT(name) (void (*)(void)) name,
    static void (*const table[])(void) = {
#include "../sdk/exports.h"
    };
    for (size_t i = 0; i < sizeof table / sizeof *table; i++)
        for (size_t k = 0; k < i; k++)
            CHECK(table[i] != table[k]);
}

static void test_language(void)
{
    CHECK(!strcmp(os_language(), "en"));
    stage_language("pl");
    CHECK(!strcmp(os_language(), "pl"));
    stage_language("en");
}

int main(void)
{
    test_exports();
    test_card();
    test_life();
    test_language();
    TEST_END();
}
