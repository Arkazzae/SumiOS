/* The authenticated Store bridge, with a controllable worker. */
#include <string.h>

#include "portal/json.h"
#include "portal/request.h"
#include "system/store.h"
#include "system/web_store.h"
#include "test.h"

static link_store_t facts, shown;
static link_app_t app;
static bool working, indexing, reject;
static uint32_t generation;
static int installs, removes, stops;

void store_peek(link_store_t *out)
{
    *out = facts;
}

bool store_busy(void)
{
    return working;
}

bool store_writing(void)
{
    return facts.state == LINK_STORE_WRITING;
}

bool store_indexing(void)
{
    return indexing;
}

bool store_select(const char *id)
{
    CHECK(!working && !indexing && !shown.apps);
    if (reject) {
        facts = (link_store_t){.state = LINK_STORE_UNREACHABLE};
        return false;
    }
    app = (link_app_t){.state = LINK_APP_NEW, .size = 14000, .card = true, .api = 4,
                       .name = "QR", .version = "1.0", .file = "private-path",
                       .summary = "A \"quoted\" string"};
    strcpy(app.id, id);
    facts = (link_store_t){.state = LINK_STORE_CONNECTING};
    working = true;
    return true;
}

static void ready(void)
{
    working = false;
    facts = (link_store_t){
        .state = LINK_STORE_READY, .count = 1, .apps = &app, .token = ++generation,
    };
    shown = facts;
}

bool store_install(int index, uint32_t token)
{
    CHECK(!index && token && token == generation);
    installs++;
    facts.state = LINK_STORE_DOWNLOADING;
    working = true;
    return true;
}

bool store_remove(int index, uint32_t token)
{
    CHECK(!index && token && token == generation);
    removes++;
    facts.state = LINK_STORE_WRITING;
    return true;
}

void store_close(void)
{
    CHECK(!shown.apps);
    facts = (link_store_t){0};
    working = false;
}

void store_stop(void)
{
    stops++;
}

static portal_store_request_t r;
static bool local;
static int64_t now = 100;
static char json[2048];

static portal_result_t exchange(const char *cmd, int session)
{
    r = (portal_store_request_t){.session = {(uint8_t)session}};
    if (cmd)
        CHECK(portal_store_command(&r, cmd, strlen(cmd)));
    portal_result_t result = web_store_exchange(&shown, &r, now, local);
    if (result == PS_OK) {
        size_t n = portal_store_json(json, sizeof json, &r);
        CHECK(n && portal_json_is_object(json, n));
        CHECK(!strstr(json, "private-path"));
        CHECK(!portal_store_json(json, 3, &r));
    }
    return result;
}

