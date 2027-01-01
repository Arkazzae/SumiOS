/* Which app may connect: the same cases put to everyone who answers, that
 * is the page before an app, os_http, the Portal's list and form and the
 * list on the device. The store is the real one on the NOR model, the files
 * are on the FAT fixture, and app_host.c, consent.c, app_http.c and
 * settings.c are the device's. The library and the job layer are stand-ins,
 * so nothing is sent, and the arena is a model. test_consent.c has the page
 * itself. What an app saves goes through the same host and store. */
#include "../consent.c"
#include "../net/portal.h"
#include "../store.h"
#include "../torch.h"
#include "../svc/jobs.h"
#include "../svc/room.h"
#include "../svc/settings.h"
#include "../svc/svc.h"
#include "arena_model.h"
#include "direct.h"
#include "files_disk.h"
#include "nor.h"
#include "sumios/connect.h"
#include "sumios/http.h"
#include "test.h"

const char *app_network(size_t *room, bool *official);

/* ---- The library ---- */

enum { PACKS = 6 };
static struct pack {
    _Alignas(16) os_package_t package;
    char section[RULES_SECTION + 8];
    bool there, genuine, permitted;
} packs[PACKS];
static unsigned gates;    /* How often the gate read a package. */
static int refuse;        /* What s3_apps_open gives, 0 for the app. */
static int asked;         /* What os_http gave the app as it opened. */
static desktop_t d;
static unsigned left;

static int request(void)
{
    os_http_t req = {.method = "GET", .url = "https://api.example.com/", .limit = 64};
    int e = os_http(&req);
    if (e == OS_PENDING)
        svc_job_finish();
    int stream = os_http_stream(&req, 65536);
    if (stream == OS_PENDING)
        svc_job_finish();
    CHECK_EQ(stream, e);
    return e;
}

static void app_open(void *app, int64_t now)
{
    (void)app, (void)now;
    asked = request();
}
static void app_close(void *app) { (void)app; }
static bool app_key(void *app, const os_key_t *key, int64_t now) { (void)app, (void)key, (void)now; return false; }
static int64_t app_draw(void *app, gfx_surface_t *s, int64_t now) { (void)app, (void)s, (void)now; return OS_NEVER; }
static const os_app_t app = {SUMIOS_API, 64, app_open, app_close, app_key, app_draw};
static const os_app_t large_app = {SUMIOS_API, OS_LARGE(64, 160 * 1024), app_open, app_close, app_key, app_draw};
static const os_app_t *given = &app;

s3_apps_open_t s3_apps_open(int k, uint8_t *work, const os_app_t **out, const os_package_t **package)
{
    memset(work, 0x5a, S3_APPS_WORK);
    if (refuse)
        return (s3_apps_open_t)refuse;
    *out = given;
    *package = &packs[k].package;
    return S3_APPS_READY;
}

s3_apps_open_t s3_apps_open_flash(int k, uint8_t *work, const os_app_t **out, const os_package_t **package)
{
    return s3_apps_open(k, work, out, package);
}

bool s3_sideload_asks(const s3_apps_question_t *question, int64_t now) { (void)question, (void)now; abort(); }
void s3_apps_digest(const os_package_t *p, uint8_t sha256[32]) { (void)p, (void)sha256; abort(); }

const os_package_t *s3_apps_next(unsigned *at)
{
    while (*at < PACKS)
        if (packs[(*at)++].there)
            return &packs[*at - 1].package;
    return NULL;
}

bool s3_apps_genuine(const os_package_t *package)
{
    ++gates;
    return ((const struct pack *)(const void *)package)->genuine;
}

/* From outside and allowed by the owner. An official one is not asked about
 * again, as the answer reads the whole package. */
bool s3_apps_may(const os_package_t *package)
{
    const struct pack *p = (const struct pack *)(const void *)package;
    ++gates;
    CHECK(!p->genuine);
    return p->genuine || p->permitted;
}

const char *s3_apps_network(const os_package_t *package, size_t *size)
{
    *size = sizeof packs->section;
    return package->network ? ((const struct pack *)(const void *)package)->section : NULL;
}

/* ---- The rest of the system ---- */

static bool portal;
bool s3_portal_on(void) { return portal; }
void s3_portal_yield(void) {}
void s3_home_leave(void) { ++left; }
bool s3_launched(desktop_t *desktop, int answer)
{
    desktop->view = answer == S3_APPS_READY ? APPS : answer == S3_APPS_WAIT ? OPENING : HOME;
    return true;
}
void s3_prepare_scene(const gfx_scene_t *scene) { (void)scene; }
void s3_account_first(desktop_t *desktop, const os_package_t *package) { (void)desktop, (void)package; abort(); }
void s3_account_cover(gfx_surface_t *s) { (void)s; }
void s3_notice_focus(const char *id) { (void)id; }
void s3_ir_close(void) {}
void s3_hid_close(void) {}
void s3_vault_close(void) {}
void s3_pcm_close(void) {}
void s3_notes_close(void) {}
void s3_play_forget(void) {}
uint32_t s3_apps_data_room(uint32_t *longest) { return *longest = 0; }
bool s3_apps_data_start(uint32_t size) { (void)size; return false; }
const void *s3_apps_data_add(const void *bytes, uint32_t n) { (void)bytes, (void)n; return NULL; }
void s3_apps_data_end(void) {}
void connect_end_app(void) {}
void chat_end_app(void) {}
void play_end_app(void) {}
void svc_room_lend(void *base, size_t size) { (void)base, (void)size; }
bool svc_room_recall(void) { return true; }
void *svc_room_scratch(size_t size) { (void)size; return NULL; }
void svc_room_return(void *lease) { (void)lease; }
svc_room_stats_t svc_room_stats(void) { return (svc_room_stats_t){0}; }
bool direct_app(const char *id) { (void)id; return false; }
const char *direct_fault(const char *id, const profile_t *p) { (void)id, (void)p; abort(); }
int direct_run(direct_t *job) { (void)job; abort(); }
int direct_profiles(const char *id, char *ini, profile_t profiles[PROFILES]) { (void)id, (void)ini, (void)profiles; abort(); }
const char *get_field(const profile_t *p, const char *name) { (void)p, (void)name; abort(); }
int tls_pem(uint8_t *text, size_t size, const char *label) { (void)text, (void)size, (void)label; abort(); }
int ssh_key_read(uint8_t *text, size_t size, uint8_t key[SSH_KEY]) { (void)text, (void)size, (void)key; abort(); }
void ed_public(const uint8_t seed[32], uint8_t key[32]) { (void)seed, (void)key; abort(); }
bool vault_random(uint8_t *out, size_t size) { (void)out, (void)size; abort(); }
int network_ready(void) { abort(); }
int svc_http_open(svc_http_t *h, const svc_request_t *r) { (void)h, (void)r; abort(); }
int svc_http_follow(svc_http_t *h) { (void)h; abort(); }
int svc_http_target(svc_http_t *h) { (void)h; abort(); }
int svc_http_read(svc_http_t *h, void *out, size_t size) { (void)h, (void)out, (void)size; abort(); }
void svc_http_close(svc_http_t *h) { (void)h; }
bool os_time(os_time_t *time)
{
    *time = (os_time_t){.year = 2026, .month = 12, .day = 22, .hour = 12};
    return true;
}

