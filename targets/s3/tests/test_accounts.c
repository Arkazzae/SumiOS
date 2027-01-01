/* The form for the account of an app, and the way there and back: account.c
 * over the real account files, settings.c, direct.c and the room that
 * lends it memory, with app_host.c around the app. The library is a
 * stand-in and nothing is sent. The Portal's side here is the same
 * settings_call that net/http.c makes, so what one side saves the other
 * has to read. Pictures go to the folder in S3_RECOVERY_FRAMES. */
#include "../account.c"
#include "../card/volume.h"
#include "../net/portal.h"
#include "../store.h"
#include "../svc/access.h"
#include "../svc/play.h"
#include "../svc/room.h"
#include "../svc/transport.h"
#include "../fiber.h"
#include "arena_model.h"
#include "files_disk.h"
#include "nor.h"
#include "test.h"

/* ---- The library and its apps ---- */

enum { PACKS = 9 };
static struct pack {
    _Alignas(16) os_package_t package;
    char section[RULES_SECTION + 8];
    bool there, genuine, permitted;
} packs[PACKS];
static desktop_t d;
static unsigned left, starts, stops, app_keys;
static uint8_t *app_page;  /* The app's memory, with all of the page after it. */
static uint16_t last_key;
static bool typed_there;   /* The app found some of a secret. */

/* What was typed as a secret in this file, whatever the case. */
static const char *const secrets[] = {"hunter2", "t0psecret", "zażółć"};

static bool holds_secret(const void *memory, size_t size)
{
    const uint8_t *p = memory;
    for (size_t k = 0; k < sizeof secrets / sizeof *secrets; ++k) {
        size_t n = strlen(secrets[k]);
        for (size_t i = 0; i + n <= size; ++i)
            if (!memcmp(p + i, secrets[k], n))
                return true;
    }
    return false;
}

static void spy(void)
{
    typed_there |= holds_secret(app_page, OS_APP_PAGE);
}

static void app_open(void *app, int64_t now)
{
    (void)now;
    app_page = app;
    ++starts;
    spy();
}
static void app_close(void *app) { (void)app; ++stops; spy(); }
static bool app_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)now;
    ++app_keys;
    last_key = key->code;
    spy();
    if (key->code == '1')
        s3_app_account(S3_APP_ACCOUNT_MISSING); /* As jobs.c does. */
    if (key->code == '2')
        s3_app_account(S3_APP_ACCOUNT_REFUSED);
    if (key->code == '3')
        CHECK_EQ(s3_app_account_ask(), s3_app_account_has());
    return true;
}
static int64_t app_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    gfx_clear(s, 0x1234);
    spy();
    return OS_NEVER;
}
static const os_app_t app = {SUMIOS_API, 64, app_open, app_close, app_key, app_draw};

s3_apps_open_t s3_apps_open(int k, uint8_t *work, const os_app_t **out, const os_package_t **package)
{
    (void)work;
    *out = &app;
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

static const struct pack *of(const os_package_t *package)
{
    return (const struct pack *)(const void *)package;
}

bool s3_apps_genuine(const os_package_t *package) { return of(package)->genuine; }
bool s3_apps_may(const os_package_t *package)
{
    CHECK(!of(package)->genuine); /* Read twice for nothing. */
    return of(package)->genuine || of(package)->permitted;
}

const char *s3_apps_network(const os_package_t *package, size_t *size)
{
    *size = sizeof packs->section;
    return package->network ? of(package)->section : NULL;
}

/* ---- The rest of the system ---- */

bool s3_portal_on(void) { return false; }
void s3_portal_yield(void) {}
void s3_home_leave(void) { ++left; }
static const gfx_scene_t *scene;
void s3_prepare_scene(const gfx_scene_t *next) { scene = next; }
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
bool s3_consent_due(const os_app_t *a, const os_package_t *p, bool *official, int64_t now)
{
    (void)a, (void)now;
    *official = s3_apps_genuine(p);
    return false;
}
bool os_time(os_time_t *time)
{
    *time = (os_time_t){.year = 2026, .month = 12, .day = 24, .hour = 12};
    return true;
}
int api_request(direct_t *q) { (void)q; abort(); }
int feed_request(direct_t *q, int max) { (void)q, (void)max; abort(); }
int ftp_request(direct_t *q) { (void)q; abort(); }
int mail_request(direct_t *q) { (void)q; abort(); }
int music_command(const char *a, const os_track_t *t, int n, int f, direct_t *q)
{
    (void)a, (void)t, (void)n, (void)f, (void)q;
    abort();
}
int network_ready(void) { abort(); }
bool vault_random(uint8_t *out, size_t size)
{
    static uint8_t next;
    for (size_t i = 0; i < size; ++i)
        out[i] = (uint8_t)(++next * 29 + 3);
    return true;
}
bool interrupted(void) { return false; }
void svc_conn_close(svc_conn_t *c) { (void)c; }
void svc_tcp_close(int handle) { (void)handle; }
void svc_sockets_forget(const void *at, size_t size) { (void)at, (void)size; }
void tls_clear(tls_client_t *t) { (void)t; }

/* As desktop.c. */
void s3_reselect(desktop_t *desktop) { (void)desktop; }
bool s3_launch(desktop_t *desktop)
{
    int answer = s3_app_open((int)(desktop->selection - APPS), desktop->now);
    CHECK(desktop->view != HOME); /* So that no held key reaches the app. */
    desktop->view = answer == S3_APPS_READY ? APPS : HOME;
    return answer == S3_APPS_READY;
}

static bool event(os_key_t e)
{
    d.now += 100000;
    if (d.view == FILLING)
        return s3_account_key(&d, &e);
    if (d.view != APPS)
        return false;
    int over = s3_account_over(&d, &e);
    if (over != S3_ACCOUNT_PASS)
        return over == S3_ACCOUNT_DID;
    bool did = s3_app_event(&e, d.now, NULL);
    return s3_account_asked(&d) || did;
}

/* ---- Help ---- */

static bool press(int code)
{
    return event((os_key_t){.code = (uint16_t)code, .kind = OS_PRESS});
}

static bool held(int code, int with)
{
    return event((os_key_t){.code = (uint16_t)code, .held = (uint8_t)with, .kind = OS_PRESS});
}

static void times(int code, int n)
{
    while (n--)
        CHECK(press(code));
}

/* UTF-8 as the keyboard gives it. */
static void type_in(const char *text)
{
    CHECK(s3_account_typing());
    for (const uint8_t *p = (const uint8_t *)text; *p; ++p) {
        int code = *p;
        if (code >= 0xc0) {
            code = (code & 31) << 6 | (p[1] & 63);
            ++p;
        }
        CHECK(held(code, code > 127 ? OS_ALT : 0));
    }
}

/* Types a value and goes on. */
static void fill_in(const char *text)
{
    if (*text)
        type_in(text);
    CHECK(press(S3_KEY_ENTER));
}

static struct pack *pack(int i, const char *id, const char *section, size_t size)
{
    struct pack *p = &packs[i];
    memset(p, 0, sizeof *p);
    strcpy(p->package.id, id);
    strcpy(p->package.name, id);
    p->package.header = sizeof p->package;
    p->package.network = size > 1;
    memcpy(p->section, section, size);
    p->there = p->genuine = true;
    return p;
}

static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];

static void fresh(void)
{
    s3_app_close();
    CHECK_EQ(stops, starts);
    s3_files_release();
    memset(disk, 0xff, sizeof disk);
    reset_io();
    CHECK(s3_store_mount(scratch, sizeof scratch));
    model = (card_model_t){0};
    files_fixture(true);
    memset(packs, 0, sizeof packs);
    typed_there = false;
    d = (desktop_t){.battery = 50, .now = 1000000, .selection = APPS};
}

