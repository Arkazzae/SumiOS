/* The page before an app that declares hosts, on the FAT fixture: when it
 * comes, what it marks, that nothing but Enter agrees, and that no card and
 * no failure takes away what the owner typed. The library and the app host
 * are stand-ins. tests/consent_preview.h has the desktop around it. */
#include "../consent.c"
#include "files_disk.h"
#include "test.h"
#include "../card/volume.h"

static struct {
    _Alignas(16) os_package_t package;
    char section[RULES_SECTION + 8];
} pack;
static const os_app_t app;
static _Alignas(16) uint8_t lent[32768];
static bool lend = true;
static unsigned runs;
static int answer = S3_APPS_READY; /* Of the start. */
static desktop_t d;
static uint16_t frame[2][GFX_W * GFX_H];

uint8_t *s3_app_staging(unsigned size)
{
    return lend && size <= sizeof lent ? lent : NULL;
}

int s3_app_run(const os_app_t *started, const os_package_t *package, bool official, int64_t now)
{
    CHECK(started == &app && package == &pack.package && !official && now == d.now);
    memset(lent, 0xa5, sizeof lent); /* The app has the page, or the arena. */
    ++runs;
    return answer;
}

bool s3_launched(desktop_t *desktop, int got)
{
    CHECK(desktop == &d && got == answer);
    d.view = got == S3_APPS_READY ? APPS : got == S3_APPS_WAIT ? OPENING : HOME;
    return true;
}

const char *s3_apps_network(const os_package_t *package, size_t *size)
{
    *size = sizeof pack.section;
    return package->network ? pack.section : NULL;
}

/* Not an official app, so that every one is asked about here. test_hosts.c
 * has the others and the list. */
bool s3_apps_genuine(const os_package_t *package)
{
    return package != &pack.package;
}

bool s3_apps_may(const os_package_t *package)
{
    (void)package;
    return false;
}

const os_package_t *s3_apps_next(unsigned *at)
{
    (void)at;
    return NULL;
}

void s3_home_leave(void) {}

/* The form of the account comes instead of the app (test_accounts.c). */
static int forms;
void s3_account_first(desktop_t *desktop, const os_package_t *package)
{
    CHECK(desktop == &d && package == &pack.package);
    ++forms;
    d.view = FILLING;
}

void s3_prepare_scene(const gfx_scene_t *scene) { (void)scene; }

bool os_time(os_time_t *time)
{
    *time = (os_time_t){.year = 2026, .month = 12, .day = 22, .hour = 12};
    return true;
}

bool direct_app(const char *id);
bool direct_app(const char *id)
{
    return !strcmp(id, "news");
}

/* ---- Help ---- */

#define DECLARE(text) declare(text, sizeof(text))
static void declare(const char *section, size_t size)
{
    memset(&pack, 0, sizeof pack);
    strcpy(pack.package.id, "prices");
    strcpy(pack.package.name, "Prices");
    pack.package.header = sizeof pack.package;
    pack.package.network = 1;
    memcpy(pack.section, section, size);
}

static page_t *shown(void)
{
    return (page_t *)(void *)lent;
}

/* As s3_launch: the page or the app. */
static bool opened(void)
{
    memset(lent, 0x5a, sizeof lent);
    d.view = HOME;
    runs = 0;
    bool official = true;
    if (s3_consent_due(&app, &pack.package, &official, d.now))
        d.view = ASKING;
    else
        d.view = APPS;
    CHECK(!official);
    d.now += 1000000;
    return d.view == APPS;
}

static bool key_kind(int code, os_key_kind_t kind)
{
    return s3_consent_key(&d, &(os_key_t){.code = (uint16_t)code, .kind = kind});
}

static bool press(int code)
{
    d.now += 1000000;
    return key_kind(code, OS_PRESS);
}

static bool started(void)
{
    bool ran = d.view == APPS && runs == 1;
    runs = 0;
    return ran;
}

static bool formed(void)
{
    bool did = d.view == FILLING && forms == 1 && !runs;
    forms = 0;
    return did;
}

static int account(char *text)
{
    int n = access_load("prices", text, RULES_ACCOUNT);
    s3_files_release();
    return n;
}

static bool agreed(void)
{
    char text[RULES_ACCOUNT], digest[RULES_DIGEST + 1];
    access_digest(pack.section, rules_section(pack.section, sizeof pack.section), digest);
    return account(text) > 0 && rules_agreed(text, digest);
}

