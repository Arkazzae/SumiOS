/* The owner's list of allowed apps (card/permit.c) in the real settings store
 * on the NOR model. */
#include <string.h>
#include "test.h"
#include "tests/nor.h"
#include "card/permit.h"
#include "store.h"
#include "direct.h"

/* What direct.c calls. Only its ids are asked for here. */
int api_request(direct_t *d) { (void)d; return 0; }
int mail_request(direct_t *d) { (void)d; return 0; }
int feed_request(direct_t *d, int most) { (void)d; (void)most; return 0; }
int ftp_request(direct_t *d) { (void)d; return 0; }
int ssh_request(direct_t *d);
int ssh_request(direct_t *d) { (void)d; return 0; }
int music_command(const char *action, const os_track_t *tracks, int count, int first, direct_t *d)
{
    (void)action, (void)tracks, (void)count, (void)first, (void)d;
    return 0;
}
bool interrupted(void);
bool interrupted(void) { return false; }
int network_ready(void);
int network_ready(void) { return 0; }
int profile_load(const char *id, char *out, size_t size);
int profile_load(const char *id, char *out, size_t size) { (void)id; (void)out; (void)size; return 0; }
bool profile_store(const char *id, const char *text);
bool profile_store(const char *id, const char *text) { (void)id; (void)text; return false; }

static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];

static bool mount(void)
{
    return s3_store_mount(scratch, sizeof scratch);
}

static void fresh(void)
{
    memset(disk, 0xff, sizeof disk);
    reset_io();
    CHECK(mount());
}

/* The SHA-256 of build `n`. They differ in their last byte alone. */
static const uint8_t *sha(unsigned n)
{
    static uint8_t made[4][32];
    static unsigned next;
    uint8_t *s = made[next++ % 4];
    memset(s, 0x5a, 32);
    s[31] = (uint8_t)n;
    return s;
}

/* The list is these builds, the newest first, and nothing else. */
static bool listed(const unsigned *n, unsigned count)
{
    uint8_t got[32], none[32];
    for (unsigned i = 0; i < count; ++i)
        if (!permit_at(i, got) || memcmp(got, sha(n[i]), 32))
            return false;
    memset(got, 7, sizeof got);
    memset(none, 7, sizeof none);
    return !permit_at(count, got) && !permit_at(UINT32_MAX, got) && !memcmp(got, none, sizeof got);
}

static size_t value(uint8_t out[1024])
{
    return s3_app_load(S3_SYSTEM_ID, S3_PERMIT_KEY, out, 1024);
}

static void switching(void)
{
    uint8_t bytes[1024];
    fresh();
    CHECK(!permit_on() && !permit_has(sha(1)) && !permit_has(NULL));
    CHECK_EQ(permit_says("mine", NULL), S3_APPS_OFF);
    CHECK_EQ(permit_says("mine", sha(1)), S3_APPS_OFF);
    CHECK(permit_switch(false) && permit_drop(sha(1)));
    CHECK_EQ(value(bytes), 0);
    CHECK_EQ(s3_storage(), S3_FLASH); /* Nothing to write. */

    CHECK(permit_switch(true) && permit_on() && !permit_has(NULL));
    CHECK_EQ(permit_says("mine", NULL), S3_APPS_ASKS);
    CHECK_EQ(permit_says("mine", sha(1)), S3_APPS_ASKS);
    CHECK(permit_add(sha(1), NULL) && permit_has(sha(1)) && permit_has(NULL) && !permit_has(sha(2)));
    CHECK_EQ(permit_says("mine", sha(1)), S3_APPS_READY);
    CHECK_EQ(permit_says("mine", sha(2)), S3_APPS_ASKS);
    CHECK_EQ(permit_says("mine", NULL), S3_APPS_ASKS);

    /* Off keeps the list, and a restart keeps both. */
    CHECK(permit_switch(false) && !permit_on() && permit_has(sha(1)) && permit_has(NULL));
    CHECK_EQ(permit_says("mine", sha(1)), S3_APPS_OFF);
    CHECK(s3_store_flush() && mount());
    CHECK(!permit_on() && permit_has(sha(1)));
    CHECK(permit_switch(true) && s3_store_flush() && mount());
    CHECK_EQ(permit_says("mine", sha(1)), S3_APPS_READY);

    CHECK(permit_drop(sha(2)) && permit_has(sha(1)));
    CHECK(permit_add(sha(2), NULL) && permit_add(sha(3), NULL) && listed((unsigned[]){3, 2, 1}, 3));
    CHECK(permit_add(sha(1), NULL) && listed((unsigned[]){1, 3, 2}, 3));
    CHECK(permit_switch(false) && listed((unsigned[]){1, 3, 2}, 3) && permit_switch(true));
    CHECK(permit_drop(sha(3)) && permit_drop(sha(2)) && listed((unsigned[]){1}, 1));
    CHECK(permit_drop(sha(1)) && !permit_has(sha(1)) && !permit_has(NULL) && permit_on());
    CHECK(permit_add(sha(1), NULL) && s3_store_flush() && s3_store_erase());
    CHECK(!permit_on() && !permit_has(sha(1)));
}

