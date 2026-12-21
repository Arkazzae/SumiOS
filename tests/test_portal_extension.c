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
        /* The device never decodes /x/ paths, so an escape stays a character the format refuses. */
        "/x/../app.js", "/x/../apps/notes.app", "/x/%2e%2e/app.js", "/x/github/%2e%2e", "/x/..%2Fapps/a.js",
        "/x/github%2Fapp.js", "/x/github/a%2Fb.js", "/x/github/..%5capp.js", "/x/github/app.js%00",
        "/x/github\\app.js", "/x/./app.js", "/x/github/./app.js", "/x/abcdefghijklmnopqrstuvwxyz/app.js",
        "/x/github/abcdefghijklmnopqrstuvwxyz0123456789.js",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        bool taken = portal_extension_path(bad[i], strlen(bad[i]), id, name);
        if (taken)
            printf("taken: %s\n", bad[i]);
        CHECK(!taken);
    }
    CHECK(!portal_extension_path(NULL, 0, id, name));
    /* A NUL inside the path, as the server's size counts it. */
    static const char nul[] = "/x/github/app.js\0../../apps/notes.app";
    CHECK(!portal_extension_path(nul, sizeof nul - 1, id, name));
    static const char nul_id[] = "/x/git\0hub/app.js";
    CHECK(!portal_extension_path(nul_id, sizeof nul_id - 1, id, name));
}

/* The only card path /x/ opens is /apps/<id>.portal, for an id the format allows. */
static void card_paths(void)
{
    char path[PORTAL_EXTENSION_CARD_PATH];
    CHECK(portal_extension_card_path("github", path) && !strcmp(path, "/apps/github.portal"));
    CHECK(portal_extension_card_path("a23456789012345", path) && !strcmp(path, "/apps/a23456789012345.portal"));
    static const char *const bad[] = {"", "..", "../apps", "a/b", "A", "a.b", "a\\b", "a234567890123456", NULL};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        strcpy(path, "untouched");
        CHECK(!portal_extension_card_path(bad[i], path));
        CHECK(!strcmp(path, "untouched"));
    }
}

/* The system's list of installed apps, as the screen task pages it: 40 ids, 32 a page. */
static int pages_asked;
static portal_result_t answer = PS_OK;
static portal_result_t shop(portal_store_request_t *r)
{
    pages_asked++;
    CHECK(r->command == WEB_STORE_IDS);
    if (answer != PS_OK)
        return answer;
    r->count = 0;
    for (uint32_t i = r->offset; i < 40 && r->count < PORTAL_STORE_IDS_PER_PAGE; i++)
        snprintf(r->ids[r->count++], sizeof r->ids[0], i == 39 ? "last-app" : i == 1 ? "demo" : "app%u",
                 (unsigned)i);
    r->next = r->offset + r->count < 40 ? r->offset + r->count : 0;
    return PS_OK;
}

static void card_windows(void)
{
    static const uint8_t page[] = {1, 2}, client[] = {3};
    static const portal_extension_file_t files[] = {{"index.html", page, 2}, {"sumi.js", client, 1}};
    static const portal_extension_t carried[] = {{"github", files, 2}};
    const portal_extension_file_t *found = portal_extension_carried(carried, "sumi.js");
    CHECK(found && found->data == client && found->size == 1);
    CHECK(!portal_extension_carried(carried, "sumi") && !portal_extension_carried(carried, "app.js"));
    CHECK(!portal_extension_carried(&(portal_extension_t){"empty", NULL, 0}, "index.html"));
    /* No window on the card takes the id of the Portal's own windows, a service client still in
     * the Portal, a word of its service API, or a window the firmware carries. */
    static const char *const taken[] = {"mail", "nami", "news", "docker", "ftp", "ssh", "files", "notes",
                                        "settings", "store", "terminal", "poll", "cancel", "github", "",
                                        "Demo", "a234567890123456"};
    for (size_t i = 0; i < sizeof taken / sizeof *taken; i++)
        CHECK(!portal_extension_card_id(taken[i], carried, 1));
    CHECK(!portal_extension_card_id(NULL, carried, 1));
    CHECK(portal_extension_card_id("demo", carried, 1));
    CHECK(portal_extension_card_id("github", NULL, 0));

    /* The folder of files goes to FTP's window alone, and never to one nobody vouches for. */
    CHECK(!strcmp(portal_extension_folder("ftp", PORTAL_EXTENSION_BUILTIN), "/ftp"));
    CHECK(!strcmp(portal_extension_folder("ftp", PORTAL_EXTENSION_OFFICIAL), "/ftp"));
    CHECK(!portal_extension_folder("ftp", PORTAL_EXTENSION_FOREIGN));
    CHECK(!portal_extension_folder("ftp", (portal_extension_origin_t)3));
    static const char *const others[] = {"mail", "github", "demo", "ftp2", "ft", "FTP", ""};
    for (size_t i = 0; i < sizeof others / sizeof *others; i++)
        for (int from = PORTAL_EXTENSION_BUILTIN; from <= PORTAL_EXTENSION_FOREIGN; from++)
            CHECK(!portal_extension_folder(others[i], (portal_extension_origin_t)from));
    CHECK(!portal_extension_folder(NULL, PORTAL_EXTENSION_BUILTIN));

    /* And only an installed app's: the ids are paged until one matches or the list ends. */
    portal_store_request_t r = {.command = WEB_STORE_STATUS};
    pages_asked = 0;
    CHECK(portal_extension_installed(shop, &r, "demo") == PS_OK && pages_asked == 1);
    pages_asked = 0;
    CHECK(portal_extension_installed(shop, &r, "last-app") == PS_OK && pages_asked == 2);
    pages_asked = 0;
    CHECK(portal_extension_installed(shop, &r, "stray") == PS_CONFLICT && pages_asked == 2);
    CHECK(portal_extension_installed(shop, &r, "dem") == PS_CONFLICT);
    answer = PS_BUSY;
    CHECK(portal_extension_installed(shop, &r, "demo") == PS_BUSY);
    answer = PS_OK;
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
    card_paths();
    card_windows();
    card_names();
    the_real_file();
    what_is_refused();
    TEST_END();
}