static void draw(int i)
{
    gfx_surface_t s;
    gfx_surface_init(&s, frame[i], GFX_W, GFX_H, GFX_RGB565);
    s3_consent_draw(&s);
    /* Everything keeps the margins of the other screens. */
    for (int y = 0; y < GFX_H; ++y)
        for (int x = 0; x < GFX_W; ++x)
            if (frame[i][y * GFX_W + x] && (x < LEFT - 1 || x > RIGHT || y < 5)) {
                printf("Ink at (%d, %d) in state %d\n", x, y, shown()->state);
                ++test_failures;
                return;
            }
}

static bool host(unsigned i, const char *text, uint8_t mark)
{
    const page_t *c = shown();
    if (i < c->hosts && !strcmp(c->host[i], text) && c->mark[i] == mark)
        return true;
    printf("Host %u of %u: %s, %u\n", i, c->hosts, i < c->hosts ? c->host[i] : "-", i < c->hosts ? c->mark[i] : 0);
    return false;
}

/* ---- The cases ---- */

#define PLAIN "hapi.example.com\0hcdn.example.com\0"

static void first(bool wide)
{
    files_fixture(wide);
    /* Nothing declared, or nothing that os_http would take. */
    DECLARE(PLAIN);
    pack.package.network = 0;
    CHECK(opened());
    DECLARE("h192.0.2.1\0");
    CHECK(opened());
    /* Without the page there is no question, and no word either. */
    DECLARE(PLAIN);
    lend = false;
    CHECK(opened());
    lend = true;

    CHECK(!opened() && shown()->state == FIRST && shown()->hosts == 2 && !shown()->account);
    CHECK(host(0, "hapi.example.com", 0) && host(1, "hcdn.example.com", 0));
    draw(0);
    /* Two hosts do not scroll, and other keys do nothing. */
    CHECK(!press(S3_KEY_UP) && !press(S3_KEY_DOWN) && !press(S3_KEY_LEFT) && !press(S3_KEY_RIGHT));
    CHECK(!press('y') && !press(' ') && !press(S3_KEY_TAB) && d.view == ASKING && !runs);
    /* Not an Enter that is still held or was for the launcher. */
    CHECK(!key_kind(S3_KEY_ENTER, OS_REPEAT) && !key_kind(S3_KEY_ENTER, OS_RELEASE));
    CHECK(!key_kind(S3_KEY_ESC, OS_REPEAT) && !key_kind(S3_KEY_ESC, OS_RELEASE));
    CHECK(!opened());
    d.now -= 1000000;
    CHECK(!key_kind(S3_KEY_ENTER, OS_PRESS));
    d.now += HOLD - 1;
    CHECK(!key_kind(S3_KEY_ENTER, OS_PRESS) && d.view == ASKING && !runs && !agreed());

    /* Home without the app, and Esc with it: no word, and the page again. */
    CHECK(press(GO_HOME) && d.view == HOME && !runs && !agreed());
    CHECK(!opened() && press(S3_KEY_ESC) && started() && !agreed());
    char text[RULES_ACCOUNT];
    CHECK_EQ(account(text), -1);
    CHECK(!opened() && shown()->state == FIRST);

    CHECK(press(S3_KEY_ENTER) && started() && agreed());
    CHECK(opened() && opened());
    /* The word is for this app only. */
    strcpy(pack.package.id, "other");
    CHECK(!opened());
    strcpy(pack.package.id, "prices");
    CHECK(opened());
    CHECK(!model.started && !model.fault);
}