/* The question. Without it permit_says still tells who is not on the list, as
 * it is the screen that answers. */
static void questions(void)
{
    uint8_t bytes[1024];
    fresh();
    CHECK(permit_asks() && !permit_ask(false) && !permit_ask(true) && permit_asks() && !permit_on());
    CHECK_EQ(value(bytes), 0);
    CHECK(permit_switch(true) && permit_asks() && permit_ask(true) && permit_asks());
    CHECK(permit_ask(false) && !permit_asks() && permit_on() && !permit_has(NULL));
    CHECK_EQ(permit_says("mine", sha(1)), S3_APPS_ASKS);
    CHECK_EQ(permit_says("mail", sha(1)), S3_APPS_RESERVED);
    CHECK(value(bytes) == 1 && s3_store_flush() && mount() && !permit_asks() && permit_on());

    /* The list changes and the word stays, as does the list when that changes. */
    permit_try_t how;
    CHECK(permit_add(sha(1), NULL) && permit_add(sha(2), NULL) && permit_drop(sha(1)) && !permit_asks());
    CHECK_EQ(permit_says("mine", sha(2)), S3_APPS_READY);
    CHECK(permit_try(sha(3), sha(2), &how) && !permit_asks());
    permit_undo(&how);
    CHECK(!permit_asks() && listed((unsigned[]){2}, 1));
    CHECK(permit_ask(true) && permit_asks() && permit_on() && listed((unsigned[]){2}, 1));

    /* Off and on again asks again. */
    CHECK(permit_ask(false) && permit_switch(false) && permit_asks() && !permit_on() && !permit_ask(false));
    CHECK(permit_switch(true) && permit_asks() && listed((unsigned[]){2}, 1));
    CHECK(permit_ask(false) && s3_store_flush() && s3_store_erase() && permit_asks());
}