static void parser(void)
{
    const char *bad[] = {
        "", "open", "stop", "close", "close 0", "stop ", " close", "SELECT id", "select ", "select ../qr", "select qr ",
        "select https://example.com", "select a/b", "select 1234567890123456", "install qr",
        "install  1", "remove qr 0", "remove qr -1", "remove qr +2", "remove qr 1 ",
        "remove qr 01", "install x 4294967296", "install x 1234567890000", "remove a 3\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        CHECK(!portal_store_command(&r, bad[i], strlen(bad[i])));
    CHECK(!portal_store_command(&r, "select q\0r", 10));
    CHECK(portal_store_command(&r, "install abc-9 4294967295", 24));
    CHECK_EQ(r.token, UINT32_MAX);
    CHECK(!strcmp(r.id, "abc-9"));
    CHECK(portal_store_offset(&r, NULL, 0));
    CHECK(portal_store_offset(&r, "offset=32", 9));
    CHECK_EQ(r.offset, 32);
    CHECK(!portal_store_offset(&r, "offset=-1", 9));
    CHECK(!portal_store_offset(&r, "offset=1&x", 10));
    r.count = PORTAL_STORE_IDS_PER_PAGE;
    r.next = 64;
    for (unsigned i = 0; i < r.count; i++)
        snprintf(r.ids[i], sizeof r.ids[i], "app-%u", i);
    CHECK(portal_store_json(json, sizeof json, &r));
    CHECK(strstr(json, "\"app-31\"") && strstr(json, "\"next\":64"));
    r.count++;
    CHECK(!portal_store_json(json, sizeof json, &r));
}

int main(void)
{
    parser();
    web_store_seed(40);
    local = true;
    CHECK_EQ(exchange(NULL, 1), PS_OK);
    CHECK(!strcmp(r.state, "busy") && !r.offer);
    CHECK_EQ(exchange("select qr", 1), PS_BUSY);
    local = false;
    reject = true;
    CHECK_EQ(exchange("select qr", 1), PS_BUSY);
    CHECK_EQ(facts.state, LINK_STORE_CLOSED);
    reject = false;
    CHECK_EQ(exchange("select qr", 1), PS_OK);
    CHECK(!strcmp(r.state, "connecting") && !strcmp(r.id, "qr"));
    CHECK_EQ(exchange("install qr 41", 1), PS_BUSY);
    CHECK_EQ(exchange("stop 41", 1), PS_OK);
    CHECK_EQ(facts.state, LINK_STORE_CLOSED);
    CHECK_EQ(exchange("select qr", 1), PS_OK);
    ready();
    CHECK_EQ(exchange(NULL, 1), PS_OK);
    CHECK(r.card && r.token == 42 && !strcmp(r.offer, "new"));
    CHECK_EQ(exchange(NULL, 2), PS_OK);
    CHECK(!strcmp(r.state, "busy") && !r.offer && !r.id[0] && !r.token);
    CHECK_EQ(exchange("close 42", 2), PS_BUSY);
    CHECK_EQ(exchange("install qr 42", 2), PS_BUSY);
    CHECK_EQ(exchange("install other 42", 1), PS_CONFLICT);
    CHECK_EQ(exchange("remove qr 42", 1), PS_CONFLICT);
    CHECK_EQ(exchange("select qr", 1), PS_OK);
    ready();
    CHECK_EQ(exchange("install qr 42", 1), PS_CONFLICT); /* Same cookie, stale tab. */
    CHECK_EQ(exchange("stop 42", 1), PS_CONFLICT);
    CHECK_EQ(exchange("close 42", 1), PS_CONFLICT);
    CHECK_EQ(exchange(NULL, 1), PS_OK);
    facts.token++;
    CHECK_EQ(exchange("install qr 43", 1), PS_CONFLICT);
    facts.token--;
    app.card_foreign = true;
    CHECK_EQ(exchange("install qr 43", 1), PS_CONFLICT);
    app.card_foreign = false;
    app.card_error = true;
    CHECK_EQ(exchange("install qr 43", 1), PS_CONFLICT);
    CHECK_EQ(installs, 0);
    app.card_error = false;
    CHECK_EQ(exchange("install qr 43", 1), PS_OK);
    CHECK_EQ(installs, 1);
    facts.done = 6000;
    now += 100000000;
    web_store_tick(&shown, now, true);
    CHECK_EQ(exchange(NULL, 1), PS_OK);
    CHECK_EQ(r.done, 6000);
    CHECK_EQ(r.size, 14000);
    CHECK_EQ(exchange("close 43", 1), PS_BUSY);
    CHECK_EQ(exchange("stop 43", 1), PS_OK);
    CHECK_EQ(stops, 1);
    working = false;
    facts.state = LINK_STORE_FAILED;
    facts.why = LINK_STORE_DAMAGED;
    CHECK_EQ(exchange(NULL, 1), PS_OK);
    CHECK(!strcmp(r.why, "damaged"));
    CHECK_EQ(exchange("install qr 43", 1), PS_CONFLICT);
    CHECK_EQ(exchange("select qr", 1), PS_OK);
    ready();
    app.card = false;
    app.state = LINK_APP_INSTALLED;
    strcpy(app.have, "1.0");
    CHECK_EQ(exchange(NULL, 1), PS_OK);
    CHECK_EQ(exchange("remove qr 44", 1), PS_OK);
    CHECK_EQ(removes, 1);
    CHECK(!r.card && !strcmp(r.state, "writing"));
    indexing = true;
    CHECK_EQ(exchange("select qr", 1), PS_BUSY);
    indexing = false;
    facts.state = LINK_STORE_DONE;
    CHECK_EQ(exchange("close 44", 1), PS_OK);
    CHECK_EQ(exchange("select qr", 2), PS_OK);
    ready();
    web_store_tick(&shown, now + 90000000, true);
    CHECK(!shown.apps && facts.state == LINK_STORE_CLOSED);
    CHECK_EQ(exchange("select qr", 1), PS_OK);
    ready();
    web_store_release(&shown);
    CHECK(!shown.apps && facts.state == LINK_STORE_CLOSED);
    TEST_END();
}