/* An app opens and its service answers as key `says` has it. */
static void opened(const char *id, int says)
{
    fresh();
    pack(0, id, "", 1);
    CHECK_EQ(s3_app_open(0, d.now), S3_APPS_READY);
    d.view = APPS;
    if (says)
        CHECK(press(says));
}

static const char *file_of(const char *name)
{
    static char text[RULES_ACCOUNT * 2];
    int n = profile_load(name, text, sizeof text);
    s3_files_release();
    return n < 0 ? NULL : text;
}

static bool file_is(const char *name, const char *want)
{
    const char *is = file_of(name);
    bool same = is && want ? !strcmp(is, want) : !is && !want;
    if (!same)
        printf("%s is:\n%s\nand not:\n%s\n", name, is ? is : "(none)", want ? want : "(none)");
    return same;
}

/* A call of the Portal. NULL for an error, which `portal_error` keeps. */
static _Alignas(16) uint8_t desk[SETTINGS_ROOM];
static int portal_error;
static const char *portal(const char *text)
{
    bool json;
    size_t n = strlen(text);
    memset(desk, 0, sizeof desk);
    memcpy(desk, text, n);
    svc_room_recall(); /* Beside an open app the Portal is told to wait. */
    int size = portal_error = settings_call(desk, sizeof desk, n, SETTINGS_BODY, &json);
    s3_files_release();
    if (size < 0)
        return NULL;
    desk[SETTINGS_BODY + size] = 0;
    return (const char *)desk + SETTINGS_BODY;
}

static bool portal_shows(const char *id, const char *want)
{
    char text[40];
    snprintf(text, sizeof text, "%s\nsettings\n", id);
    const char *is = portal(text);
    bool same = is && !strcmp(is, want);
    if (!same)
        printf("The Portal shows:\n%s\nand not:\n%s\n", is ? is : "(an error)", want);
    return same;
}

/* The app is back, and nobody kept anything. */
static bool app_is_back(unsigned before)
{
    return d.view == APPS && *s3_app_id() && starts == before + 1 && !typed_there &&
           !holds_secret(app_page, OS_APP_PAGE) && !s3_app_account_says();
}

static uint16_t frame[GFX_W * GFX_H];

static void picture(const char *name)
{
    char path[512];
    const char *folder = getenv("S3_RECOVERY_FRAMES");
    if (!folder)
        return;
    snprintf(path, sizeof path, "%s/account-%s-%s.rgb565", folder, name, s3_preferences()->language);
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(frame, sizeof frame, 1, f) == 1 && !fclose(f));
}

static void draw(const char *name)
{
    scene = NULL;
    s3_account_render(&d);
    account_t *a = state();
    CHECK(a && scene == &a->scene);
    for (int i = 0; a && i < GFX_W * GFX_H; ++i) {
        unsigned v = a->white[i / 2] >> (i % 2 ? 4 : 0) & 15;
        frame[i] = (uint16_t)((v * 31 / 15) << 11 | (v * 63 / 15) << 5 | v * 31 / 15);
    }
    if (name)
        picture(name);
}

/* ---- The cases ---- */

static const char *const fingerprint = "SHA256:abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQ";

/* Every service from nothing to a saved account, only with the keys that a
 * person needs, and the Portal reads each back. */
static void services(void)
{
    unsigned before;
    opened("nami", '1');
    before = starts;
    CHECK(press(S3_KEY_ENTER) && d.view == FILLING && !*s3_app_id() && state()->shows == EDIT);
    fill_in("music.example.com");
    fill_in("ola");
    fill_in("hunter2");
    fill_in("");
    CHECK(state()->shows == FORM && state()->selected == 4);
    CHECK(press(S3_KEY_ENTER) && app_is_back(before));
    CHECK(file_is("nami.ini", "[profile]\nurl=https://music.example.com\nuser=ola\npassword=hunter2\n"
                              "name=music.example.com\n"));
    CHECK(portal_shows("nami", "[profile]\nstored=1\nurl=https://music.example.com\nuser=ola\nname=music.example.com\n"));

    opened("mail", '1');
    before = starts;
    CHECK(press(S3_KEY_ENTER));
    fill_in("ola@example.com");
    fill_in("hunter2");
    fill_in(" imap.example.com ");
    fill_in("smtp.example.com");
    /* The switch is a row, and Enter there turns it. */
    CHECK(state()->shows == FORM && state()->selected == 4 && press(S3_KEY_ENTER) && press(S3_KEY_DOWN));
    CHECK(state()->field[4].value[0] == '1');
    CHECK(press(S3_KEY_ENTER));
    fill_in("");
    fill_in("Post");
    CHECK(press(S3_KEY_ENTER) && app_is_back(before));
    CHECK(held('a', OS_FN));
    draw("mail");
    times(S3_KEY_DOWN, 8);
    draw("mail-end");
    CHECK(press(S3_KEY_ESC));
    CHECK(file_is("mail.ini", "[profile]\nuser=ola@example.com\npassword=hunter2\nhost=imap.example.com\n"
                              "smtp=smtp.example.com\nsend=1\nfrom=\nname=Post\n"));

    opened("news", '1');
    before = starts;
    CHECK(press(S3_KEY_ENTER));
    fill_in("https://example.com/feed.xml?a=b");
    fill_in("Świat");
    CHECK(press(S3_KEY_ENTER) && app_is_back(before));
    CHECK(file_is("news.ini", "[profile]\nurl=https://example.com/feed.xml?a=b\nname=Świat\n"));

    opened("github", '1');
    before = starts;
    CHECK(press(S3_KEY_ENTER));
    fill_in("octo/repo");
    fill_in("");
    CHECK(state()->selected == 2 && press(S3_KEY_DOWN) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER) &&
          app_is_back(before));
    CHECK(file_is("github.ini", "[profile]\nrepo=octo/repo\ntoken=\nactions=0\nname=octo/repo\n"));

    opened("docker", '1');
    before = starts;
    CHECK(press(S3_KEY_ENTER));
    fill_in("https://dock.example.com/");
    fill_in("2376");
    CHECK(press(S3_KEY_RIGHT) && press(S3_KEY_DOWN) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && app_is_back(before));
    CHECK(file_is("docker.ini", "[profile]\nhost=dock.example.com\nport=2376\ncontrol=1\nname=dock.example.com\n"));

    opened("ftp", '1');
    before = starts;
    CHECK(press(S3_KEY_ENTER));
    fill_in("files.example.com");
    fill_in("");
    fill_in("ola");
    fill_in("hunter2");
    fill_in("/pub");
    CHECK(state()->selected == 5 && press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && app_is_back(before));
    CHECK(held('a', OS_FN) && press(S3_KEY_ENTER));
    times(S3_KEY_DOWN, 6);
    draw("ftp");
    CHECK(press(S3_KEY_ESC) && press(S3_KEY_ESC));
    CHECK(file_is("ftp.ini", "[profile]\nhost=files.example.com\nport=\nuser=ola\npassword=hunter2\nroot=/pub\n"
                             "implicit=0\nupload=1\nname=files.example.com\n"));

    opened("ssh", '1');
    before = starts;
    CHECK(press(S3_KEY_ENTER));
    fill_in("shell.example.com");
    fill_in("22");
    fill_in("ola");
    fill_in("zażółć");
    draw("pin");
    fill_in(fingerprint + 7); /* What ssh-keygen prints after the colon is enough. */
    CHECK(state()->shows == FORM && state()->selected == 5 && press(S3_KEY_DOWN) && press(S3_KEY_DOWN));
    CHECK(press(S3_KEY_ENTER) && app_is_back(before));
    const char *ssh = file_of("ssh.ini");
    CHECK(ssh && strstr(ssh, "password=zażółć\n") && strstr(ssh, fingerprint));
}

/* What the service would refuse the form does not send: it goes back to the
 * field with the reason. */
