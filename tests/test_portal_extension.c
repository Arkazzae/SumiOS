/* How the device reads the window an app brings: the paths the browser asks for, the names on the
 * card, and the header and table of the file, against one tools/apps/portal.py made. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "portal/extension.h"
#include "test.h"

#ifndef FIXTURE
#error "FIXTURE names the GitHub extension made by tools/apps/portal.py"
#endif

static uint8_t file[PORTAL_EXTENSION_MAX];
static size_t size;

static void put(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> 8 * i);
}

static bool find(const uint8_t *data, size_t n, const char *id, const char *name)
{
    uint32_t offset = 0, length = 0;
    return portal_extension_find(data, n, (uint32_t)n, id, name, &offset, &length);
}

static void paths(void)
{
    char id[PORTAL_EXTENSION_ID], name[PORTAL_EXTENSION_NAME];
    static const char *const good[] = {"/x/github/index.html", "/x/a/b.js", "/x/my-app-15chars/x_1-.css",
                                       "/x/github/abcdefghijklmnopqr.json"};
    for (size_t i = 0; i < sizeof good / sizeof *good; i++)
        CHECK(portal_extension_path(good[i], strlen(good[i]), id, name));
    CHECK(portal_extension_path("/x/github/app.js?v=1", 16, id, name));
    CHECK(!strcmp(id, "github") && !strcmp(name, "app.js"));
    static const char *const bad[] = {
        "/x/github/", "/x//app.js", "/x/github", "/x/GitHub/app.js", "/x/github/App.js",
        "/x/github/../app.js", "/x/github/a/b.js", "/x/github/app.exe", "/x/github/.js",
        "/x/github/-a.js", "/x/a234567890123456/app.js", "/x/github/abcdefghijklmnopqrs.json",
        "/y/github/app.js", "/x/github/app.js/", "/x/git hub/app.js", "/x/github/app.js.js", "",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        bool taken = portal_extension_path(bad[i], strlen(bad[i]), id, name);
        if (taken)
            printf("taken: %s\n", bad[i]);
        CHECK(!taken);
    }
    CHECK(!portal_extension_path(NULL, 0, id, name));
}

static void card_names(void)
{
    char id[PORTAL_EXTENSION_ID];
    CHECK(portal_extension_card_name("github.portal", id) && !strcmp(id, "github"));
    CHECK(!portal_extension_card_name(".portal", id));
    CHECK(!portal_extension_card_name("GITHUB.PORTAL", id));
    CHECK(!portal_extension_card_name("github.app", id));
    CHECK(!portal_extension_card_name("sumi-github-1a2b.portal.part", id));
    CHECK(!portal_extension_card_name("a234567890123456.portal", id));
    CHECK(!strcmp(portal_extension_type("app.js"), "text/javascript; charset=utf-8"));
    CHECK(!strcmp(portal_extension_type("index.html"), "text/html; charset=utf-8"));
    CHECK(portal_extension_type("app.exe") == NULL);
}

static void the_real_file(void)
{
    uint32_t offset = 0, length = 0;
    CHECK(portal_extension_find(file, size, (uint32_t)size, "github", "index.html", &offset, &length));
    /* Each file is a gzip stream of its own. */
    CHECK(offset >= PORTAL_EXTENSION_HEAD && length > 18 && offset + length <= size);
    CHECK(file[offset] == 0x1f && file[offset + 1] == 0x8b);
    for (const char *const *n = (const char *const[]){"app.js", "icon.svg", "portal.json", "style.css",
                                                         "sumi.js", NULL};
         *n; n++)
        CHECK(find(file, size, "github", *n));
    CHECK(!find(file, size, "github", "missing.js"));
    CHECK(!find(file, size, "mail", "index.html"));
    CHECK(!find(file, size, "githu", "index.html"));
    /* The table alone is enough when the file is longer. */
    if (size > PORTAL_EXTENSION_TABLE)
        CHECK(portal_extension_find(file, PORTAL_EXTENSION_TABLE, (uint32_t)size, "github", "app.js",
                                    &offset, &length));
    CHECK(!portal_extension_find(file, PORTAL_EXTENSION_HEAD, (uint32_t)size, "github", "app.js",
                                 &offset, &length));
    CHECK(!portal_extension_find(file, size, (uint32_t)size + 1, "github", "app.js", &offset, &length));
    CHECK(!portal_extension_find(NULL, 0, 0, "github", "app.js", &offset, &length));
}

static void what_is_refused(void)
{
    static uint8_t copy[PORTAL_EXTENSION_MAX];
    struct {
        size_t at;
        uint8_t value;
    } changes[] = {
        {0, 'X'},  /* magic */
        {4, 2},    /* format */
        {5, 1},    /* format, high byte */
        {6, 0},    /* no files */
        {6, 17},   /* too many files */
        {8, 0},    /* the size it says */
        {12, 'G'}, /* the id */
        {27, 'x'}, /* no zero after the id */
        {28, 0},   /* no version */
        {44, 1},   /* the reserved word */
        {48, 'Z'}, /* the first name, out of order */
        {48, '.'}, /* the first name, not a name */
        {48 + 23, 'x'},  /* no zero after the first name */
        {48 + 24, 1},    /* the first offset */
        {48 + 28, 0xff}, /* the first length */
    };
    for (size_t i = 0; i < sizeof changes / sizeof *changes; i++) {
        memcpy(copy, file, size);
        copy[changes[i].at] = changes[i].value;
        bool taken = find(copy, size, "github", "app.js");
        if (taken)
            printf("taken with byte %zu changed\n", changes[i].at);
        CHECK(!taken);
    }
    /* A file cut short, or with a byte more. */
    CHECK(!find(file, size - 1, "github", "app.js"));
    memcpy(copy, file, size);
    copy[size] = 0;
    put(copy + 8, (uint32_t)size + 1);
    CHECK(!find(copy, size + 1, "github", "app.js"));
}

int main(void)
{
    FILE *f = fopen(FIXTURE, "rb");
    CHECK(f != NULL);
    if (!f)
        return 1;
    size = fread(file, 1, sizeof file, f);
    fclose(f);
    CHECK(size > PORTAL_EXTENSION_HEAD && size < PORTAL_EXTENSION_MAX);
    paths();
    card_names();
    the_real_file();
    what_is_refused();
    TEST_END();
}