static _Alignas(16) uint8_t lease[16384];
static bool leased;
int svc_job_start(job_run_t *run, size_t size, uint32_t limit, job_t **out)
{
    CHECK(!leased && size <= sizeof lease);
    memset(lease, 0, sizeof lease);
    leased = true;
    *out = (job_t *)(void *)lease;
    **out = (job_t){.run = run, .size = size, .limit = limit};
    return 0;
}
int svc_job_read(job_run_t *run, void *out, size_t capacity, job_t **job)
{
    (void)run, (void)out, (void)capacity;
    *job = NULL;
    return OS_FAILED_REQUEST;
}
bool svc_job_part(job_t *job, int size) { (void)job, (void)size; abort(); }
void svc_job_finish(void) { leased = false; }
uint32_t svc_job_deadline(void) { return 0; }

/* ---- Help ---- */

#define FIXED "hapi.example.com\0hcdn.example.com\0"
#define ACCOUNT "fserver?\0ftoken*\0Hapi.example.com\0h{server}\0aX-Key: {token}\0"

#define PACK(i, id, section) pack(i, id, section, sizeof(section))
static struct pack *pack(int i, const char *id, const char *section, size_t size)
{
    struct pack *p = &packs[i];
    memset(p, 0, sizeof *p);
    strcpy(p->package.id, id);
    strcpy(p->package.name, id);
    p->package.header = sizeof p->package;
    p->package.network = 1;
    memcpy(p->section, section, size);
    p->there = p->genuine = true;
    return p;
}

static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];

/* An empty store and an empty card. */
static void fresh(void)
{
    s3_app_close();
    s3_files_release();
    memset(disk, 0xff, sizeof disk);
    reset_io();
    CHECK(s3_store_mount(scratch, sizeof scratch));
    files_fixture(true);
    memset(packs, 0, sizeof packs);
    portal = false;
    refuse = 0;
    given = &app;
    arena.turns = 0;
    gates = 0;
    d = (desktop_t){.battery = 50, .now = 1000000};
}

static bool put_list(const void *bytes, size_t size)
{
    return s3_app_save(S3_SYSTEM_ID, S3_TAKEN_KEY, bytes, size);
}

/* The record as it is, to see that a refusal left it alone. */
static size_t get_list(uint8_t out[1024])
{
    memset(out, 0, 1024);
    return s3_app_load(S3_SYSTEM_ID, S3_TAKEN_KEY, out, 1024);
}

static char work[RULES_ACCOUNT];
static bool agree_file(int i)
{
    bool ok = access_agree(packs[i].package.id, packs[i].section, sizeof packs[i].section, work);
    s3_files_release();
    return ok;
}

static access_word_t word(int i)
{
    return access_word(packs[i].package.id, packs[i].section, packs[i].genuine);
}

static bool press(int code)
{
    d.now += 1000000;
    return s3_consent_key(&d, &(os_key_t){.code = (uint16_t)code, .kind = OS_PRESS});
}

static bool verdict(void)
{
    size_t room;
    bool official = true;
    app_network(&room, &official);
    return official;
}

/* A call of the Portal: its answer as text, NULL for an error. */
static _Alignas(16) uint8_t desk[SETTINGS_ROOM];
static const char *call(const char *text)
{
    bool json;
    size_t n = strlen(text);
    memset(desk, 0, sizeof desk);
    memcpy(desk, text, n);
    int size = settings_call(desk, sizeof desk, n, SETTINGS_BODY, &json);
    s3_files_release();
    if (size < 0)
        return NULL;
    desk[SETTINGS_BODY + size] = 0;
    return (const char *)desk + SETTINGS_BODY;
}

static const char *state(const char *id)
{
    static char out[16];
    char text[40];
    snprintf(text, sizeof text, "%s\naccess", id);
    const char *answer = call(text), *at = answer ? strstr(answer, "\"state\":\"") : NULL;
    snprintf(out, sizeof out, "%.*s", at ? (int)strcspn(at + 9, "\"") : 1, at ? at + 9 : "-");
    return out;
}

static bool portal_agrees(int i)
{
    char text[40 + RULES_DIGEST], digest[RULES_DIGEST + 1];
    access_digest(packs[i].section, rules_section(packs[i].section, sizeof packs[i].section), digest);
    snprintf(text, sizeof text, "%s\nagree\n%s", packs[i].package.id, digest);
    return call(text) != NULL;
}

static bool portal_does(const char *id, const char *action)
{
    char text[40];
    snprintf(text, sizeof text, "%s\n%s", id, action);
    return call(text) != NULL;
}

/* 1 or 0 as the Portal's list says, -1 when the app is not in it. */
static int listed(const char *id)
{
    char want[40];
    int n = settings_apps(desk, sizeof desk, 0);
    s3_files_release();
    CHECK(n > 0);
    desk[n > 0 ? n : 0] = 0;
    snprintf(want, sizeof want, "\"id\":\"%s\"", id);
    const char *at = strstr((char *)desk, want);
    at = at ? strstr(at, "\"agreed\":") : NULL;
    return at ? at[9] == 't' : -1;
}

/* The same from the list on the device. */
static int on_device(int i)
{
    CHECK(s3_consent_list(&d) && d.view == ASKING);
    const list_t *l = list();
    int found = -1;
    for (unsigned k = 0; k < l->count; ++k)
        if (l->package[k] == &packs[i].package)
            found = l->allowed[k];
    CHECK(press(S3_KEY_ESC) && d.view == HOME);
    return found;
}

/* Everyone's answer about app i has to be this one. */
static bool everyone(int i, bool may, const char *says)
{
    const char *id = packs[i].package.id;
    int had = test_failures;
    asked = 1;
    int e = s3_app_open(i, d.now);
    CHECK_EQ(e, may ? 0 : S3_APP_ASKS);
    if (e == S3_APP_ASKS) {
        CHECK(!verdict() && !*s3_app_id());
        d.view = ASKING;
        CHECK(press(S3_KEY_ESC) && d.view == APPS);
    }
    CHECK_EQ(asked, may ? OS_PENDING : OS_DENIED);
    CHECK_EQ(request(), may ? OS_PENDING : OS_DENIED);
    s3_app_close();
    CHECK(!verdict());
    if (packs[i].genuine || packs[i].permitted) {
        CHECK_EQ(listed(id), may);
        CHECK_EQ(on_device(i), may);
        const char *is = state(id);
        CHECK(!strcmp(is, says));
        if (strcmp(is, says))
            printf("The form says %s, not %s\n", is, says);
    } else {
        CHECK(listed(id) == -1 && on_device(i) == -1 && !strcmp(state(id), "-"));
    }
    return test_failures == had;
}