/* A new version of the app: what it marks, and first in the list. */
static void changed(bool wide)
{
    files_fixture(wide);
#define ACCOUNT "fserver\0fuser?\0fall!\0ftoken*\0"
    DECLARE(ACCOUNT "H{server}\0hcdn.example.com\0aX-Key: {token}\0");
    CHECK(access_store("prices", "server=nas.example.org\ntoken*=t0psecret\n"));
    CHECK(!opened() && shown()->state == FIRST && !shown()->account);
    CHECK(host(0, "H{server}", 0) && host(1, "hcdn.example.com", 0));
    /* Nothing of the account stays in the page. */
    for (size_t i = 0; i + 9 <= sizeof lent; ++i)
        CHECK(memcmp(lent + i, "t0psecret", 9) && memcmp(lent + i, "nas.examp", 9));
    CHECK(press(S3_KEY_ENTER) && started() && agreed() && opened());
    for (size_t i = 0; i + 9 <= sizeof lent; ++i)
        CHECK(memcmp(lent + i, "t0psecret", 9));

    DECLARE(ACCOUNT "H{server}\0hcdn.example.com\0hads.example.net\0Hid.example.net\0aX-Key: {token}\0");
    CHECK(!opened() && shown()->state == CHANGED && shown()->hosts == 4 && !shown()->account);
    CHECK(host(0, "hads.example.net", NEW_HOST) && host(1, "Hid.example.net", NEW_HOST | NEW_ACCOUNT) &&
          host(2, "H{server}", 0) && host(3, "hcdn.example.com", 0));
    draw(0);
    /* Opened without the new word, the old one stays, and so do the marks. */
    CHECK(press(S3_KEY_ESC) && started() && !agreed());
    CHECK(!opened() && host(0, "hads.example.net", NEW_HOST));
    CHECK(press(S3_KEY_ENTER) && started() && agreed() && opened());
    char text[RULES_ACCOUNT];
    CHECK(account(text) > 0 && strstr(text, "\nserver=nas.example.org\ntoken*=t0psecret\n"));

    /* The account goes to a host that did not get it. */
    DECLARE(ACCOUNT "H{server}\0Hcdn.example.com\0hads.example.net\0Hid.example.net\0aX-Key: {token}\0");
    CHECK(!opened() && host(0, "Hcdn.example.com", NEW_ACCOUNT) && host(1, "H{server}", 0));
    draw(0);
    CHECK(press(S3_KEY_ENTER) && started());
    /* The header itself: wherever it goes. */
    DECLARE(ACCOUNT "H{server}\0Hcdn.example.com\0hads.example.net\0aX-Key: {user}{token}\0");
    CHECK(!opened() && host(0, "H{server}", NEW_ACCOUNT) && host(1, "Hcdn.example.com", NEW_ACCOUNT) &&
          host(2, "hads.example.net", 0));
    CHECK(press(S3_KEY_ENTER) && started());
    /* Fewer hosts and a new field ask again and mark nothing. */
    DECLARE(ACCOUNT "fkey\0H{server}\0aX-Key: {user}{token}\0");
    CHECK(!opened() && shown()->state == CHANGED && shown()->hosts == 1 && host(0, "H{server}", 0) &&
          shown()->account);
    draw(0);
    /* Without the word the app starts, with it the account comes first. */
    CHECK(press(S3_KEY_ESC) && started() && !opened());
    CHECK(press(S3_KEY_ENTER) && formed() && agreed());
    /* Without the copy nobody can tell what is new. It still says changed. */
    CHECK(access_keep("prices", "", 0));
    DECLARE(PLAIN);
    CHECK(!opened() && shown()->state == CHANGED && host(0, "hapi.example.com", 0));
}

/* Which fields the owner still has to fill in. */
static void fields(void)
{
    static const struct {
        const char *file;
        bool account;
    } cases[] = {
        {"", true}, {"server=a.example\n", true}, {"token*=t\n", true}, {"server=a.example\ntoken*=\n", true},
        {"server=a.example\ntoken*=t\n", false}, {"server=a.example\ntoken*=t\nuser=u\n", false},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        files_fixture(true);
        DECLARE(ACCOUNT "H{server}\0aX-Key: {token}\0");
        CHECK(!cases[i].file[0] || access_store("prices", cases[i].file));
        CHECK(!opened() && shown()->account == cases[i].account);
        draw(0);
    }
    files_fixture(true);
    DECLARE("fuser?\0fall!\0h{user}\0");
    CHECK(!opened() && !shown()->account);
}