static void full(void)
{
    uint8_t bytes[1024];
    fresh();
    CHECK(permit_switch(true));
    for (unsigned i = 0; i < PERMIT_MAX; ++i)
        CHECK(permit_add(sha(i), NULL));
    CHECK_EQ(value(bytes), 1 + PERMIT_MAX * 32);
    for (unsigned i = 0; i < PERMIT_MAX; ++i)
        CHECK(permit_has(sha(i)) && !memcmp(bytes + 1 + i * 32, sha(i), 32));
    /* The oldest goes for a new one. */
    CHECK(permit_add(sha(100), NULL) && !permit_has(sha(0)) && permit_has(sha(1)) && permit_has(sha(100)));
    /* One that is there becomes the newest, and nothing goes. */
    CHECK(permit_add(sha(1), NULL) && permit_has(sha(2)));
    CHECK(permit_add(sha(101), NULL) && !permit_has(sha(2)) && permit_has(sha(1)));
    /* A new build takes the place of the one before, wherever that was. */
    CHECK(permit_add(sha(102), sha(10)) && !permit_has(sha(10)) && permit_has(sha(3)));
    CHECK_EQ(value(bytes), 1 + PERMIT_MAX * 32);
    CHECK(!memcmp(bytes + 1 + 30 * 32, sha(102), 32) && !memcmp(bytes + 1, sha(3), 32));
    CHECK(permit_add(sha(103), sha(99)) && !permit_has(sha(3)));
    CHECK(permit_add(sha(103), sha(103)) && permit_has(sha(103)));
    CHECK(s3_store_flush() && mount() && permit_has(sha(103)) && permit_on());

    /* No room in the store: nothing changes. */
    fresh();
    CHECK(permit_switch(true) && permit_add(sha(1), NULL));
    static uint8_t fill[1024];
    char id[] = "fill-a";
    for (; s3_store_free() > 1100; ++id[5])
        CHECK(s3_app_save(id, "x", fill, sizeof fill));
    CHECK(s3_app_save("rest", "x", fill, s3_store_free() - 34 - 20));
    CHECK(!permit_add(sha(2), NULL) && permit_has(sha(1)) && !permit_has(sha(2)) && permit_on());
    CHECK(permit_add(sha(2), sha(1)) && permit_has(sha(2)) && !permit_has(sha(1)));
}

/* What a build that never got to flash took from the list comes back. */
static void undone(void)
{
    permit_try_t how;
    fresh();
    CHECK(permit_switch(true) && permit_add(sha(1), NULL) && permit_add(sha(2), NULL));
    CHECK(permit_try(sha(3), NULL, &how) && listed((unsigned[]){3, 2, 1}, 3));
    permit_undo(&how);
    CHECK(listed((unsigned[]){2, 1}, 2));
    CHECK(permit_try(sha(3), sha(1), &how) && listed((unsigned[]){3, 2}, 2));
    permit_undo(&how);
    CHECK(listed((unsigned[]){1, 2}, 2));
    /* One that was not allowed is not allowed afterwards. */
    CHECK(permit_try(sha(3), sha(9), &how) && listed((unsigned[]){3, 1, 2}, 3));
    permit_undo(&how);
    CHECK(listed((unsigned[]){1, 2}, 2) && permit_on());
    /* A full list. */
    for (unsigned i = 3; i <= PERMIT_MAX; ++i)
        CHECK(permit_add(sha(i), NULL));
    for (unsigned other = 9; other < 100; other += 90) {
        CHECK(permit_try(sha(100), sha(other), &how) && permit_has(sha(100)));
        permit_undo(&how);
        uint8_t last[32];
        CHECK(permit_at(PERMIT_MAX - 1, last) && !permit_has(sha(100)));
        for (unsigned i = 1; i <= PERMIT_MAX; ++i)
            CHECK(permit_has(sha(i)));
    }
    /* The one that came back last is the newest, so another goes now. */
    CHECK(permit_try(sha(100), NULL, &how) && !permit_has(sha(1)) && permit_has(sha(2)));
    permit_undo(&how);
    CHECK(permit_has(sha(1)) && !permit_has(sha(100)));
}

/* Off, empty and never written over. */
static void closed(void)
{
    CHECK(!permit_on() && !permit_has(sha(1)) && !permit_has(NULL) && listed(NULL, 0));
    CHECK_EQ(permit_says("mine", sha(1)), S3_APPS_OFF);
    CHECK(!permit_switch(true) && !permit_switch(false) && !permit_add(sha(1), NULL) && !permit_drop(sha(1)));
    CHECK(permit_asks() && !permit_ask(true) && !permit_ask(false));
}