/* ---- The cases ---- */

enum { NO_LIST, OTHERS, TAKEN, SHORT, LONG, NO_END, NO_NAME, DIRTY, LETTER, UNSAVED, UNMOUNTED };
static const char *const lists[] = {
    "none", "others", "taken", "a wrong length", "too long", "an id without its end", "an empty id",
    "bytes after the end", "a letter that cannot be", "a store that failed", "a store that did not mount",
};

static void make_list(int kind)
{
    char rows[17][16] = {"other", "prices", "third"};
    switch (kind) {
    case NO_LIST: return;
    case OTHERS: memcpy(rows[1], "price\0", 7); CHECK(put_list(rows, 48)); return;
    case TAKEN: break;
    case SHORT: CHECK(put_list(rows, 47)); return;
    case LONG: for (int i = 0; i < 17; ++i) snprintf(rows[i], 16, "app-%d", i); CHECK(put_list(rows, 272)); return;
    case NO_END: memset(rows[2], 'a', 16); break;
    case NO_NAME: memset(rows[2], 0, 16); break;
    case DIRTY: rows[2][9] = 'x'; break;
    case LETTER: rows[2][1] = 'A'; break;
    case UNSAVED:
        /* The record is in RAM, and flash refused it. */
        CHECK(put_list(rows, 16));
        nor.fail_change = nor.programs + nor.erases + 1;
        CHECK(!s3_store_flush() && s3_storage() == S3_FAILED);
        return;
    case UNMOUNTED:
        CHECK(!s3_store_mount(NULL, 0) && s3_storage() == S3_FAILED);
        return;
    }
    CHECK(put_list(rows, 48));
}

static void table(void)
{
    enum { NONE, AGREED_FILE, OLD_FILE };
#define ALL(text) text, sizeof(text)
    static const struct {
        const char *section;
        size_t size;
        bool genuine;
        int list, file;
        bool may;
        const char *says;
    } cases[] = {
        /* Every condition, and each broken alone. */
        {ALL(FIXED), true, NO_LIST, NONE, true, "official"},
        {ALL(FIXED), true, OTHERS, NONE, true, "official"},
        {ALL(FIXED), false, NO_LIST, NONE, false, "-"},
        {ALL("fuser?\0hapi.example.com\0"), true, NO_LIST, NONE, false, "new"},
        {ALL("fserver?\0hapi.example.com\0h{server}\0"), true, NO_LIST, NONE, false, "new"},
        {ALL(ACCOUNT), true, NO_LIST, NONE, false, "new"},
        {ALL(FIXED), true, TAKEN, NONE, false, "new"},
        /* A file with the right word, or an old one. */
        {ALL(FIXED), true, NO_LIST, OLD_FILE, true, "official"},
        {ALL(FIXED), true, TAKEN, AGREED_FILE, false, "new"},
        {ALL(FIXED), true, TAKEN, OLD_FILE, false, "new"},
        {ALL(FIXED), false, NO_LIST, AGREED_FILE, true, "-"},
        {ALL(ACCOUNT), true, NO_LIST, AGREED_FILE, true, "agreed"},
        {ALL(ACCOUNT), true, NO_LIST, OLD_FILE, false, "changed"},
        /* On the list, and with an account: the list is not for it. */
        {ALL(ACCOUNT), true, TAKEN, AGREED_FILE, true, "agreed"},
        /* A list that nobody can read allows nobody. The file decides. */
        {ALL(FIXED), true, SHORT, NONE, false, "new"},
        {ALL(FIXED), true, LONG, NONE, false, "new"},
        {ALL(FIXED), true, NO_END, NONE, false, "new"},
        {ALL(FIXED), true, NO_NAME, NONE, false, "new"},
        {ALL(FIXED), true, DIRTY, NONE, false, "new"},
        {ALL(FIXED), true, LETTER, NONE, false, "new"},
        {ALL(FIXED), true, UNSAVED, NONE, false, "new"},
        {ALL(FIXED), true, UNMOUNTED, NONE, false, "new"},
        {ALL(FIXED), true, LETTER, AGREED_FILE, true, "agreed"},
        {ALL(FIXED), true, UNMOUNTED, AGREED_FILE, true, "agreed"},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        fresh();
        pack(0, "prices", cases[i].section, cases[i].size)->genuine = cases[i].genuine;
        PACK(2, "other-app", ACCOUNT);
        if (cases[i].file == OLD_FILE) {
            static const char before[] = "hold.example.com\0";
            CHECK(access_agree("prices", before, sizeof before, work));
        } else if (cases[i].file) {
            CHECK(agree_file(0));
        }
        make_list(cases[i].list);
        if (!everyone(0, cases[i].may, cases[i].says))
            printf("in case %u, list: %s\n", i, lists[cases[i].list]);
        /* Without a card only the official ones are left. */
        model.disconnected = true;
        bool official = !strcmp(cases[i].says, "official");
        int had = test_failures;
        unsigned before = model.transfers;
        int e = s3_app_open(0, d.now);
        CHECK_EQ(e, official ? 0 : S3_APP_ASKS);
        CHECK(!official || (asked == OS_PENDING && model.transfers == before));
        s3_app_close();
        model.disconnected = false;
        if (test_failures != had)
            printf("without a card in case %u\n", i);
    }
}

/* ---- The list in the store ---- */

static void unreadable(void)
{
    static uint8_t before[1024], after[1024];
    for (int kind = SHORT; kind <= UNMOUNTED; ++kind) {
        fresh();
        PACK(0, "prices", FIXED);
        make_list(kind);
        size_t size = get_list(before);
        int had = test_failures;
        CHECK(!access_withdraw("prices", ACCESS_ALLOWED, work));
        CHECK(!access_allow("prices") && !access_allow("other"));
        CHECK(!access_remove("prices"));
        CHECK_EQ(get_list(after), size);
        CHECK(!memcmp(before, after, sizeof before));
        CHECK_EQ(word(0), ACCESS_ORDINARY);
        if (test_failures != had)
            printf("list: %s\n", lists[kind]);
    }
}