/* Eight names of 253 letters with a port. */
static void lengths(void)
{
    static char section[RULES_SECTION + 8];
    files_fixture(true);
    size_t at = 0;
    for (int i = 0; i < 8; ++i) {
        section[at++] = 'h';
        for (int k = 0; k < 253; ++k)
            section[at++] = k % 50 == 49 ? '.' : k > 249 ? 'x' : (char)('a' + (k * 7 + i) % 26);
        at += (size_t)snprintf(section + at, sizeof section - at, ":6553%d", i % 6) + 1;
    }
    declare(section, at + 1);
    CHECK(rules_section(pack.section, sizeof pack.section));
    CHECK(!opened() && shown()->hosts == 8);
    for (unsigned top = 0; top <= 5; ++top) {
        CHECK_EQ(shown()->top, top);
        draw(0);
        /* The last letter of each name is there: another one is another
         * picture. A name in an earlier or later row changes nothing. */
        for (unsigned i = 0; i < 8; ++i) {
            char *last = pack.section + (shown()->host[i] - pack.section) + strlen(shown()->host[i]) - 1;
            char was = *last;
            *last = '8';
            draw(1);
            *last = was;
            CHECK_EQ(memcmp(frame[0], frame[1], sizeof *frame) != 0, i >= top && i < top + ROWS);
        }
        /* The rest of a name, a piece at a time, each with some of the last. */
        unsigned steps = 0;
        for (size_t before = begin(shown(), top); before; ++steps) {
            const char *text = shown()->host[top] + 1;
            CHECK(press(S3_KEY_LEFT));
            size_t now = begin(shown(), top);
            CHECK(now < before && before - now <= STEP &&
                  gfx_text_fit(SMALL, text + now, strlen(text + now), 0, 200) >= STEP);
            before = now;
            draw(1);
            CHECK(memcmp(frame[0], frame[1], sizeof *frame));
        }
        CHECK(steps > 10);
        while (press(S3_KEY_LEFT)) /* Another row may be longer. */
            ++steps;
        CHECK(steps < 40);
        while (press(S3_KEY_RIGHT))
            --steps;
        CHECK_EQ(steps, 0);
        draw(1);
        CHECK(!memcmp(frame[0], frame[1], sizeof *frame));
        /* The next rows start with their ends again. */
        CHECK(press(S3_KEY_LEFT) && press(S3_KEY_DOWN) == (top < 5) && shown()->shift == (top == 5));
    }
    CHECK(key_kind(S3_KEY_UP, OS_REPEAT) && shown()->top == 4 && !shown()->shift);
    CHECK(press(S3_KEY_ENTER) && started() && agreed() && opened());
    /* And with every mark. The copy has the longest section too. */
    pack.section[1] = pack.section[1] == 'q' ? 'r' : 'q';
    CHECK(!opened() && shown()->state == CHANGED && shown()->mark[0] == NEW_HOST && !shown()->mark[1]);
    draw(0);
}

/* A name of the owner's own server, with the widest marks, in each language. */
static void words(void)
{
    for (int i = 0; i < TEXT_LANGUAGES; ++i) {
        files_fixture(true);
        DECLARE("h*\0");
        CHECK(!opened() && shown()->hosts == 1 && !shown()->account);
        CHECK(!strcmp(name(shown()->host[0]), s3_text(TEXT_CARD_ASK_WEB)));
        CHECK(press(S3_KEY_ENTER) && agreed());
        /* The app reads and now wants to send too: the yes from before does not count, and the
         * page says what is new. */
        DECLARE("h*\0h+\0");
        CHECK(!opened() && shown()->state == CHANGED && shown()->hosts == 2);
        CHECK(host(0, "h+", NEW_HOST) && host(1, "h*", 0) && !begin(shown(), 0));
        CHECK(!strcmp(name(shown()->host[0]), s3_text(TEXT_CARD_ASK_SEND)));
        draw(0);
        CHECK(press(S3_KEY_ESC) && !agreed());
        CHECK(!opened() && press(S3_KEY_ENTER) && agreed());
        DECLARE("fserver\0hcdn.example.com\0");
        CHECK(!opened() && press(S3_KEY_ENTER) && formed());
        DECLARE("fserver\0ftoken*\0H{server}\0hcdn.example.com\0aX-Key: {token}\0");
        CHECK(!opened() && host(0, "H{server}", NEW_HOST | NEW_ACCOUNT) && !begin(shown(), 0));
        const char *text = name(shown()->host[0]);
        static const char *const own[][2] = {{"en", "a server you set"}, {"de", "eigener Server"},
                                             {"es", "tu servidor"},
                                             {"fr", "votre serveur"}, {"pl", "serwer, który ustawisz"},
                                             {"ru", "ваш сервер"}};
        CHECK(!strcmp(own[i][0], s3_preferences()->language) && !strcmp(own[i][1], text));
        /* No text is wider than the room for it. */
        for (text_t t = TEXT_CARD_ASK; t <= TEXT_CARD_NET_TAKE; ++t)
            CHECK(width(s3_text(t), strlen(s3_text(t))) <= RIGHT - LEFT);
        CHECK(width(s3_text(TEXT_CARD_ASK_NO), strlen(s3_text(TEXT_CARD_ASK_NO))) +
              width(s3_text(TEXT_CARD_ASK_YES), strlen(s3_text(TEXT_CARD_ASK_YES))) + 8 <= RIGHT - LEFT);
        for (int state = FIRST; state <= BROKEN; ++state)
            for (int failed = 0; failed < 2; ++failed) {
                shown()->state = state;
                shown()->failed = failed;
                draw(0);
            }
        CHECK(s3_adjust(PREF_LANGUAGE, 1));
    }
}