static void wrong_values(void)
{
    static const struct {
        const char *id, *lines;
        int field;
        text_t why;
    } cases[] = {
        {"nami", "\nola\nhunter2\n", 0, TEXT_CARD_ACC_NEED},
        {"nami", "http://music.example.com\nola\nhunter2\n", 0, TEXT_CARD_ACC_BAD_URL},
        {"nami", "music.example.com/?a\nola\nhunter2\n", 0, TEXT_CARD_ACC_BAD_URL},
        {"nami", "music.example.com:99999\nola\nhunter2\n", 0, TEXT_CARD_ACC_BAD_URL},
        {"nami", "music.example.com\n\nhunter2\n", 1, TEXT_CARD_ACC_NEED},
        {"nami", "music.example.com\nola\n\n", 2, TEXT_CARD_ACC_NEED},
        {"news", "ola@example.com\n\n", 0, TEXT_CARD_ACC_BAD_URL},
        {"ssh", "a b\n\nola\nhunter2\nx\n", 0, TEXT_CARD_ACC_BAD_HOST},
        {"ssh", "a.example.com\n0\nola\nhunter2\nx\n", 1, TEXT_CARD_ACC_BAD_PORT},
        {"ssh", "a.example.com\n70000\nola\nhunter2\nx\n", 1, TEXT_CARD_ACC_BAD_PORT},
        {"ssh", "a.example.com\nssh\nola\nhunter2\nx\n", 1, TEXT_CARD_ACC_BAD_PORT},
        {"ssh", "a.example.com\n\nola\nhunter2\nMD5:00\n", 4, TEXT_CARD_ACC_BAD_PIN},
        {"ssh", "a.example.com\n\nola\n\nabcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQ\n", 3, TEXT_CARD_ACC_EITHER},
        {"github", "octo\n", 0, TEXT_CARD_ACC_BAD_REPO},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        int had = test_failures;
        opened(cases[i].id, '1');
        CHECK(press(S3_KEY_ENTER));
        char text[128];
        for (const char *p = cases[i].lines; *p;) {
            size_t n = strcspn(p, "\n");
            snprintf(text, sizeof text, "%.*s", (int)n, p);
            fill_in(text);
            p += n + 1;
        }
        while (state()->shows == EDIT)
            CHECK(press(S3_KEY_ENTER));
        while (state()->selected < state()->fields)
            CHECK(press(S3_KEY_DOWN));
        CHECK(press(S3_KEY_ENTER) && d.view == FILLING && state()->shows == EDIT);
        CHECK_EQ(state()->selected, cases[i].field);
        CHECK_EQ(state()->fault, cases[i].why);
        char name[16];
        snprintf(name, sizeof name, "wrong-%zu", i);
        draw(name);
        CHECK(file_is(cases[i].id, NULL));
        /* The reason goes with the next letter. */
        CHECK((press(S3_KEY_BACKSPACE) || press('x')) && !state()->fault);
        if (test_failures != had)
            printf("in case %zu\n", i);
    }

    /* Mail needs an SMTP server only to send. */
    opened("mail", '1');
    CHECK(press(S3_KEY_ENTER));
    fill_in("ola@example.com");
    fill_in("hunter2");
    fill_in("imap.example.com");
    fill_in("");
    CHECK(press(S3_KEY_ENTER));
    times(S3_KEY_DOWN, 3);
    CHECK(press(S3_KEY_ENTER) && state()->shows == EDIT && state()->selected == 3 && state()->fault == TEXT_CARD_ACC_NEED);
}

/* Each field stops at its limit, and the longest account is saved. */
static void limits(void)
{
    opened("ftp", '1');
    CHECK(press(S3_KEY_ENTER));
    static const int most_of[] = {128, 5, 120, 256, 150};
    for (int i = 0; i < 5; ++i) {
        for (int k = 0; k < most_of[i]; ++k)
            CHECK(press(i == 1 ? '1' : 'a'));
        CHECK(!press(i == 1 ? '1' : 'a') && (int)strlen(state()->field[i].value) == most_of[i]);
        /* Two bytes do not fit where one is free. */
        CHECK(press(S3_KEY_BACKSPACE) && (i == 1 || !held(0x105, OS_ALT)) && press(i == 1 ? '1' : 'a'));
        if (i == 3)
            draw(NULL);
        CHECK(press(S3_KEY_ENTER));
    }
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && state()->shows == EDIT);
    for (int k = 0; k < 48; ++k)
        CHECK(press('n'));
    CHECK(!press('n') && press(S3_KEY_ENTER));
    /* 11111 is a port. */
    CHECK(press(S3_KEY_ENTER) && d.view == APPS);
    const char *text = file_of("ftp.ini");
    CHECK(text && strlen(text) > 128 + 5 + 120 + 256 + 150 + 48);

    /* Eight at most, and the list then offers no ninth. */
    opened("news", 0);
    char ini[1200] = "news\nsave\n";
    for (int i = 0; i < 8; ++i)
        snprintf(ini + strlen(ini), 80, "[profile]\nname=%d\nurl=https://example.com/%d\n", i, i);
    CHECK(portal(ini));
    CHECK(held('a', OS_FN) && state()->shows == SEVERAL && rows_of(state()) == 8);
    times(S3_KEY_DOWN, 7);
    CHECK(!press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && !strcmp(state()->field[0].value, "https://example.com/7"));
    CHECK(press(S3_KEY_ESC) && state()->shows == SEVERAL && state()->selected == 7 && press(S3_KEY_ESC));
    CHECK(press('3') && state()->shows == SEVERAL); /* Nothing to add. */

    /* All of them together have to fit in one file. */
    opened("ftp", 0);
    static char big[SETTINGS_BODY], part[256];
    memset(part, 'p', sizeof part - 1);
    strcpy(big, "ftp\nsave\n");
    for (int i = 0; i < 5; ++i)
        snprintf(big + strlen(big), sizeof big - strlen(big),
                 "[profile]\nname=%d\nhost=%.128s\nuser=%.120s\npassword=%.255s\nroot=/%.149s\nport=65535\n", i, part, part,
                 part, part);
    CHECK(portal(big) && file_is("ftp.ini", big + 9));
    CHECK(press('3') && state()->fresh);
    fill_in(part + 127);
    fill_in("");
    fill_in(part + 135);
    fill_in(part);
    fill_in("");
    times(S3_KEY_DOWN, 3);
    /* Nothing changed, and what was typed is still there. */
    CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && state()->body == TEXT_CARD_ACC_LONG_BODY);
    draw("long");
    CHECK(file_is("ftp.ini", big + 9) && press(S3_KEY_ENTER) && !strcmp(state()->field[3].value, part));
}