static void changes(void)
{
    static uint8_t raw[1024];
    fresh();
    for (int i = 0; i < 3; ++i)
        PACK(i, i == 0 ? "prices" : i == 1 ? "price" : "a-15-letter-app", FIXED);
    CHECK(word(0) == ACCESS_ALLOWED && word(1) == ACCESS_ALLOWED && word(2) == ACCESS_ALLOWED);
    CHECK_EQ(get_list(raw), 0);
    /* Twice is one row. */
    CHECK(access_withdraw("prices", ACCESS_ALLOWED, work) && access_withdraw("prices", ACCESS_TAKEN, work));
    CHECK_EQ(get_list(raw), 16);
    CHECK(!memcmp(raw, "prices\0\0\0\0\0\0\0\0\0", 16));
    CHECK(access_withdraw("a-15-letter-app", ACCESS_ALLOWED, work));
    CHECK(word(0) == ACCESS_TAKEN && word(1) == ACCESS_ALLOWED && word(2) == ACCESS_TAKEN);
    /* It stays after a restart. */
    CHECK(s3_store_flush() && s3_store_mount(scratch, sizeof scratch));
    CHECK(word(0) == ACCESS_TAKEN && word(1) == ACCESS_ALLOWED && word(2) == ACCESS_TAKEN);
    CHECK(access_allow("prices") && access_allow("prices") && access_allow("price"));
    CHECK(word(0) == ACCESS_ALLOWED && word(2) == ACCESS_TAKEN);
    CHECK_EQ(get_list(raw), 16);
    CHECK(access_allow("a-15-letter-app"));
    CHECK_EQ(get_list(raw), 0);
    /* Names that no package has. */
    CHECK(!access_withdraw("", ACCESS_ALLOWED, work) && !access_withdraw("Prices", ACCESS_ALLOWED, work) &&
          !access_withdraw("sixteen-letters-", ACCESS_ALLOWED, work));

    /* Sixteen, and one more is refused and changes nothing. */
    for (int i = 0; i < ACCESS_TAKEN_MAX; ++i) {
        char id[16];
        snprintf(id, sizeof id, "app-%d", i);
        CHECK(access_withdraw(id, ACCESS_ALLOWED, work));
    }
    static uint8_t full[1024];
    CHECK_EQ(get_list(full), 256);
    CHECK(!access_withdraw("prices", ACCESS_ALLOWED, work));
    CHECK(access_withdraw("app-7", ACCESS_TAKEN, work));
    CHECK_EQ(get_list(raw), 256);
    CHECK(!memcmp(raw, full, sizeof full) && word(0) == ACCESS_ALLOWED);
    CHECK(!portal_does("prices", "withdraw") && !strcmp(state("prices"), "official"));
    /* The owner sees it on the device. */
    CHECK(s3_consent_list(&d));
    while (list()->package[list()->selected] != &packs[0].package)
        CHECK(press(S3_KEY_DOWN));
    CHECK(press(S3_KEY_ENTER) && list()->page.shows == ONE && press(S3_KEY_ENTER));
    CHECK(list()->page.state == AGREED && list()->page.failed && list()->page.device);
    CHECK(press(S3_KEY_ESC) && press(S3_KEY_ESC) && d.view == HOME);
    CHECK(access_allow("app-7") && access_withdraw("prices", ACCESS_ALLOWED, work));
    CHECK_EQ(word(0), ACCESS_TAKEN);
    CHECK_EQ(get_list(raw), 256);

    /* A factory reset leaves no list, which is an empty one. */
    CHECK(s3_store_flush() && s3_store_erase() && !get_list(raw));
    CHECK_EQ(word(0), ACCESS_ALLOWED);
    CHECK(s3_store_mount(scratch, sizeof scratch));
    CHECK_EQ(word(0), ACCESS_ALLOWED);
    /* Neither does a store with other values in it have one. */
    CHECK(s3_app_save(S3_SYSTEM_ID, S3_DISPLAY_KEY, "1234567", 7) && s3_store_flush());
    CHECK_EQ(word(0), ACCESS_ALLOWED);
}

/* ---- What an app saves ---- */

static uint8_t value[1024];
static size_t value_size;
static bool kept_open, kept_close;

static void saver_open(void *state, int64_t now)
{
    (void)state, (void)now;
    kept_open = os_save("game", value, value_size);
}

static void saver_close(void *state)
{
    (void)state;
    kept_close = os_save("place", value, value_size);
}

static const os_app_t saver = {SUMIOS_API, 64, saver_open, saver_close, app_key, app_draw};

static void run_saver(uint8_t with, size_t size)
{
    memset(value, with, sizeof value);
    value_size = size;
    CHECK_EQ(s3_app_open(0, d.now), S3_APPS_READY);
    s3_app_close();
}

/* The size of a value of the app, all of it bytes `with`. */
static size_t saved(const char *name, uint8_t with)
{
    uint8_t out[1024];
    size_t n = s3_app_load("saver", name, out, sizeof out);
    for (size_t i = 0; i < n; ++i)
        CHECK_EQ(out[i], with);
    return n;
}

/* What an app could not save as it closed is not lost without a word. */
static void values(void)
{
    fresh();
    PACK(0, "saver", "")->package.network = 0;
    given = &saver;
    s3_app_lost();
    run_saver(1, 100);
    CHECK(kept_open && kept_close && !s3_app_lost());
    CHECK(s3_store_flush() && s3_store_mount(scratch, sizeof scratch));
    CHECK(saved("game", 1) == 100 && saved("place", 1) == 100);

    /* Full, but for what the system needs. The values before stay. */
    char id[16];
    for (unsigned i = 0; s3_store_free() > 1100; ++i) {
        snprintf(id, sizeof id, "fill-%u", i);
        CHECK(s3_app_save(id, "x", value, sizeof value));
    }
    CHECK(s3_app_save("fill", "y", value, s3_store_free() - 34 - 50));
    CHECK_EQ(s3_store_free(), 50);
    run_saver(2, 200);
    CHECK(!kept_open && !kept_close && s3_app_lost() && !s3_app_lost());
    CHECK(saved("game", 1) == 100 && saved("place", 1) == 100);
    /* The app was told while it was open, and says it itself. */
    kept_close = false;
    memset(value, 3, sizeof value);
    value_size = 150;
    CHECK_EQ(s3_app_open(0, d.now), S3_APPS_READY);
    CHECK(kept_open && !s3_app_lost());
    value_size = 151;
    s3_app_close();
    CHECK(!kept_close && s3_app_lost());
    CHECK(s3_store_flush() && s3_store_mount(scratch, sizeof scratch));
    CHECK(saved("game", 3) == 150 && saved("place", 1) == 100);
    /* Less than before always fits. */
    run_saver(4, 60);
    CHECK(kept_open && kept_close && !s3_app_lost());

    /* The write after the close fails. The home screen says so, and the next
     * app hears it from os_save. Nothing old is lost with the new. */
    fresh();
    PACK(0, "saver", "")->package.network = 0;
    given = &saver;
    run_saver(5, 100);
    CHECK(s3_store_flush());
    run_saver(6, 100);
    CHECK(kept_close && s3_storage() == S3_PENDING);
    nor.fail_change = nor.programs + nor.erases + 1;
    CHECK(!s3_store_flush() && s3_storage() == S3_FAILED);
    run_saver(7, 100);
    CHECK(!kept_open && !kept_close && !s3_app_lost());
    CHECK(saved("game", 7) == 100 && saved("place", 7) == 100); /* Until the restart. */
    reset_io();
    CHECK(s3_store_mount(scratch, sizeof scratch));
    CHECK(saved("game", 5) == 100 && saved("place", 5) == 100);
    run_saver(8, 100);
    CHECK(kept_open && kept_close && s3_store_flush());
    fresh();
}