static void no_card(bool wide)
{
    files_fixture(wide);
    DECLARE(PLAIN);
    model.disconnected = true;
    CHECK(!opened() && shown()->state == NO_CARD);
    draw(0);
    /* Enter looks again and is no word. */
    CHECK(press(S3_KEY_ENTER) && d.view == ASKING && !runs && shown()->state == NO_CARD && !shown()->failed);
    CHECK(press(S3_KEY_ESC) && started());
    CHECK(!opened() && shown()->state == NO_CARD);
    model.disconnected = false;
    CHECK(press(S3_KEY_ENTER) && d.view == ASKING && !runs && shown()->state == FIRST);
    /* The page changed, so an Enter in the same moment does not count. */
    CHECK(!key_kind(S3_KEY_ENTER, OS_PRESS) && !agreed());
    /* The card goes while the page shows. */
    model.disconnected = true;
    CHECK(press(S3_KEY_ENTER) && d.view == ASKING && !runs && shown()->state == NO_CARD);
    model.disconnected = false;
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_ENTER) && started() && agreed());
    /* The word is on the card, so without it the page is back. */
    model.disconnected = true;
    CHECK(!opened() && shown()->state == NO_CARD);
    /* With it again, Enter finds the word and opens. */
    model.disconnected = false;
    CHECK(press(S3_KEY_ENTER) && started());
    CHECK(!model.started && !model.fault);
}

static bool put(const char *path, const char *bytes, size_t size)
{
    volume_private = true;
    os_file_t *f = os_open(path, OS_WRITE);
    bool ok = f && os_write(f, bytes, size) && os_close(f);
    volume_private = false;
    s3_files_release();
    return ok;
}

static void broken(bool wide)
{
    static char bytes[RULES_ACCOUNT + 40], back[sizeof bytes];
    static const size_t sizes[] = {RULES_ACCOUNT + 40, RULES_ACCOUNT, 60};
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        files_fixture(wide);
        DECLARE(PLAIN);
        CHECK(access_store("prices", "token*=t\n"));
        /* Too long, or with a zero in the text. */
        memset(bytes, 'x', sizeof bytes);
        bytes[30] = sizes[i] == 60 ? 0 : 'x';
        CHECK(put("/accounts/prices.net", bytes, sizes[i]));
        CHECK(!opened() && shown()->state == BROKEN);
        draw(0);
        CHECK(press(S3_KEY_ENTER) && d.view == ASKING && !runs && shown()->state == BROKEN && !shown()->failed);
        CHECK(press(S3_KEY_ENTER) && d.view == ASKING && press(S3_KEY_ESC) && started());
        /* Nobody wrote over it. */
        volume_private = true;
        os_file_t *f = os_open("/accounts/prices.net", OS_READ);
        CHECK(f && os_read(f, back, sizeof back) == sizes[i] && !memcmp(back, bytes, sizes[i]) && os_close(f));
        os_entry_t e;
        CHECK(!os_look("/accounts/prices.had", &e));
        volume_private = false;
        s3_files_release();
        /* The Portal forgets it, and the question is back. */
        CHECK(access_remove("prices") && !opened() && shown()->state == FIRST);
    }
}

/* How the card fails: it refuses one write, or every one from there on as
 * when it is pulled, or one transfer on the bus breaks. */
enum { ONE_WRITE, WRITES, TRANSFER };
static bool (*program)(uint32_t lba, const uint8_t bytes[512]);
static unsigned budget;

static bool until(uint32_t lba, const uint8_t bytes[512])
{
    return budget && budget-- && program(lba, bytes);
}

/* At each place of the page and its Enter. The account typed before is
 * there after it, and the app is not said to be agreed when the card does
 * not say so. Of the transfers each `step`th is enough, as a sector takes
 * more than that. */