/* Moving about in a value, and what each key does there. */
static void typing(void)
{
    opened("ssh", '1');
    CHECK(!s3_account_typing());
    CHECK(press(S3_KEY_ENTER) && s3_account_typing());
    account_t *a = state();
    char *v = a->field[0].value;
    type_in("abd");
    CHECK(press(S3_KEY_LEFT) && press('c') && !strcmp(v, "abcd") && a->cursor == 3);
    CHECK(press(S3_KEY_RIGHT) && !press(S3_KEY_RIGHT) && press(S3_KEY_BACKSPACE) && !strcmp(v, "abc"));
    times(S3_KEY_LEFT, 3);
    CHECK(!press(S3_KEY_LEFT) && !press(S3_KEY_BACKSPACE) && press(OS_KEY_DELETE) && !strcmp(v, "bc"));
    /* Two bytes a letter, before the cursor and after it. */
    CHECK(press(u'Ж') && press(u'ё') && !strcmp(v, "Жёbc") && a->cursor == 4);
    CHECK(press(S3_KEY_LEFT) && a->cursor == 2 && press(OS_KEY_DELETE) && !strcmp(v, "Жbc"));
    CHECK(press(S3_KEY_BACKSPACE) && !strcmp(v, "bc") && !a->cursor);
    /* Fn and Up or Down are other fields, each with its number for the keyboard. */
    CHECK_EQ(s3_account_typing(), 1);
    CHECK(!press(S3_KEY_UP) && press(S3_KEY_DOWN) && a->selected == 1 && a->shows == EDIT);
    CHECK_EQ(s3_account_typing(), 2);
    CHECK(press(S3_KEY_UP) && a->selected == 0 && a->cursor == 2);
    /* Tab is for secrets only, and shows one until the field is left. */
    CHECK(!press(S3_KEY_TAB));
    times(S3_KEY_DOWN, 3);
    CHECK(a->field[3].marks & RULES_SECRET);
    type_in("zażółć");
    draw("masked");
    static uint16_t hidden[GFX_W * GFX_H];
    memcpy(hidden, frame, sizeof hidden);
    for (int i = 0; i < 6; ++i)
        CHECK(press(S3_KEY_BACKSPACE));
    CHECK(!*a->field[3].value);
    type_in("abcdef");
    draw(NULL);
    CHECK(!memcmp(hidden, frame, sizeof hidden)); /* Six letters look like any six. */
    CHECK(press(S3_KEY_TAB) && a->plain);
    draw("shown");
    CHECK(memcmp(hidden, frame, sizeof hidden));
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_UP) && !a->plain);
    /* A key that is let go or held does nothing twice. */
    CHECK(!event((os_key_t){.code = 'x', .kind = OS_RELEASE}));
    CHECK(!event((os_key_t){.code = S3_KEY_ENTER, .kind = OS_REPEAT}));
    CHECK(event((os_key_t){.code = 'x', .kind = OS_REPEAT}));
    CHECK(!held('x', OS_CTRL));
    /* Esc shows all fields. */
    CHECK(press(S3_KEY_ESC) && a->shows == FORM && a->selected == 3 && !s3_account_typing());
    draw(NULL);
    CHECK(!press('x'));
}

/* Esc loses nothing without a question. */
static void escape(void)
{
    opened("nami", '1');
    unsigned before = starts;
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_ESC) && app_is_back(before)); /* Nothing was typed. */
    CHECK(press('1') && press(S3_KEY_ENTER));
    fill_in("music.example.com");
    fill_in("ola");
    type_in("hunter2");
    CHECK(press(S3_KEY_ESC) && state()->shows == FORM && press(S3_KEY_ESC) && state()->dialog == DROP);
    draw("discard");
    /* The first choice goes on, and so does Esc. */
    CHECK(!s3_account_typing() && !press('x') && !press(S3_KEY_LEFT));
    CHECK(press(S3_KEY_ENTER) && !state()->dialog && !strcmp(state()->field[2].value, "hunter2"));
    CHECK(press(S3_KEY_ESC) && press(S3_KEY_ESC) && !state()->dialog && d.view == FILLING);
    before = starts;
    CHECK(press(S3_KEY_ESC) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && app_is_back(before));
    CHECK(file_is("nami.ini", NULL));
    /* G0 always leads home, and clears it all as well. */
    CHECK(press('1') && press(S3_KEY_ENTER));
    fill_in("music.example.com");
    fill_in("ola");
    type_in("hunter2");
    draw(NULL);
    const uint8_t *page = (const uint8_t *)state();
    CHECK(holds_secret(page, sizeof(account_t)));
    before = starts;
    left = 0;
    CHECK(press(GO_HOME) && d.view == HOME && left == 1 && starts == before && !holds_secret(page, OS_APP_PAGE));
    for (size_t i = 0; i < sizeof(account_t); ++i)
        if (page[i]) {
            CHECK(!page[i]);
            break;
        }
}

#define INI(name, user) "[profile]\nurl=https://" name ".example.com\nuser=" user "\npassword=hunter2\nname=" name "\n"

/* The Portal's account on the device: a secret stays, is replaced, or has
 * to be typed again, as in the browser. */
static void stored(void)
{
    opened("nami", 0);
    CHECK(portal("nami\nsave\n" INI("one", "ola") INI("two", "jan")));
    unsigned before = starts;
    CHECK(held('a', OS_FN) && state()->shows == SEVERAL && state()->accounts == 2 && !strcmp(state()->names[1], "two"));
    draw("several");
    CHECK(!holds_secret(state(), OS_APP_PAGE)); /* Not even now. */
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
    account_t *a = state();
    CHECK(a->shows == FORM && a->field[2].kept && !*a->field[2].value && !strcmp(a->field[1].value, "jan"));
    draw("stored");
    CHECK(!press('x') && press(S3_KEY_DOWN) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
    draw("stored-secret");
    /* A needed one cannot be taken away here. */
    CHECK(!press(S3_KEY_BACKSPACE) && press(S3_KEY_ENTER));
    fill_in("x"); /* The name: "twox". */
    CHECK(press(S3_KEY_ENTER) && app_is_back(before));
    CHECK(portal_shows("nami", "[profile]\nstored=1\nurl=https://one.example.com\nuser=ola\nname=one\n"
                               "[profile]\nstored=1\nurl=https://two.example.com\nuser=jan\nname=twox\n"));
    const char *text = file_of("nami.ini");
    const char *first = strstr(text, "password=hunter2");
    CHECK(first && strstr(first + 1, "password=hunter2"));

    /* Another server gets the secret only from the owner. */
    CHECK(held('a', OS_FN) && press(S3_KEY_ENTER) && press(S3_KEY_ENTER));
    type_in("/music");
    CHECK(press(S3_KEY_ESC));
    times(S3_KEY_DOWN, 4);
    CHECK(press(S3_KEY_ENTER) && state()->shows == EDIT && state()->selected == 2 &&
          state()->fault == TEXT_CARD_ACC_AGAIN && !state()->field[2].kept);
    draw("again");
    type_in("t0psecret");
    CHECK(press(S3_KEY_ESC));
    times(S3_KEY_DOWN, 2);
    before = starts;
    CHECK(press(S3_KEY_ENTER) && app_is_back(before));
    CHECK(file_is("nami.ini", "[profile]\nurl=https://one.example.com/music\nuser=ola\npassword=t0psecret\nname=one\n"
                              "[profile]\nurl=https://two.example.com\nuser=jan\nname=twox\npassword=hunter2\n"));

    /* One goes and the other stays with its secret. */
    CHECK(held('a', OS_FN) && press(S3_KEY_ENTER));
    times(S3_KEY_DOWN, 5);
    CHECK(press(S3_KEY_ENTER) && state()->dialog == GONE);
    draw("remove");
    CHECK(press(S3_KEY_ENTER) && !state()->dialog && press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER));
    CHECK(d.view == APPS);
    CHECK(portal_shows("nami", "[profile]\nstored=1\nurl=https://two.example.com\nuser=jan\nname=twox\n"));
    CHECK(strstr(file_of("nami.ini"), "password=hunter2"));
    /* And the last one takes the file along. */
    CHECK(press('2') && press(S3_KEY_ENTER) && state()->shows == FORM); /* The one that was refused. */
    times(S3_KEY_DOWN, 5);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && d.view == APPS && file_is("nami.ini", NULL));

    /* An optional secret goes with Backspace in its empty field. */
    opened("github", 0);
    CHECK(portal("github\nsave\n[profile]\nname=a\nrepo=octo/repo\ntoken=t0psecret\nactions=1\n"));
    for (int k = 0; k < 2; ++k) {
        CHECK(held('A', OS_FN | OS_SHIFT) && press(S3_KEY_ENTER) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
        CHECK(state()->field[1].kept);
        CHECK(!k || (press(S3_KEY_BACKSPACE) && !state()->field[1].kept));
        CHECK(press(S3_KEY_ESC));
        times(S3_KEY_DOWN, 3);
        CHECK(press(S3_KEY_ENTER) && d.view == APPS);
        CHECK(!!strstr(file_of("github.ini"), "token=t0psecret") == !k);
        CHECK(strstr(file_of("github.ini"), "actions=1"));
    }
}