/* ---- What the owner does ---- */

static void takes_back(void)
{
    static uint8_t raw[1024];
    fresh();
    PACK(0, "prices", FIXED);
    CHECK(everyone(0, true, "official") && agree_file(0));
    /* In the Portal, while an older word is on the card. */
    CHECK(portal_does("prices", "withdraw") && everyone(0, false, "new"));
    CHECK(access_load("prices", work, sizeof work) == -1); /* It had nothing else in it. */
    CHECK(agree_file(0) && everyone(0, false, "new"));
    /* Forgetting is not allowing. */
    CHECK(portal_does("prices", "forget") && everyone(0, false, "new"));
    CHECK(access_forget("prices") && word(0) == ACCESS_TAKEN);
    /* An app cannot reach the list. The one that opens is not asked. */
    CHECK_EQ(s3_app_open(0, d.now), S3_APP_ASKS);
    d.view = ASKING;
    CHECK(press(S3_KEY_ESC) && !strcmp(s3_app_id(), "prices"));
    CHECK_EQ(os_load(S3_TAKEN_KEY, raw, sizeof raw), 0);
    CHECK(os_save(S3_TAKEN_KEY, "other\0\0\0\0\0\0\0\0\0\0", 16));
    os_forget(S3_TAKEN_KEY);
    CHECK_EQ(request(), OS_DENIED);
    CHECK_EQ(get_list(raw), 16);
    /* The list is read at each request, as the verdict is not all of it. */
    CHECK(access_allow("prices"));
    CHECK_EQ(request(), OS_PENDING);
    CHECK(access_withdraw("prices", ACCESS_ALLOWED, work));
    CHECK_EQ(request(), OS_DENIED);
    s3_app_close();

    /* No card: still refused, and Enter on the page allows it. */
    model.disconnected = true;
    CHECK_EQ(s3_app_open(0, d.now), S3_APP_ASKS);
    CHECK(list()->page.state == FIRST && list()->page.shows == ASKS);
    d.view = ASKING;
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && verdict() && asked == OS_PENDING);
    s3_app_close();
    CHECK(portal_does("prices", "withdraw") && word(0) == ACCESS_TAKEN);
    CHECK(portal_agrees(0) && word(0) == ACCESS_ALLOWED);
    CHECK(portal_agrees(0) && word(0) == ACCESS_ALLOWED);
    CHECK(portal_does("prices", "withdraw"));
    CHECK(!call("prices\nagree\n0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
    CHECK_EQ(word(0), ACCESS_TAKEN);
    model.disconnected = false;

    /* Removed and installed again it starts anew. */
    CHECK(agree_file(0) && access_remove("prices"));
    CHECK(access_load("prices", work, sizeof work) == -1 && everyone(0, true, "official"));
    CHECK(access_remove("prices"));

    /* An update with another fixed host asks nothing, one with a field does. */
    PACK(0, "prices", FIXED "hnew.example.com\0");
    CHECK(everyone(0, true, "official"));
    PACK(0, "prices", "fuser?\0" FIXED);
    CHECK(everyone(0, false, "new"));
    /* What was taken back stays so in the next version. */
    PACK(0, "prices", FIXED);
    CHECK(access_withdraw("prices", ACCESS_ALLOWED, work));
    PACK(0, "prices", FIXED "hnew.example.com\0");
    CHECK(everyone(0, false, "new"));
}

/* An app with an account: the word goes and what was typed stays. */
static void ordinary(void)
{
    /* The web permission always asks, even for an official package. */
    fresh();
    PACK(0, "browser", "h*\0")->genuine = true;
    CHECK(everyone(0, false, "new"));
    CHECK(agree_file(0) && everyone(0, true, "agreed"));
    CHECK(portal_does("browser", "withdraw") && everyone(0, false, "new"));
    /* Agreeing to read is not agreeing to send. */
    CHECK(agree_file(0) && everyone(0, true, "agreed"));
    PACK(0, "browser", "h*\0h+\0")->genuine = true;
    CHECK(everyone(0, false, "changed"));
    CHECK(agree_file(0) && everyone(0, true, "agreed"));
    PACK(0, "browser", "h*\0")->genuine = true;
    CHECK(everyone(0, false, "changed"));

    static const char typed[] = "server=nas.example.org\ntoken*=t0psecret\n";
    fresh();
    PACK(0, "prices", ACCOUNT);
    CHECK(access_store("prices", typed) && agree_file(0) && everyone(0, true, "agreed"));
    CHECK(portal_does("prices", "withdraw") && everyone(0, false, "new"));
    CHECK(access_load("prices", work, sizeof work) > 0 && !strcmp(work, typed));
    CHECK(portal_does("prices", "withdraw") && everyone(0, false, "new"));
    CHECK(agree_file(0));
    s3_files_release();
    model.disconnected = true;
    CHECK(!portal_does("prices", "withdraw"));
    model.disconnected = false;
    CHECK(everyone(0, true, "agreed"));

    /* The same with the keys. */
    CHECK(s3_consent_list(&d) && press(S3_KEY_ENTER) && list()->page.shows == ONE);
    CHECK_EQ(list()->page.state, AGREED);
    model.fail_write = model.writes + 1;
    CHECK(press(S3_KEY_ENTER) && list()->page.state == AGREED && list()->page.failed && !list()->page.device);
    model.fail_write = 0;
    model.fault = false;
    CHECK(press(S3_KEY_ENTER) && list()->page.state == FIRST && !list()->page.failed && d.view == ASKING);
    for (size_t i = 0; i + 9 <= sizeof(page_t); ++i)
        CHECK(memcmp((uint8_t *)list() + i, "t0psecret", 9));
    CHECK(access_load("prices", work, sizeof work) > 0 && !strcmp(work, typed));
    /* The page stays, and Enter gives the word again. */
    CHECK(press(S3_KEY_ENTER) && list()->page.state == AGREED && d.view == ASKING && !*s3_app_id());
    CHECK(press(S3_KEY_ESC) && list()->page.shows == LIST && list()->allowed[0]);
    CHECK(press(S3_KEY_ENTER));
    model.disconnected = true;
    CHECK(press(S3_KEY_ENTER) && list()->page.state == NO_CARD);
    CHECK(press(S3_KEY_ESC) && !list()->allowed[0]);
    model.disconnected = false;
    left = 0;
    CHECK(press(GO_HOME) && d.view == HOME && left == 1);
    CHECK(everyone(0, true, "agreed"));
}

/* ---- The list on the device ---- */

static uint16_t frame[GFX_W * GFX_H];

/* For the folder in S3_RECOVERY_FRAMES, as the tour does. */
static void picture(const char *name)
{
    char path[512];
    const char *folder = getenv("S3_RECOVERY_FRAMES");
    if (!folder)
        return;
    snprintf(path, sizeof path, "%s/hosts-%s-%s.rgb565", folder, name, s3_preferences()->language);
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(frame, sizeof frame, 1, f) == 1 && !fclose(f));
}

