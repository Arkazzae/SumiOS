/* The list of apps for an ending, the paths that may be handed over, and the note. */
#include "system/opener.h"

#include <stdio.h>
#include <string.h>

#include "sumios/files.h"
#include "test.h"

_Static_assert(OPENER_PATH == OS_PATH_MAX + 1, "a path of the SDK");

static const opener_known_t known[] = {
    {"epub", "reader", "Reader", "pl\0Czytnik\0"},
    {"gb", "gameboy", "Game Boy", NULL},
    {"txt", "editor", "Editor", NULL},
    {"txt", "reader", "Reader", "pl\0Czytnik\0"},
    {NULL, NULL, NULL, NULL},
};
static const char *there[8];

static bool installed(const char *id)
{
    for (int i = 0; i < 8 && there[i]; i++)
        if (!strcmp(there[i], id))
            return true;
    return false;
}

/* The list as "id+" for official, "id" for the rest, with | before each new state. */
static const char *shown(const opener_list_t *l)
{
    static char out[400];
    int n = 0, state = 0;
    out[0] = 0;
    for (int i = 0; i < l->count; i++) {
        for (; state < (int)l->list[i].state; state++)
            n += snprintf(out + n, sizeof out - (size_t)n, "| ");
        n += snprintf(out + n, sizeof out - (size_t)n, "%s%s ", l->list[i].id,
                      l->list[i].official ? "+" : "");
    }
    return out;
}

#define SHOWS(want)                                                    \
    do {                                                               \
        if (strcmp(shown(&l), want)) {                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, shown(&l));      \
            test_failures++;                                           \
        }                                                              \
    } while (0)

static void lists(void)
{
    opener_list_t l;
    opener_start(&l, "txt", known);
    memset(there, 0, sizeof there);
    opener_missing(&l, installed);
    SHOWS("| | editor+ reader+ ");
    CHECK(!strcmp(opener_find(&l, "reader")->names + 3, "Czytnik"));
    CHECK(!opener_find(&l, "gameboy"));

    /* Official first, then the id, whatever the order they were found in. */
    opener_start(&l, "txt", known);
    there[0] = "reader";
    opener_add(&l, "zeta", "Zeta", NULL, "txt\0", false);
    opener_add(&l, "alpha", "Alpha", NULL, "epub\0txt\0", false);
    opener_add(&l, "words", "Words", NULL, "txt\0", true);
    opener_add(&l, "reader", "Reader", NULL, "epub\0", true); /* Too old for txt. */
    opener_add(&l, "music", "Music", NULL, "mp3\0", true);
    opener_add(&l, "plain", "Plain", NULL, NULL, true);
    opener_add(&l, "near", "Near", NULL, "txt2\0tx\0", true);
    opener_missing(&l, installed);
    SHOWS("words+ alpha zeta | reader+ | editor+ ");

    /* No id twice, and the first one added stays. */
    opener_add(&l, "alpha", "Other", NULL, "txt\0", true);
    opener_add(&l, "editor", "Editor", NULL, "txt\0", true);
    SHOWS("words+ alpha zeta | reader+ | editor+ ");
    CHECK(!strcmp(opener_find(&l, "alpha")->name, "Alpha"));

    /* An app of the table that names the ending itself is ready. An ending nobody opens has no apps. */
    opener_start(&l, "txt", known);
    opener_add(&l, "reader", "Reader", NULL, "epub\0txt\0", true);
    SHOWS("reader+ ");
    opener_start(&l, "zip", known);
    opener_missing(&l, installed);
    CHECK_EQ(l.count, 0);

    /* Too many: the best ones stay. */
    static char ids[20][8];
    opener_start(&l, "txt", known);
    memset(there, 0, sizeof there);
    opener_missing(&l, installed);
    for (int i = 19; i >= 0; i--) {
        snprintf(ids[i], sizeof ids[i], "x%02d", i);
        opener_add(&l, ids[i], ids[i], NULL, "txt\0", i == 19);
    }
    SHOWS("x19+ x00 x01 x02 x03 x04 x05 x06 x07 x08 x09 x10 ");
}

static void paths(void)
{
    static const struct {
        const char *path, *ending;
    } good[] = {{"/a.txt", "txt"},        {"/books/Quo Vadis.EPUB", "epub"},
                {"/a.b/c.d.Gb", "gb"},    {"/a/..b.7z", "7z"},
                {"/a/.b.txt", "txt"},     {"/a/b...txt", "txt"},
                {"/za\xc5\xbc.mp3", "mp3"}};
    static const char *const bad[] = {"", "a.txt", "/", "/a", "/.txt", "/a.", "/a.b/c", "//a.txt",
                                      "/a//b.txt", "/a.txt/", "/./a.txt", "/../a.txt", "/a/../b.txt",
                                      "/a/./b.txt", "/a/..", "/a.html5", "/a.t t", "/a.t\xc5\xbc",
                                      "../a.txt"};
    char ending[OPENER_ENDING];
    for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
        CHECK(opener_path(good[i].path, ending));
        CHECK(!strcmp(ending, good[i].ending));
    }
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        if (opener_path(bad[i], ending)) {
            printf("%s:%d: %s\n", __FILE__, __LINE__, bad[i]);
            test_failures++;
        }

    char path[OS_PATH_MAX + 2];
    memset(path, 'a', sizeof path);
    path[0] = '/';
    memcpy(path + OS_PATH_MAX - 4, ".txt", 5);
    CHECK_EQ(strlen(path), OS_PATH_MAX);
    CHECK(opener_path(path, ending));
    memset(path + OS_PATH_MAX - 4, 'a', 5);
    memcpy(path + OS_PATH_MAX - 3, ".txt", 5);
    CHECK_EQ(strlen(path), OS_PATH_MAX + 1);
    CHECK(!opener_path(path, ending));

    CHECK(opener_ending("EPUB", ending) && !strcmp(ending, "epub"));
    CHECK(!opener_ending("", ending) && !opener_ending(".txt", ending));
}