/* The seed in slot n, from the file itself, or false without the file. */
static bool seed_of(unsigned n, uint8_t key[SSH_KEY])
{
    char file[32];
    snprintf(file, sizeof file, "/accounts/ssh%u.key", n);
    volume_private = true;
    os_file_t *f = os_open(file, OS_READ);
    bool there = f && os_read(f, key, SSH_KEY) == SSH_KEY;
    if (f)
        os_close(f);
    volume_private = false;
    s3_files_release();
    return there;
}

static bool within(const void *memory, size_t size, const void *what, size_t n)
{
    for (size_t i = 0; i + n <= size; ++i)
        if (!memcmp((const uint8_t *)memory + i, what, n))
            return true;
    return false;
}

/* An SSH host from nothing to a login with a key, which the form makes and
 * shows, and whose private half it never has. */
static void login_keys(void)
{
    uint8_t one[SSH_KEY], two[SSH_KEY], key[SSH_KEY];
    char name[80], want[400], tail[SSH_KEY_TAIL + 1];
    opened("ssh", '1');
    unsigned before = starts;
    CHECK(press(S3_KEY_ENTER));
    fill_in("shell.example.com");
    fill_in("");
    fill_in("ola");
    fill_in("");
    fill_in(fingerprint + 7);
    CHECK(state()->shows == FORM && state()->selected == 5 && !seed_of(1, one));
    draw("key-none");
    CHECK(press(S3_KEY_ENTER) && state()->shows == PUBLIC && seed_of(1, one));
    draw("key");
    ssh_key_tail(one + 32, tail);
    snprintf(name, sizeof name, "1 %s", tail);
    CHECK(!strcmp(state()->field[5].value, name) && !within(state(), OS_APP_PAGE, one, 32));
    CHECK(!press('x') && press(S3_KEY_ENTER) && state()->shows == FORM && state()->selected == 5);
    draw("key-there");
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && app_is_back(before));
    snprintf(want, sizeof want, "[profile]\nhost=shell.example.com\nport=\nuser=ola\npassword=\npin=%s\nkey=%s\n"
                                "name=shell.example.com\n", fingerprint, name);
    CHECK(file_is("ssh.ini", want) && !within(app_page, OS_APP_PAGE, one, 32));

    /* It shows again, as the same key. The usual port is no other server. */
    CHECK(held('a', OS_FN) && press(S3_KEY_ENTER) && state()->shows == FORM && press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
    fill_in("22");
    CHECK(press(S3_KEY_ESC));
    times(S3_KEY_DOWN, 3);
    CHECK(press(S3_KEY_ENTER) && state()->shows == PUBLIC && press(S3_KEY_ESC) && !strcmp(state()->field[5].value, name));
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && seed_of(1, key) && !memcmp(key, one, SSH_KEY));

    /* A second host has a key of its own, and keeps it when the first goes. */
    CHECK(held('a', OS_FN) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
    fill_in("two.example.com");
    fill_in("");
    fill_in("jan");
    fill_in("");
    fill_in(fingerprint + 7);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_ENTER));
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && seed_of(2, two) && memcmp(one, two, 32));
    CHECK(held('a', OS_FN) && press(S3_KEY_ENTER));
    times(S3_KEY_DOWN, 8);
    CHECK(press(S3_KEY_ENTER) && state()->dialog == GONE && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && d.view == APPS);
    CHECK(!seed_of(1, key) && seed_of(2, key) && !memcmp(key, two, SSH_KEY));
    ssh_key_tail(two + 32, tail);
    snprintf(name, sizeof name, "\nkey=2 %s\n", tail);
    CHECK(strstr(file_of("ssh.ini"), name) && strstr(file_of("ssh.ini"), "host=two.example.com"));

    /* A new address, a new port and then a new pin alone: the same server,
     * and the same key. */
    static const struct {
        int row, wipe;
        const char *text, *saved;
    } same[] = {{0, 0, ".org", "\nhost=two.example.com.org\n"}, {1, 0, "2222", "\nport=2222\n"},
                {4, 1, "R", "\npin=SHA256:abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPR\n"}};
    for (unsigned i = 0; i < sizeof same / sizeof *same; ++i) {
        CHECK(held('a', OS_FN) && press(S3_KEY_ENTER));
        times(S3_KEY_DOWN, same[i].row);
        CHECK(press(S3_KEY_ENTER));
        times(S3_KEY_BACKSPACE, same[i].wipe);
        type_in(same[i].text);
        CHECK(press(S3_KEY_ESC));
        times(S3_KEY_DOWN, 7 - same[i].row);
        CHECK(press(S3_KEY_ENTER) && d.view == APPS);
        CHECK(strstr(file_of("ssh.ini"), same[i].saved) && strstr(file_of("ssh.ini"), name));
        CHECK(seed_of(2, key) && !memcmp(key, two, SSH_KEY));
    }

    /* Both at once is another server: the key goes, and nothing is saved
     * without a new login. The address may be the host or the port. */
    for (int row = 0; row < 2; ++row) {
        CHECK(held('a', OS_FN) && press(S3_KEY_ENTER));
        times(S3_KEY_DOWN, row);
        CHECK(press(S3_KEY_ENTER));
        type_in(row ? "1" : ".net");
        CHECK(press(S3_KEY_ESC));
        times(S3_KEY_DOWN, 4 - row);
        CHECK(press(S3_KEY_ENTER) && press(S3_KEY_BACKSPACE));
        type_in("S");
        CHECK(press(S3_KEY_ESC));
        times(S3_KEY_DOWN, 3);
        if (row)
            break;
        CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && press(S3_KEY_ENTER) && !*state()->field[5].value);
        CHECK(press(S3_KEY_ESC) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && press(S3_KEY_ESC) && d.view == APPS);
        CHECK(seed_of(2, key) && strstr(file_of("ssh.ini"), name));
    }
    CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && state()->title == TEXT_CARD_ACC_AGAIN_KEY);
    draw("key-again");
    CHECK(press(S3_KEY_ENTER) && state()->shows == FORM && state()->selected == 5 && !*state()->field[5].value);
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && state()->shows == EDIT && state()->fault == TEXT_CARD_ACC_EITHER);
    CHECK(seed_of(2, key) && press(S3_KEY_ESC));
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_ENTER));
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && !seed_of(2, key) && seed_of(1, one));
    CHECK(strstr(file_of("ssh.ini"), "port=22221\n"));

    /* Taken away in the form, for a password. The next look has no file. */
    CHECK(held('a', OS_FN) && press(S3_KEY_ENTER));
    times(S3_KEY_DOWN, 5);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_BACKSPACE) && !*state()->field[5].value && seed_of(1, key));
    CHECK(press(S3_KEY_UP) && press(S3_KEY_UP) && press(S3_KEY_ENTER));
    type_in("hunter2");
    CHECK(press(S3_KEY_ESC));
    times(S3_KEY_DOWN, 4);
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && !seed_of(1, key));

    /* One that is made and not saved goes with the next form. */
    CHECK(held('a', OS_FN) && press(S3_KEY_ENTER));
    times(S3_KEY_DOWN, 5);
    CHECK(press(S3_KEY_ENTER) && seed_of(1, key) && press(S3_KEY_ESC) && press(S3_KEY_ESC) && state()->dialog == DROP);
    CHECK(press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && press(S3_KEY_ESC) && d.view == APPS && seed_of(1, key) && !strstr(file_of("ssh.ini"), "key=1"));
    CHECK(held('a', OS_FN) && press(S3_KEY_ENTER) && !seed_of(1, key));
    /* No card, no key. */
    times(S3_KEY_DOWN, 5);
    s3_files_release();
    model.disconnected = true;
    CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && state()->title == TEXT_CARD_ACC_NO_CARD);
    CHECK(press(S3_KEY_ENTER) && state()->shows == FORM && !*state()->field[5].value);
    model.disconnected = false;
    CHECK(press(GO_HOME));
}