static void draw_list(const char *name)
{
    CHECK(s3_consent_render(&d));
    for (int i = 0; i < GFX_W * GFX_H; ++i) {
        unsigned v = list()->white[i / 2] >> (i % 2 ? 4 : 0) & 15;
        frame[i] = (uint16_t)((v * 31 / 15) << 11 | (v * 63 / 15) << 5 | v * 31 / 15);
    }
    picture(name);
}

static void draw_page(void)
{
    gfx_surface_t s;
    gfx_surface_init(&s, frame, GFX_W, GFX_H, GFX_RGB565);
    s3_consent_draw(&s);
    for (int y = 0; y < GFX_H; ++y)
        for (int x = 0; x < GFX_W; ++x)
            if (frame[y * GFX_W + x] && (x < LEFT - 1 || x > RIGHT || y < 5)) {
                printf("Ink at (%d, %d)\n", x, y);
                ++test_failures;
                return;
            }
}

static int wide(const gfx_font_t *font, text_t t)
{
    return gfx_text_width(font, s3_text(t), strlen(s3_text(t)), 0);
}

static void device(void)
{
    fresh();
    /* Nothing to show, and Enter opens nothing. */
    CHECK(s3_consent_list(&d) && !list()->count && s3_consent_render(&d));
    CHECK(!press(S3_KEY_ENTER) && !press(S3_KEY_DOWN) && !press(S3_KEY_UP) && !press('x'));
    left = 0;
    CHECK(press(S3_KEY_ESC) && d.view == HOME && !left); /* Back to the row. */

    static const char *const ids[PACKS] = {"zebra", "mail-box", "prices", "alpha", "foreign", "quiz"};
    for (int i = 0; i < PACKS; ++i)
        PACK(i, ids[i], FIXED);
    packs[4].genuine = false;
    PACK(1, "mail-box", ACCOUNT);
    CHECK(access_withdraw("prices", ACCESS_ALLOWED, work));
    CHECK(s3_consent_list(&d) && list()->count == 5 && d.view == ASKING);
    static const int order[] = {3, 1, 2, 5, 0};
    for (unsigned i = 0; i < 5; ++i) {
        CHECK(list()->package[i] == &packs[order[i]].package);
        CHECK_EQ(list()->allowed[i], order[i] != 1 && order[i] != 2);
    }
    CHECK(!press(S3_KEY_UP) && s3_consent_render(&d));
    for (unsigned i = 1; i < 5; ++i) {
        CHECK(press(S3_KEY_DOWN) && list()->selected == i && s3_consent_render(&d));
        CHECK_EQ(list()->top, i > 2);
    }
    CHECK(!press(S3_KEY_DOWN) && list()->selected == 4);
    while (list()->selected != 2)
        CHECK(press(S3_KEY_UP));
    CHECK_EQ(list()->top, 1);
    CHECK(press(S3_KEY_ENTER) && !s3_consent_render(&d));
    CHECK(list()->page.package == &packs[2].package && list()->page.state == FIRST);
    draw_page();
    /* The Enter that opened the page is not one for it. */
    d.now = list()->page.since;
    CHECK(!s3_consent_key(&d, &(os_key_t){.code = S3_KEY_ENTER, .kind = OS_PRESS}));
    CHECK(press(S3_KEY_ENTER) && list()->page.state == AGREED && d.view == ASKING && word(2) == ACCESS_ALLOWED);
    draw_page();
    CHECK(press(S3_KEY_ESC) && list()->selected == 2 && list()->allowed[2]);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_ENTER) && word(2) == ACCESS_TAKEN);
    CHECK(press(S3_KEY_ESC) && !list()->allowed[2]);
    CHECK(press(S3_KEY_ENTER) && press(GO_HOME) && d.view == HOME && left == 1);

    /* Beside the Portal too, but not while the card is lent or an app is open. */
    portal = true;
    CHECK(s3_consent_list(&d) && press(GO_HOME) && d.view == HOME);
    portal = false;
    s3_files_release();
    CHECK(blocks_lend(true) && !s3_consent_list(&d) && blocks_lend(false));
    CHECK(!s3_app_open(0, d.now) && !s3_consent_list(&d));
    s3_app_close();
    CHECK(s3_consent_list(&d) && press(GO_HOME));

    for (int i = 0; i < TEXT_LANGUAGES; ++i) {
        CHECK(wide(UI_FONT_TITLE, TEXT_CARD_NET) <= 180);
        CHECK(wide(UI_FONT_VALUE, TEXT_CARD_NET_ON) <= 100 && wide(UI_FONT_VALUE, TEXT_CARD_NET_OFF) <= 100);
        CHECK(wide(UI_FONT_VALUE, TEXT_CARD_NET_NONE) <= 224);
        CHECK(wide(SMALL, TEXT_BACK) + wide(SMALL, TEXT_CARD_NET_TAKE) + 8 <= RIGHT - LEFT);
        CHECK(s3_adjust(PREF_LANGUAGE, 1));
    }
}

/* What the tour cannot show, as its library has one app with servers. */
static void pictures(void)
{
    for (int i = 0; i < TEXT_LANGUAGES; ++i) {
        fresh();
        CHECK(s3_consent_list(&d));
        draw_list("empty");
        static const char *const ids[] = {"calendar", "home", "mail", "prices", "weather"};
        for (int k = 0; k < 5; ++k)
            PACK(k, ids[k], FIXED);
        PACK(1, "home", ACCOUNT);
        PACK(2, "mail", ACCOUNT);
        CHECK(agree_file(2) && access_withdraw("prices", ACCESS_ALLOWED, work));
        CHECK(s3_consent_list(&d));
        draw_list("list");
        for (int n = 0; strcmp(list()->package[list()->selected]->id, "mail") && n < 5; ++n)
            CHECK(press(S3_KEY_DOWN));
        CHECK(!strcmp(list()->package[list()->selected]->id, "mail"));
        CHECK(press(S3_KEY_ENTER) && list()->page.state == AGREED);
        draw_page();
        picture("agreed");
        model.fail_write = model.writes + 1;
        CHECK(press(S3_KEY_ENTER) && list()->page.failed);
        draw_page();
        picture("agreed-unsaved");
        CHECK(press(GO_HOME) && s3_adjust(PREF_LANGUAGE, 1));
    }
}

/* ---- The verdict that app_host.c keeps ---- */