static void unreadable(void)
{
    static const size_t sizes[] = {2, 32, 34, 64, 992, 994, 1024, 1 + 32 * 2 - 1};
    uint8_t bytes[1024], now[1024];
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        fresh();
        memcpy(bytes + 1, sha(1), 32);
        memset(bytes + 33, 7, sizeof bytes - 33);
        bytes[0] = 1;
        CHECK(s3_app_save(S3_SYSTEM_ID, S3_PERMIT_KEY, bytes, sizes[i]));
        closed();
        CHECK(value(now) == sizes[i] && !memcmp(now, bytes, sizes[i]));
    }
    fresh();
    bytes[0] = 3;
    CHECK(s3_app_save(S3_SYSTEM_ID, S3_PERMIT_KEY, bytes, 33));
    closed();

    /* A store that is not mounted, and one whose flash failed. */
    fresh();
    CHECK(permit_switch(true) && permit_add(sha(1), NULL) && s3_store_flush());
    CHECK(!s3_store_mount(NULL, 0));
    closed();
    CHECK(mount() && permit_has(sha(1)) && permit_on());
    CHECK(permit_add(sha(2), NULL));
    nor.fail_change = nor.programs + nor.erases + 1;
    CHECK(!s3_store_flush());
    closed();
    reset_io();
    CHECK(mount() && permit_has(sha(1)) && permit_on() && !permit_has(sha(2)));
}

/* The switch and the list change together or not at all. */
static void cut(void)
{
    static uint8_t kept[sizeof disk];
    fresh();
    CHECK(permit_switch(true));
    for (unsigned i = 0; i < PERMIT_MAX; ++i)
        CHECK(permit_add(sha(i), NULL));
    CHECK(s3_store_flush());
    memcpy(kept, disk, sizeof disk);
    bool done = false;
    unsigned at = 1;
    for (; !done && at < 200; ++at)
        for (unsigned partial = 0; partial < 3; ++partial) {
            memcpy(disk, kept, sizeof disk);
            reset_io();
            CHECK(mount());
            CHECK(permit_add(sha(100), sha(5)));
            nor.fail_change = at;
            nor.partial = partial;
            done = s3_store_flush();
            reset_io();
            CHECK(mount() && permit_on());
            bool now = permit_has(sha(100));
            CHECK(now != permit_has(sha(5)) && (now || !done));
            for (unsigned i = 0; i < PERMIT_MAX; ++i)
                CHECK(i == 5 || permit_has(sha(i)));
        }
    CHECK(done && at > 4);
}

/* The ids of the apps in this repository. */
static void reserved(void)
{
    static const char *const ids[] = {APP_IDS};
    static const char *const own[] = {"passwords", "chat", "vpn", "keyboard"};
    unsigned count = 0;
    for (unsigned i = 0; i < sizeof ids / sizeof *ids; ++i) {
        bool mine = false;
        for (unsigned k = 0; k < sizeof own / sizeof *own; ++k)
            mine |= !strcmp(ids[i], own[k]);
        if (permit_reserved(ids[i]) != (mine || direct_app(ids[i])))
            printf("%s\n", ids[i]);
        CHECK_EQ(permit_reserved(ids[i]), mine || direct_app(ids[i]));
        count += permit_reserved(ids[i]);
    }
    CHECK_EQ(count, 11); /* All of the table are apps. */
    CHECK(permit_reserved("keyboard")); /* It types into the owner's computer. */
    CHECK(!permit_reserved("") && !permit_reserved("mai") && !permit_reserved("mails") && !permit_reserved("slide2048"));

    fresh();
    CHECK_EQ(permit_says("mail", NULL), S3_APPS_RESERVED); /* Before the switch. */
    CHECK(permit_switch(true) && permit_add(sha(1), NULL));
    CHECK_EQ(permit_says("mail", NULL), S3_APPS_RESERVED);
    CHECK_EQ(permit_says("vpn", sha(1)), S3_APPS_RESERVED);
    CHECK_EQ(permit_says("keyboard", sha(1)), S3_APPS_RESERVED);
    CHECK_EQ(permit_says("clock", sha(1)), S3_APPS_READY);
}

int main(void)
{
    switching();
    questions();
    full();
    undone();
    unreadable();
    cut();
    reserved();
    if (!test_failures)
        printf("ok    the owner's list of allowed apps: the switch, the question, a full list, an unreadable store, a power cut and reserved ids\n");
    TEST_END();
}