#define PEM(kind, text) "-----BEGIN " kind "-----\n" text "\n-----END " kind "-----\n"

/* Docker's files go with the profile that they belong to, also when it goes
 * here and not in the browser. */
static void certificates(void)
{
    opened("docker", 0);
    CHECK(portal("docker\nsave\n[profile]\nhost=a.example.com\nname=a\n[profile]\nhost=b.example.com\nname=b\n"
                 "[profile]\nhost=c.example.com\nname=c\n"));
    CHECK(portal("docker\nkey\n1 ca\n" PEM("CERTIFICATE", "QUFB")) && portal("docker\nkey\n1 key\n" PEM("PRIVATE KEY", "QUFB")));
    CHECK(portal("docker\nkey\n2 ca\n" PEM("CERTIFICATE", "QkJC")) && portal("docker\nkey\n2 key\n" PEM("PRIVATE KEY", "QkJC")));
    CHECK(portal("docker\nkey\n3 ca\n" PEM("CERTIFICATE", "Q0ND")) && portal("docker\nkey\n3 crt\n" PEM("CERTIFICATE", "Q0ND")));
    CHECK(press('1') && held('a', OS_FN) && state()->shows == SEVERAL && press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
    CHECK(!strcmp(state()->field[0].value, "b.example.com"));
    /* What was typed into the form that goes is of no matter. */
    CHECK(press(S3_KEY_ENTER));
    type_in("x");
    CHECK(press(S3_KEY_ESC));
    times(S3_KEY_DOWN, 5);
    CHECK(press(S3_KEY_ENTER) && state()->dialog == GONE && press(S3_KEY_RIGHT));
    /* It cannot be saved: everything stays. */
    model.reject_write = true;
    CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && state()->title == TEXT_CARD_ACC_UNSAVED);
    model.reject_write = model.fault = false;
    CHECK(portal_shows("docker", "[profile]\nhost=a.example.com\nname=a\n[profile]\nhost=b.example.com\nname=b\n"
                                 "[profile]\nhost=c.example.com\nname=c\n"));
    CHECK(file_is("dock2.key", PEM("PRIVATE KEY", "QkJC")));
    CHECK(press(S3_KEY_ESC) && press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && d.view == APPS);
    CHECK(portal_shows("docker", "[profile]\nhost=a.example.com\nname=a\n[profile]\nhost=c.example.com\nname=c\n"));
    CHECK(file_is("dock1.ca", PEM("CERTIFICATE", "QUFB")) && file_is("dock1.key", PEM("PRIVATE KEY", "QUFB")));
    CHECK(file_is("dock2.ca", PEM("CERTIFICATE", "Q0ND")) && file_is("dock2.crt", PEM("CERTIFICATE", "Q0ND")));
    CHECK(file_is("dock2.key", NULL) && file_is("dock3.ca", NULL) && file_is("dock3.crt", NULL));
    const char *keys = portal("docker\nkeys\n");
    CHECK(keys && !strncmp(keys, "{\"keys\":[{\"ca\":true,\"crt\":false,\"key\":true},{\"ca\":true,\"crt\":true,\"key\":false},"
                                 "{\"ca\":false,", 90));
}

/* Somebody else changes the file while the form is open. */
static void meanwhile(void)
{
    opened("nami", 0);
    CHECK(portal("nami\nsave\n" INI("one", "ola")));
    CHECK(press('3') && state()->shows == EDIT && state()->fresh && state()->account == 1);
    fill_in("two.example.com");
    fill_in("jan");
    fill_in("hunter2");
    fill_in("");
    CHECK(portal("nami\nsave\n" INI("three", "ola")));
    CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && state()->body == TEXT_CARD_ACC_MOVED_BODY);
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && portal_shows("nami",
          "[profile]\nstored=1\nurl=https://three.example.com\nuser=ola\nname=three\n"));

    /* Without a secret in it only the form itself notices. */
    opened("news", 0);
    CHECK(portal("news\nsave\n[profile]\nname=one\nurl=https://one.example.com/feed\n"));
    CHECK(press('3') && state()->shows == EDIT && state()->fresh && state()->account == 1);
    fill_in("two.example.com/feed");
    fill_in("");
    CHECK(portal("news\nsave\n[profile]\nname=three\nurl=https://three.example.com/feed\n"));
    CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && state()->body == TEXT_CARD_ACC_MOVED_BODY);
    CHECK(press(S3_KEY_ENTER) && portal_shows("news", "[profile]\nname=three\nurl=https://three.example.com/feed\n"));
}

static void type_nami(void)
{
    fill_in("music.example.com");
    fill_in("ola");
    fill_in("hunter2");
    fill_in("");
}

static void cards(void)
{
    /* None: said before anything is typed, and the app is back. */
    opened("nami", '1');
    model.disconnected = true;
    unsigned before = starts;
    CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && state()->title == TEXT_CARD_ACC_NO_CARD);
    draw("no-card");
    CHECK(press(S3_KEY_ENTER) && app_is_back(before));
    /* Pulled while typing: what was typed waits for the card. */
    model.disconnected = false;
    CHECK(press('1') && press(S3_KEY_ENTER));
    type_nami();
    model.disconnected = true;
    CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && state()->title == TEXT_CARD_ACC_NO_CARD);
    CHECK(press(S3_KEY_ENTER) && !strcmp(state()->field[2].value, "hunter2"));
    model.disconnected = false;
    model.powered = true;
    before = starts;
    CHECK(press(S3_KEY_ENTER) && app_is_back(before) && file_of("nami.ini"));

    /* A card that takes no writes, as a full or a locked one. */
    opened("nami", '1');
    CHECK(press(S3_KEY_ENTER));
    type_nami();
    model.reject_write = true;
    CHECK(press(S3_KEY_ENTER) && state()->dialog == TELL && state()->title == TEXT_CARD_ACC_UNSAVED);
    draw("unsaved");
    CHECK(press(S3_KEY_ESC) && d.view == FILLING && !strcmp(state()->field[2].value, "hunter2"));
    model.reject_write = false;
    model.fault = false;
    before = starts;
    CHECK(press(S3_KEY_ENTER) && app_is_back(before) && file_of("nami.ini"));

    /* A file that nobody can read is replaced, or taken away. */
    for (int k = 0; k < 2; ++k) {
        opened("nami", 0);
        CHECK(profile_store("nami", "[profile]\nwhat=is this\n"));
        s3_files_release();
        CHECK(!portal("nami\nsettings\n") && portal_error == OS_UNCONFIGURED);
        CHECK(press('1') && press(S3_KEY_ENTER) && state()->dialog == TELL && state()->title == TEXT_CARD_ACC_BROKEN);
        draw("broken");
        CHECK(press(S3_KEY_ENTER) && state()->shows == EDIT);
        if (k) {
            type_nami();
            CHECK(press(S3_KEY_ENTER) && d.view == APPS && strstr(file_of("nami.ini"), "user=ola"));
        } else {
            CHECK(press('x') && press(S3_KEY_ESC));
            times(S3_KEY_DOWN, 5);
            CHECK(press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && d.view == APPS);
            CHECK(file_is("nami.ini", NULL));
        }
    }
}

#define ACCOUNT "fserver\0ftoken*\0flogs?!\0fnote?\0Hapi.example.com\0H{server}\0aX-Key: {token}\0"