static void kept(void)
{
    fresh();
    PACK(0, "prices", FIXED);
    PACK(1, "foreign", FIXED)->genuine = false;
    PACK(2, "box", ACCOUNT);
    PACK(3, "quiet", FIXED)->package.network = 0;
    /* The gate reads the package once, however often the app asks. */
    CHECK(!s3_app_open(0, d.now) && verdict());
    CHECK(request() == OS_PENDING && request() == OS_PENDING);
    CHECK_EQ(gates, 1);
    s3_app_close();
    CHECK(!verdict());
    /* Not at all where its verdict counts for nothing. */
    CHECK(s3_app_open(2, d.now) == S3_APP_ASKS && gates == 1 && !verdict());
    CHECK(!s3_app_open(3, d.now) && gates == 1 && !verdict());
    CHECK_EQ(asked, OS_DENIED);
    s3_app_close();
    /* The next app, also from the page. */
    for (int how = 0; how < 2; ++how) {
        CHECK(!s3_app_open(0, d.now) && verdict());
        s3_app_close();
        CHECK(s3_app_open(1, d.now) == S3_APP_ASKS && !verdict());
        d.view = ASKING;
        if (how) {
            CHECK(press(GO_HOME) && d.view == HOME && !verdict());
        } else {
            CHECK(press(S3_KEY_ESC) && !verdict() && asked == OS_DENIED && request() == OS_DENIED);
            s3_app_close();
        }
    }
    /* A page for an official app, left with G0 or opened without. */
    CHECK(access_withdraw("prices", ACCESS_ALLOWED, work));
    CHECK(s3_app_open(0, d.now) == S3_APP_ASKS && !verdict());
    d.view = ASKING;
    CHECK(press(GO_HOME) && !verdict());
    CHECK(s3_app_open(0, d.now) == S3_APP_ASKS && press(S3_KEY_ESC) && verdict() && request() == OS_DENIED);
    s3_app_close();
    CHECK(!verdict());
    /* A refused open. */
    refuse = S3_APPS_FOREIGN;
    CHECK(s3_app_open(0, d.now) == S3_APPS_FOREIGN && !verdict());
    refuse = 0;
}

/* An app from outside that the owner allowed to start. It is in every list
 * and asks for its servers, also fixed ones, as it is no official app. */
static void outside(void)
{
    fresh();
    PACK(0, "tetris", FIXED)->genuine = false;
    PACK(1, "stranger", FIXED)->genuine = false;
    PACK(2, "prices", FIXED);
    packs[0].permitted = true;
    CHECK(everyone(0, false, "new"));
    CHECK(everyone(1, false, "-"));
    CHECK(everyone(2, true, "official"));
    /* The word is a file on the card, not a row of the store. */
    CHECK(portal_agrees(0) && everyone(0, true, "agreed"));
    CHECK(access_load("tetris", work, sizeof work) > 0);
    CHECK(!s3_app_open(0, d.now) && !verdict() && asked == OS_PENDING);
    s3_app_close();
    CHECK(portal_does("tetris", "withdraw") && everyone(0, false, "new"));
    CHECK(!portal_does("stranger", "withdraw") && !portal_agrees(1));

    /* The same from the page before it, */
    CHECK_EQ(s3_app_open(0, d.now), S3_APP_ASKS);
    CHECK(list()->page.state == FIRST && !list()->page.official);
    d.view = ASKING;
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && !verdict() && asked == OS_PENDING);
    s3_app_close();
    /* and from the list, which shows it as an ordinary one. */
    CHECK(s3_consent_list(&d) && list()->count == 2 && !strcmp(list()->package[1]->id, "tetris"));
    CHECK(!list()->official[1] && list()->official[0] && list()->allowed[1]);
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && list()->page.shows == ONE);
    CHECK(!list()->page.official && list()->page.word == ACCESS_ORDINARY && list()->page.state == AGREED);
    draw_page();
    CHECK(press(S3_KEY_ENTER) && list()->page.state == FIRST && press(GO_HOME) && everyone(0, false, "new"));
    /* Without a card it has no word, and an official one needs none. */
    CHECK(agree_file(0));
    s3_files_release();
    model.disconnected = true;
    CHECK(s3_app_open(0, d.now) == S3_APP_ASKS && list()->page.state == NO_CARD);
    CHECK(s3_consent_list(&d) && !list()->allowed[1] && list()->allowed[0] && press(GO_HOME));
    model.disconnected = false;
    /* The switch goes off, or the build off the list. */
    packs[0].permitted = false;
    CHECK(listed("tetris") == -1 && on_device(0) == -1 && !strcmp(state("tetris"), "-"));
}

/* Toolkit has no network section, and its service still needs the verdict.
 * The id alone gives none: a package of another source, or one put on the
 * card by hand, may have it. */
static void toolkit(void)
{
    fresh();
    PACK(0, SVC_TOOLKIT, "")->package.network = 0;
    PACK(1, SVC_TOOLKIT, "")->package.network = 0;
    PACK(2, "toolkits", "")->package.network = 0;
    PACK(3, "tool", "")->package.network = 0;
    PACK(4, SVC_TOOLKIT, FIXED);
    packs[1].genuine = packs[4].genuine = false;
    for (int i = 0; i < 2; ++i) {
        gates = 0;
        CHECK(!s3_app_open(0, d.now) && verdict() && gates == 1);
        /* It is for the service, not for os_http. */
        CHECK(asked == OS_DENIED && request() == OS_DENIED);
        s3_app_close();
        CHECK(!verdict());
        /* The same id with other bytes, after the right one. */
        CHECK(!s3_app_open(1, d.now) && !verdict() && gates == 2);
        s3_app_close();
        CHECK(!s3_app_open(2, d.now) && !verdict() && gates == 2);
        s3_app_close();
        CHECK(!s3_app_open(3, d.now) && !verdict() && gates == 2);
        s3_app_close();
        CHECK(s3_app_open(4, d.now) == S3_APP_ASKS && !verdict());
        d.view = ASKING;
        CHECK(press(S3_KEY_ESC) && !verdict());
        s3_app_close();
    }
    /* No page, and no row in a list. */
    packs[4].there = false;
    CHECK(listed(SVC_TOOLKIT) == -1 && on_device(0) == -1);
}

/* What Sushi may do hangs on the same verdict. An app from outside that calls
 * itself sushi opens here, as if the owner had let it, and is not the one. */
static void sushi(void)
{
    fresh();
    PACK(0, S3_SUSHI, "")->package.network = 0;
    PACK(1, S3_SUSHI, "")->package.network = 0;
    PACK(2, "sushis", "")->package.network = 0;
    PACK(3, SVC_TOOLKIT, "")->package.network = 0; /* Official and asked for, with another id. */
    packs[1].genuine = false;
    CHECK(!s3_app_sushi());
    for (int i = 0; i < 2; ++i) {
        gates = 0;
        CHECK(!s3_app_open(0, d.now) && s3_app_sushi() && gates == 1);
        CHECK(request() == OS_DENIED); /* No network with it. */
        s3_app_close();
        CHECK(!s3_app_sushi());
        CHECK(!s3_app_open(1, d.now) && !strcmp(s3_app_id(), S3_SUSHI) && !s3_app_sushi() && gates == 2);
        s3_app_close();
        CHECK(!s3_app_open(2, d.now) && !s3_app_sushi() && gates == 2);
        s3_app_close();
        CHECK(!s3_app_open(3, d.now) && verdict() && !s3_app_sushi());
        s3_app_close();
    }
}