static void note(void)
{
    opener_note_t n;
    char path[OPENER_PATH], back[OPENER_ID];

    /* What is left in the memory when the power comes back is no note. */
    memset(&n, 0xa5, sizeof n);
    CHECK(!opener_go(&n) && !opener_read(&n, "reader", path, sizeof path));
    opener_lock(&n);
    CHECK(!opener_back(&n, "reader", back));

    /* There, once, and back, once. */
    CHECK(opener_ask(&n, "/a.epub", "reader", "files"));
    CHECK(!opener_ask(&n, "/b.epub", "music", "files")); /* The first one stays. */
    CHECK(!opener_read(&n, "reader", path, sizeof path)); /* It has not started. */
    CHECK(!strcmp(opener_go(&n), "reader"));
    CHECK(!opener_go(&n));
    CHECK(!opener_read(&n, "files", path, sizeof path));
    CHECK(!opener_read(&n, "reader", path, 7));
    CHECK(opener_read(&n, "reader", path, 8) && !strcmp(path, "/a.epub"));
    CHECK(!opener_read(&n, "reader", path, sizeof path));
    CHECK(opener_back(&n, "reader", back) && !strcmp(back, "files"));
    CHECK(!opener_back(&n, "reader", back) && !opener_back(&n, "files", back));

    /* The app may leave without asking. Another app that closes ends the note. */
    CHECK(opener_ask(&n, "/a.epub", "reader", "files") && opener_go(&n));
    CHECK(opener_back(&n, "reader", back));
    CHECK(opener_ask(&n, "/a.epub", "reader", "files") && opener_go(&n));
    CHECK(!opener_back(&n, "clock", back));
    CHECK(!opener_read(&n, "reader", path, sizeof path));

    /* One step back, no chain, and none to itself. */
    CHECK(opener_ask(&n, "/a.epub", "reader", "files") && opener_go(&n));
    CHECK(opener_read(&n, "reader", path, sizeof path));
    CHECK(opener_ask(&n, "/b.mp3", "music", "reader") && opener_go(&n));
    CHECK(opener_back(&n, "music", back) && !strcmp(back, "reader"));
    CHECK(!opener_back(&n, "reader", back));
    CHECK(opener_ask(&n, "/b.epub", "reader", "reader") && opener_go(&n));
    CHECK(opener_read(&n, "reader", path, sizeof path) && !strcmp(path, "/b.epub"));
    CHECK(!opener_back(&n, "reader", back));

    /* A lock before the file was taken leaves the file, one after it leaves nothing. */
    CHECK(opener_ask(&n, "/a.epub", "reader", "files") && opener_go(&n));
    opener_lock(&n);
    CHECK(opener_read(&n, "reader", path, sizeof path));
    CHECK(!opener_back(&n, "reader", back));
    CHECK(opener_ask(&n, "/a.epub", "reader", "files") && opener_go(&n));
    CHECK(opener_read(&n, "reader", path, sizeof path));
    opener_lock(&n);
    CHECK(!opener_back(&n, "reader", back));

    /* Texts that do not fit, and the longest that do. */
    char longest[OPENER_PATH + 1];
    memset(longest, 'a', sizeof longest);
    longest[OPENER_PATH] = 0;
    CHECK(!opener_ask(&n, longest, "reader", "files"));
    CHECK(!opener_ask(&n, "/a", "sixteen-letters-", "files"));
    CHECK(!opener_ask(&n, "/a", "reader", "sixteen-letters-"));
    CHECK(!opener_ask(&n, "/a", "", "files"));
    CHECK(!opener_go(&n));
    longest[OPENER_PATH - 1] = 0;
    CHECK(opener_ask(&n, longest, "fifteen-letters", "fifteen-lettert") && opener_go(&n));
    CHECK(opener_read(&n, "fifteen-letters", path, sizeof path) && !strcmp(path, longest));
    CHECK(opener_back(&n, "fifteen-letters", back) && !strcmp(back, "fifteen-lettert"));

    CHECK(opener_ask(&n, "/a.epub", "reader", "files") && opener_go(&n));
    opener_clear(&n);
    CHECK(!opener_read(&n, "reader", path, sizeof path));
}

int main(void)
{
    lists();
    paths();
    note();
    TEST_END();
}