/* An app with fields of its own, through the same form. */
static void sections(void)
{
    char digest[RULES_DIGEST + 1], text[SETTINGS_BODY];
    fresh();
    pack(0, "prices", ACCOUNT, sizeof ACCOUNT);
    access_digest(packs[0].section, rules_section(packs[0].section, sizeof packs[0].section), digest);
    CHECK_EQ(s3_app_open(0, d.now), S3_APPS_READY);
    d.view = APPS;
    unsigned before = starts;
    CHECK(press('1') && press(S3_KEY_ENTER) && state()->shows == EDIT && state()->fields == 4);
    draw("own-field");
    fill_in("https://nas.example.org/");
    draw("own-secret");
    fill_in("t0psecret");
    CHECK(state()->shows == FORM && press(S3_KEY_ENTER));
    draw("own");
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && app_is_back(before));
    /* Saved, and the owner's word on the servers is still to be given. */
    CHECK(file_is("prices.net", "server=nas.example.org\ntoken*=t0psecret\nlogs=1\n"));
    const char *shows = portal("prices\naccess");
    CHECK(shows && strstr(shows, "\"state\":\"new\"") && strstr(shows, "\"server\":\"nas.example.org\"") &&
          strstr(shows, "\"stored\":[\"token\"]") && !strstr(shows, "t0psecret"));
    /* The Portal's word and the Portal's change. */
    snprintf(text, sizeof text, "prices\nagree\n%s\nserver=nas.example.org\nlogs=0\nnote=mine", digest);
    CHECK(portal(text));
    CHECK(held('a', OS_FN) && state()->shows == FORM && state()->field[1].kept && !*state()->field[1].value &&
          !strcmp(state()->field[3].value, "mine"));
    CHECK(!holds_secret(state(), OS_APP_PAGE));
    times(S3_KEY_DOWN, 3);
    CHECK(press(S3_KEY_ENTER));
    fill_in("!");
    CHECK(press(S3_KEY_ENTER) && d.view == APPS);
    snprintf(text, sizeof text, "agreed %s\nserver=nas.example.org\ntoken*=t0psecret\nlogs=0\nnote=mine!\n", digest);
    CHECK(file_is("prices.net", text));
    /* A stored secret does not go to another server. */
    CHECK(held('a', OS_FN) && press(S3_KEY_ENTER));
    type_in(".pl");
    CHECK(press(S3_KEY_ESC));
    times(S3_KEY_DOWN, 4);
    CHECK(press(S3_KEY_ENTER) && state()->selected == 1 && state()->fault == TEXT_CARD_ACC_AGAIN);
    CHECK(press(S3_KEY_ESC) && press(S3_KEY_UP) && press(S3_KEY_ENTER));
    type_in("/a");
    CHECK(press(S3_KEY_ENTER));
    fill_in("t0psecret");
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && state()->selected == 0 && state()->fault == TEXT_CARD_ACC_BAD_HOST);
    CHECK(press(GO_HOME) && d.view == HOME);
    CHECK(file_is("prices.net", text));
    /* Removed, and with it the word. */
    CHECK_EQ(s3_app_open(0, d.now), S3_APPS_READY);
    d.view = APPS;
    CHECK(held('a', OS_FN));
    times(S3_KEY_DOWN, 5);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && d.view == APPS && file_is("prices.net", NULL));
}

/* What the app sees of it all, and what it can ask for. */
static void apart(void)
{
    opened("nami", 0);
    /* No page without a reason, and its keys are its own. */
    unsigned before = app_keys;
    CHECK(press(S3_KEY_ENTER) && press('a') && press(S3_KEY_ESC) && app_keys == before + 3 && d.view == APPS);
    gfx_surface_t s;
    static _Alignas(16) uint16_t pane[GFX_W * GFX_ROWS];
    gfx_surface_init(&s, pane, GFX_W, GFX_ROWS, GFX_RGB565);
    s3_app_draw(&s, d.now, NULL);
    uint16_t plain = pane[0];
    CHECK(plain);
    for (int says = '1'; says <= '2'; ++says) {
        CHECK(press(says));
        s3_app_draw(&s, d.now, NULL);
        CHECK(!pane[0]);
        for (int i = 0; i < GFX_W * GFX_H; ++i)
            frame[i] = pane[i];
        picture(says == '1' ? "none" : "refused");
        /* The page is the system's, and so are the keys. */
        before = app_keys;
        CHECK(!press('x') && !event((os_key_t){.code = 'x', .kind = OS_RELEASE}) && app_keys == before);
        CHECK(press(S3_KEY_ESC) && app_keys == before && !s3_app_account_says());
        s3_app_draw(&s, d.now, NULL);
        CHECK_EQ(pane[0], plain);
        CHECK(press('x') && app_keys == before + 1);
    }
    /* Not by itself, only as it handles a key. */
    CHECK(!s3_app_account_ask() && !s3_app_account_says());
    before = app_keys;
    CHECK(press('3') && d.view == FILLING && app_keys == before + 1 && state()->shows == EDIT);
    type_in("hunter2");
    CHECK(app_keys == before + 1 && last_key == '3');
    CHECK(!s3_app_account_ask());
    CHECK(press(GO_HOME));
    /* An app without an account has neither the key nor the form. */
    opened("clock", 0);
    before = app_keys;
    CHECK(held('a', OS_FN) && last_key == 'a' && app_keys == before + 1 && d.view == APPS);
    CHECK(press('3') && d.view == APPS && !s3_app_account_says());
    /* Nor one whose servers are fixed. */
    fresh();
    pack(0, "weather", "hapi.example.com\0", sizeof "hapi.example.com\0");
    CHECK(!s3_app_open(0, d.now) && !s3_app_account_has());
    /* What one said is not the next one's. */
    s3_app_account(S3_APP_ACCOUNT_MISSING);
    s3_app_close();
    CHECK(!s3_app_account_says());
    s3_app_account(S3_APP_ACCOUNT_MISSING);
    CHECK(!s3_app_account_says());
}

static void from_settings(void)
{
    fresh();
    CHECK(s3_account_list(&d) && d.view == FILLING && !state()->apps);
    draw("list-empty");
    CHECK(!press(S3_KEY_ENTER) && !press(S3_KEY_DOWN));
    left = 0;
    CHECK(press(S3_KEY_ESC) && d.view == HOME && !left);

    static const char *const ids[] = {"ssh", "nami", "clock", "mail", "news", "foreign"};
    for (int i = 0; i < 6; ++i)
        pack(i, ids[i], "", 1);
    pack(6, "weather", "hapi.example.com\0", sizeof "hapi.example.com\0");
    pack(5, "docker", "", 1)->genuine = false;
    pack(7, "prices", ACCOUNT, sizeof ACCOUNT);
    CHECK(portal("news\nsave\n[profile]\nname=World\nurl=https://example.com/feed.xml\n"));
    CHECK(s3_account_list(&d) && state()->apps == 5);
    static const int order[] = {3, 1, 4, 7, 0};
    for (int i = 0; i < 5; ++i)
        CHECK(state()->listed[i] == &packs[order[i]].package && state()->has[i] == (i == 2));
    draw("list");
    /* A new account of one, and back on its row. */
    unsigned before = starts;
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && state()->shows == EDIT);
    draw("new");
    type_nami();
    draw("filled");
    CHECK(press(S3_KEY_ENTER) && d.view == FILLING && state()->shows == LIST && state()->selected == 1 && state()->has[1]);
    CHECK(starts == before && !holds_secret(state(), OS_APP_PAGE));
    /* Another feed, and every step back. */
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && state()->shows == SEVERAL && press(S3_KEY_DOWN) &&
          press(S3_KEY_ENTER) && state()->shows == EDIT);
    CHECK(press(S3_KEY_ESC) && state()->shows == SEVERAL && press(S3_KEY_ESC) && state()->shows == LIST &&
          state()->selected == 2);
    /* The last row and the way down to it. */
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_DOWN) && !press(S3_KEY_DOWN) && state()->top == 1);
    CHECK(press(S3_KEY_ENTER));
    draw("ssh");
    CHECK(press(GO_HOME) && d.view == HOME);

    /* Without a card nothing is claimed about any. */
    model.disconnected = true;
    CHECK(s3_account_list(&d) && state()->dialog == TELL && state()->quiet && press(S3_KEY_ENTER));
    CHECK(state()->shows == LIST && press(S3_KEY_ENTER) && state()->dialog == TELL && press(S3_KEY_ESC) &&
          state()->shows == LIST && press(S3_KEY_ESC) && d.view == HOME);
    model.disconnected = false;

    /* Not while the card is lent or an app is open. */
    s3_files_release();
    CHECK(blocks_lend(true) && !s3_account_list(&d) && blocks_lend(false));
    CHECK(!s3_app_open(0, d.now) && !s3_account_list(&d));
    s3_app_close();
}