/* The same name on an outside package gives no control over the panel. */
static torch_light_t *lamp;

static void torch_open(void *memory, int64_t now)
{
    (void)now;
    lamp = memory;
    *lamp = (torch_light_t){TORCH_V1, TORCH_MAX};
}

static void torch(void)
{
    fresh();
    PACK(0, S3_TORCH, "")->package.network = 0;
    PACK(1, S3_TORCH, "")->package.network = 0;
    PACK(2, "torchlight", "")->package.network = 0;
    packs[1].genuine = false;
    os_app_t dummy = app;
    dummy.open = torch_open;
    given = &dummy;
    CHECK_EQ(s3_app_torch(), -1);
    CHECK(!s3_app_open(0, d.now));
    CHECK_EQ(lamp->version, TORCH_PWM);
    CHECK_EQ(s3_app_torch(), 10);
    lamp->level = 7;
    CHECK_EQ(s3_app_torch(), 7);
    lamp->level = 0;
    CHECK_EQ(s3_app_torch(), 0);
    lamp->level = 11;
    CHECK_EQ(s3_app_torch(), -1);
    lamp->level = 10;
    s3_app_close();
    CHECK_EQ(s3_app_torch(), -1);
    for (int i = 1; i <= 2; ++i) {
        CHECK(!s3_app_open(i, d.now));
        CHECK_EQ(lamp->version, TORCH_V1);
        lamp->version = TORCH_PWM;
        CHECK_EQ(s3_app_torch(), -1);
        s3_app_close();
    }
    given = &app;
    CHECK(!s3_app_open(0, d.now)); /* No protocol at the start of the state. */
    CHECK_EQ(s3_app_torch(), -1);
    s3_app_close();

    awake_facts_t facts = {.off = 30000000};
    CHECK_EQ(s3_torch_light(10, true, true, true, 76, 0, &facts), 76);
    CHECK_EQ(s3_torch_light(0, true, true, true, 76, 0, &facts), 76);
    CHECK_EQ(s3_torch_light(7, false, false, false, 76, 0, &facts), 76);
    CHECK_EQ(s3_torch_light(-1, true, false, false, 76, 0, &facts), 76);
    CHECK_EQ(s3_torch_light(0, true, false, false, 76, 0, &facts), 0);
    CHECK_EQ(s3_torch_light(7, true, false, true, 76, 0, &facts), 179);
    CHECK_EQ(facts.held, 0);
    awake_t screen = {0};
    int64_t next;
    CHECK_EQ(awake_at(&screen, facts.off, &facts, &next), AWAKE_DARK);
    CHECK_EQ(s3_torch_light(10, true, false, false, 76, 0, &facts), 255);
    CHECK_EQ(facts.held, 1000000);
}

/* ---- A large app, which first waits for its memory ---- */

/* The rest of a start. Until the app is open nobody may connect, and Settings
 * have no page for their list. */
static int opens(int answer)
{
    while (answer == S3_APPS_WAIT) {
        CHECK(!*s3_app_id() && request() == OS_DENIED && !s3_consent_list(&d));
        d.now += 10000;
        answer = s3_app_opening(d.now);
    }
    return answer;
}

/* Behind the page. */
static int answered(int key)
{
    d.view = ASKING;
    CHECK(press(key));
    return opens(d.view == APPS ? S3_APPS_READY : d.view == OPENING ? S3_APPS_WAIT : S3_APPS_BUSY);
}

static void large(void)
{
    for (int turns = 0; turns < 4; ++turns) {
        fresh();
        PACK(0, "prices", FIXED);
        PACK(1, "foreign", FIXED)->genuine = false;
        given = &large_app;
        arena.turns = turns;
        /* The verdict of this start, whoever was there before. */
        for (int i = 0; i < 2; ++i) {
            CHECK_EQ(opens(s3_app_open(0, d.now)), S3_APPS_READY);
            CHECK(verdict() && asked == OS_PENDING && request() == OS_PENDING);
            s3_app_close();
            CHECK(!verdict());
            CHECK_EQ(s3_app_open(1, d.now), S3_APP_ASKS);
            CHECK_EQ(answered(S3_KEY_ESC), S3_APPS_READY);
            CHECK(!verdict() && asked == OS_DENIED && request() == OS_DENIED);
            s3_app_close();
        }
        CHECK_EQ(gates, 4);
        /* It ends with a start that comes to nothing: no memory, */
        arena.refuse = true;
        CHECK_EQ(opens(s3_app_open(0, d.now)), S3_APPS_BUSY);
        CHECK(!verdict());
        arena.refuse = false;
        /* the owner gives up in any turn, */
        for (int at = 0; at < turns; ++at) {
            CHECK_EQ(s3_app_open(0, d.now), S3_APPS_WAIT);
            for (int i = 0; i < at; ++i)
                CHECK_EQ(s3_app_opening(d.now += 10000), S3_APPS_WAIT);
            s3_app_close();
            CHECK(!verdict() && s3_app_opening(d.now += 10000) == S3_APPS_GONE);
        }
        /* the computer gets the card meanwhile. */
        if (turns) {
            CHECK_EQ(s3_app_open(0, d.now), S3_APPS_WAIT);
            s3_files_release();
            CHECK(blocks_lend(true));
            CHECK_EQ(opens(S3_APPS_WAIT), S3_APPS_NO_CARD);
            CHECK(!verdict() && blocks_lend(false));
        }
        /* From the page: without the permission, refused, and with it. */
        CHECK(access_withdraw("prices", ACCESS_ALLOWED, work));
        CHECK_EQ(s3_app_open(0, d.now), S3_APP_ASKS);
        CHECK(answered(S3_KEY_ESC) == S3_APPS_READY && asked == OS_DENIED);
        s3_app_close();
        arena.refuse = true;
        CHECK_EQ(s3_app_open(0, d.now), S3_APP_ASKS);
        CHECK(answered(S3_KEY_ESC) == S3_APPS_BUSY && !verdict());
        arena.refuse = false;
        CHECK_EQ(s3_app_open(0, d.now), S3_APP_ASKS);
        CHECK(answered(S3_KEY_ENTER) == S3_APPS_READY && asked == OS_PENDING && word(0) == ACCESS_ALLOWED);
        s3_app_close();
        CHECK(!verdict() && !arena.taking && !arena.taken);
    }
}

int main(void)
{
    /* As the chip starts, also after a crash: no verdict and no store. */
    CHECK(!verdict() && s3_storage() == S3_RAM);
    PACK(0, "prices", FIXED);
    CHECK_EQ(word(0), ACCESS_ORDINARY);
    CHECK(!access_allow("prices"));
    table();
    unreadable();
    changes();
    values();
    takes_back();
    ordinary();
    device();
    pictures();
    kept();
    outside();
    toolkit();
    sushi();
    torch();
    large();
    TEST_END();
}