static void failures(bool wide, int how, unsigned step)
{
    static const char *const names[] = {"one write", "all writes from", "transfer"};
    bool transfers = how == TRANSFER;
    static const char typed[] = "server=nas.example.org\ntoken*=t0psecret\n";
    unsigned count = 0, asked = 0, split = 0;
    int had = test_failures;
    for (unsigned cut = 0; cut <= count; cut += cut ? step : 1) {
        files_fixture(wide);
        DECLARE(ACCOUNT "H{server}\0aX-Key: {token}\0");
        CHECK(access_store("prices", typed));
        s3_files_release();
        unsigned from = transfers ? model.transfers : model.writes;
        program = model.program;
        budget = cut - 1;
        if (cut && how == WRITES)
            model.program = until;
        else if (cut)
            *(transfers ? &model.fail_at : &model.fail_write) = from + cut;
        CHECK(!opened());
        bool asks = shown()->state == FIRST;
        CHECK(press(S3_KEY_ENTER));
        if (!cut) {
            CHECK(started());
            count = (transfers ? model.transfers : model.writes) - from;
            CHECK(count > 3);
        }
        model.fail_at = model.fail_write = 0;
        model.program = program;
        model.fault = false;
        bool ran = started();
        if (cut && !ran) {
            ++asked;
            CHECK(d.view == ASKING && !runs);
            draw(0);
        }
        CHECK(!ran || agreed());
        char text[RULES_ACCOUNT];
        int n = account(text);
        CHECK(n > 0 && strstr(text, typed));
        /* With two tables that differ, the card takes no more writes (see
         * card/README.md). The page keeps saying so, and Esc still opens. */
        if (cut && !ran && !wide && memcmp(files_disk.fat[0], files_disk.fat[1], sizeof files_disk.fat[0])) {
            ++split;
            CHECK(press(S3_KEY_ENTER) && d.view == ASKING && shown()->failed && press(S3_KEY_ESC) && started());
            CHECK(account(text) == n && strstr(text, typed));
            continue;
        }
        /* The card is well again. */
        if (cut && !ran) {
            CHECK_EQ(shown()->failed, asks && shown()->state == FIRST);
            CHECK(press(S3_KEY_ENTER));
            CHECK((d.view == APPS || press(S3_KEY_ENTER)) && started() && agreed());
            CHECK(account(text) > 0 && strstr(text, typed) && !strncmp(text, "agreed ", 7));
        }
        CHECK(opened());
        if (test_failures != had) {
            printf("at %s %u of %u\n", names[how], cut, count);
            return;
        }
    }
    CHECK(asked > 2 && split < asked / 2);
}

/* The app is large: the page is the arena's from the start on, whatever the
 * answer is. The stand-in writes over it, so a later look at it shows. */
static void large(void)
{
    static const int answers[] = {S3_APPS_WAIT, S3_APPS_BUSY, S3_APPS_READY};
    DECLARE(PLAIN);
    for (unsigned i = 0; i < 6; ++i) {
        files_fixture(false);
        answer = answers[i % 3];
        CHECK(!opened() && runs == 0);
        CHECK(press(i < 3 ? S3_KEY_ESC : S3_KEY_ENTER));
        CHECK_EQ(runs, 1);
        CHECK_EQ(d.view, answer == S3_APPS_WAIT ? OPENING : answer == S3_APPS_BUSY ? HOME : APPS);
        for (size_t k = 0; k < sizeof lent; ++k)
            if (lent[k] != 0xa5) {
                CHECK(!"the page was written after the start");
                break;
            }
    }
    answer = S3_APPS_READY;
}

/* The id of Toolkit on a package that is not official. */
static void toolkit(void)
{
    DECLARE("");
    strcpy(pack.package.id, SVC_TOOLKIT);
    pack.package.network = 0;
    CHECK(opened()); /* With the verdict false. */
}

int main(int argc, char **argv)
{
    (void)argv;
    CHECK(sizeof(page_t) <= 8192);
    for (int wide = 0; wide < 2; ++wide) {
        first(wide);
        changed(wide);
        no_card(wide);
        broken(wide);
        failures(wide, ONE_WRITE, 1);
        failures(wide, WRITES, 1);
        failures(wide, TRANSFER, argc > 1 ? 1 : 7); /* With any argument each one. */
    }
    fields();
    lengths();
    words();
    toolkit();
    large();
    TEST_END();
}