/* An app from outside that the owner allowed has its account like any other,
 * and one that is not allowed has none. */
static void outsiders(void)
{
    fresh();
    pack(0, "tetris", ACCOUNT, sizeof ACCOUNT)->genuine = false;
    pack(1, "stranger", ACCOUNT, sizeof ACCOUNT)->genuine = false;
    pack(2, "prices", ACCOUNT, sizeof ACCOUNT);
    pack(3, "chess", "hapi.example.com\0", sizeof "hapi.example.com\0")->genuine = false;
    packs[0].permitted = packs[3].permitted = true;
    CHECK(s3_account_list(&d) && state()->apps == 2);
    CHECK(state()->listed[0] == &packs[2].package && state()->listed[1] == &packs[0].package);
    /* From its row, */
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && state()->shows == EDIT);
    fill_in("nas.example.org");
    fill_in("t0psecret");
    times(S3_KEY_DOWN, 2);
    CHECK(press(S3_KEY_ENTER) && state()->shows == LIST && state()->has[1] && press(S3_KEY_ESC));
    CHECK(file_is("tetris.net", "server=nas.example.org\ntoken*=t0psecret\nlogs=0\n"));
    const char *shows = portal("tetris\naccess");
    CHECK(shows && strstr(shows, "\"state\":\"new\""));
    CHECK(!portal("stranger\naccess"));
    /* from the app itself, */
    unsigned before = starts;
    CHECK(!s3_app_open(0, d.now));
    d.view = APPS;
    CHECK(held('a', OS_FN) && d.view == FILLING && state()->field[1].kept && press(S3_KEY_ESC) && d.view == APPS);
    CHECK_EQ(starts, before + 2);
    /* but not once its permit is gone. */
    packs[0].permitted = false;
    CHECK(held('a', OS_FN) && d.view == HOME && !*s3_app_id());
    CHECK(s3_account_list(&d) && state()->apps == 1 && press(S3_KEY_ESC) && !portal("tetris\naccess"));
}

/* After the page that lets an app connect. */
static void after_consent(void)
{
    fresh();
    pack(0, "prices", ACCOUNT, sizeof ACCOUNT);
    unsigned before = starts;
    s3_account_first(&d, &packs[0].package);
    CHECK(d.view == FILLING && state()->shows == EDIT && !*s3_app_id());
    CHECK(press(S3_KEY_ESC) && app_is_back(before));
}

static int wide(const gfx_font_t *font, text_t t)
{
    return gfx_text_width(font, s3_text(t), strlen(s3_text(t)), 0);
}

/* Every text in its place, and the pictures again in Polish. */
static void words(void)
{
    static const uint16_t line[] = {
        TEXT_CARD_ACC_NEED, TEXT_CARD_ACC_AGAIN, TEXT_CARD_ACC_BAD, TEXT_CARD_ACC_BAD_URL, TEXT_CARD_ACC_BAD_HOST,
        TEXT_CARD_ACC_BAD_PORT, TEXT_CARD_ACC_BAD_REPO, TEXT_CARD_ACC_BAD_PIN, TEXT_CARD_ACC_PLAIN, TEXT_CARD_ACC_SHOW,
        TEXT_CARD_ACC_HIDE, TEXT_CARD_ACC_NEXT, TEXT_CARD_ACC_ABOUT_DOCKER, TEXT_CARD_ACC_ABOUT_IMAP,
        TEXT_CARD_ACC_ABOUT_SMTP, TEXT_CARD_ACC_ABOUT_PIN, TEXT_CARD_ACC_ABOUT_NAME, TEXT_CARD_ACC_EMPTY,
        TEXT_CARD_ACC_KEPT, TEXT_CARD_ACC_EITHER, TEXT_CARD_ACC_PUBLIC_LINE, TEXT_CARD_ACC_PUBLIC_KEYS,
    };
    for (size_t i = 0; i < sizeof line / sizeof *line; ++i)
        if (wide(UI_FONT_VALUE, (text_t)line[i]) > 216) {
            printf("Too wide: %s\n", s3_text((text_t)line[i]));
            ++test_failures;
        }
    CHECK(wide(UI_FONT_APP, TEXT_CARD_ACC_OPTIONAL) <= 181);
    CHECK(wide(UI_FONT_TITLE, TEXT_CARD_ACC_TITLE) <= 180);
    CHECK(wide(UI_FONT_VALUE, TEXT_CARD_ACC_SET) <= 100 && wide(UI_FONT_VALUE, TEXT_CARD_ACC_UNSET) <= 100 &&
          wide(UI_FONT_VALUE, TEXT_CARD_ACC_STORED) <= 100 && wide(UI_FONT_VALUE, TEXT_CARD_ACC_OPTIONAL) <= 100 &&
          wide(UI_FONT_VALUE, TEXT_CARD_ACC_MAKE) <= 100 && wide(UI_FONT_VALUE, TEXT_CARD_ACC_SEE) <= 100);
    CHECK(wide(UI_FONT_APP, TEXT_CARD_ACC_AGAIN_KEY) <= 208 && wide(UI_FONT_TITLE, TEXT_CARD_ACC_PUBLIC) <= 180);
    CHECK(wide(UI_FONT_APP, TEXT_CARD_ACC_NO_CARD) <= 208 && wide(UI_FONT_APP, TEXT_CARD_ACC_BROKEN) <= 208 &&
          wide(UI_FONT_APP, TEXT_CARD_ACC_DROP) <= 208 && wide(UI_FONT_APP, TEXT_CARD_ACC_GONE) <= 208);
    for (int t = TEXT_CARD_ACC_NAME; t <= TEXT_CARD_ACC_SSH_KEY; ++t) {
        bool toggle = t == TEXT_CARD_ACC_SEND || t == TEXT_CARD_ACC_ACTIONS || t == TEXT_CARD_ACC_CONTROL ||
                      t == TEXT_CARD_ACC_UPLOAD || t == TEXT_CARD_ACC_IMPLICIT;
        if (wide(toggle ? UI_FONT_ROW_FOCUS : UI_FONT_TITLE, (text_t)t) > (toggle ? 175 : 180)) {
            printf("Too wide: %s\n", s3_text((text_t)t));
            ++test_failures;
        }
        /* Beside the longest value of a row (list.c). */
        if (!toggle && wide(UI_FONT_ROW_FOCUS, (text_t)t) > 103) {
            printf("Too wide in a row: %s %d\n", s3_text((text_t)t), wide(UI_FONT_ROW_FOCUS, (text_t)t));
            ++test_failures;
        }
    }
}

int main(void)
{
    CHECK(sizeof(account_t) <= OS_APP_PAGE - S3_APPS_STATE);
    for (int i = 0; i < TEXT_LANGUAGES; ++i) {
        words();
        services();
        wrong_values();
        limits();
        typing();
        escape();
        stored();
        login_keys();
        certificates();
        meanwhile();
        cards();
        sections();
        apart();
        from_settings();
        outsiders();
        after_consent();
        fresh();
        CHECK(s3_adjust(PREF_LANGUAGE, 1));
    }
    TEST_END();
}
