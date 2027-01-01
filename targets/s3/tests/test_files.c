#include "files_disk.h"
#include "../card/files.h"
#include "../card/names.h"
#include "test.h"
#include "../../../components/vpn/include/vpn/vpn.h"
#include "../card/blocks.h"
#include "../card/volume.h"
#include "../svc/access.h"
#include "../svc/rules.h"
#include "../svc/settings.h"
#include "sumios/connect.h"
#include "../../../components/system/src/files.h"
#include "sumios/system.h"
#include <string.h>

bool os_time(os_time_t *time)
{
    *time = (os_time_t){.year = 2026, .month = 12, .day = 19, .hour = 12, .minute = 34, .second = 57};
    return true;
}

/* svc/accounts.c, without the rest of direct.h. */
bool direct_app(const char *id);
int profile_load(const char *file, char *out, size_t cap);
bool profile_store(const char *id, const char *contents);

bool direct_app(const char *id)
{
    return !strcmp(id, "news") || !strcmp(id, "mail") || !strcmp(id, "docker") || !strcmp(id, "ssh");
}

static const char name[] = "Dziennik łodzi 🌲.txt";
static const char path[] = "/DOCS/Dziennik łodzi 🌲.txt";

static void read_volume(bool wide)
{
    files_fixture(wide);
    os_entry_t e;
    const char *invalid[] = {NULL, "", "a", "/.", "/..", "/a/..", "//", "/DOCS//a",
        "/DOCS/", "/d\\x", "/bad?", "/\xe0\x80\x80", "/info.txt.", "/:bad", "/chat.txt",
        "/vpn", "/Vpn~1", "/public", "/public/DZIENN~1.TXT"};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i)
        CHECK(!os_look(invalid[i], &e));
    CHECK(os_look("/", &e) && e.folder);
    os_folder_t *root = os_folder_open("/");
    CHECK(root);
    CHECK(os_folder_next(root, &e) && e.folder && !strcmp(e.name, "DOCS"));
    os_folder_t *folder = os_folder_open("/docs");
    CHECK(folder && os_folder_next(folder, &e));
    CHECK(!strcmp(e.name, name) && !e.folder);
    CHECK_EQ(e.size, 529);
    CHECK_EQ(e.changed, 1797683696);
    CHECK(!os_folder_next(folder, &e) && os_error() == OS_OK);
    CHECK(os_folder_next(root, &e) && !strcmp(e.name, "info.txt"));
    CHECK(os_folder_next(root, &e) && !strcmp(e.name, "EMPTY.TXT"));
    CHECK(!os_folder_next(root, &e) && os_error() == OS_OK);
    CHECK(os_look("/docs/DZIENNIK ŁODZI 🌲.TXT", &e));
    CHECK(os_look("/docs/dzienn~1.txt", &e) && !strcmp(e.name, name));
    CHECK(!os_look("/docs/missing", &e) && os_error() == OS_NOT_FOUND);
    CHECK(!os_folder_open("/INFO.TXT"));
    CHECK(!os_open("/docs", OS_READ));
    os_file_t *file = os_open(path, OS_READ);
    os_file_t *empty = os_open("/empty.txt", OS_READ);
    CHECK(file && empty && file != empty);
    CHECK(!os_open("/info.txt", OS_READ) && os_error() == OS_FULL);
    CHECK(!os_folder_open("/") && os_error() == OS_FULL);
    uint8_t bytes[600];
    CHECK_EQ(os_read((os_file_t *)root, bytes, 2), 0);
    CHECK_EQ(os_error(), OS_FAILED);
    CHECK_EQ(os_read(empty, bytes, 1), 0);
    CHECK_EQ(os_error(), OS_OK);
    CHECK(os_close(empty));
    CHECK(!os_close(empty));
    CHECK_EQ(os_read(file, bytes, 510), 510);
    CHECK_EQ(os_read(file, bytes, sizeof bytes), 19);
    CHECK(!memcmp(bytes, "a\nDrugi fragment.\n\n", 19));
    CHECK_EQ(os_read(file, bytes, 1), 0);
    CHECK_EQ(os_error(), OS_OK);
    CHECK(os_seek(file, 503));
    CHECK_EQ(os_read(file, bytes, 16), 16);
    CHECK(!memcmp(bytes, "aaaaaaaa\nDrugi f", 16));
    CHECK(os_seek(file, UINT32_MAX) && !os_read(file, bytes, 1) && os_error() == OS_OK);
    CHECK_EQ(file_reach(file, 513), 1);
    CHECK_EQ(os_read(file, bytes, 1), 1);
    CHECK_EQ(bytes[0], 'r');
    CHECK_EQ(file_reach(file, UINT32_MAX), 1);
    CHECK_EQ(file_reach(file, 0), 1);
    CHECK_EQ(os_read(file, bytes, sizeof bytes), 529);
    CHECK(os_close(file));
    os_folder_close(root);
    os_folder_close(folder);
    uint32_t available, total;
    CHECK(os_space(&available, &total));
    CHECK_EQ(total, (files_disk.sectors - files_disk.data) / 2);
    CHECK_EQ(available, total - 3);
    if (wide) {
        CHECK(model.reads < 80);
        s3_files_release();
        files_disk.info[484] ^= 1;
        CHECK(os_space(&available, &total));
        CHECK_EQ(available, total - 3);
        CHECK(model.reads > 1000);
    }
    s3_files_release();
    CHECK(!model.fault && !model.started);
}

static void failure(void)
{
    files_fixture(true);
    os_file_t *file = os_open(path, OS_READ);
    os_folder_t *folder = os_folder_open("/");
    uint8_t bytes[529];
    os_entry_t e;
    CHECK(file && folder && os_read(file, bytes, 512) == 512);
    model.disconnected = true;
    CHECK(!os_read(file, bytes, 17) && os_error() == OS_NO_CARD);
    CHECK(!model.started && !model.fault);
    model.disconnected = false;
    CHECK(os_look(path, &e));
    CHECK(!os_seek(file, 0) && os_error() == OS_NO_CARD);
    CHECK(file_reach(file, 512) == -1 && os_error() == OS_NO_CARD);
    CHECK(!os_folder_next(folder, &e) && os_error() == OS_NO_CARD);
    CHECK(!os_close(file) && os_error() == OS_NO_CARD);
    os_folder_close(folder);
    s3_files_release();
    for (unsigned i = 0; i < 4; ++i) {
        files_fixture(false);
        unsigned link = (unsigned[]){0, 4, 65527, 65535}[i];
        files_disk.fat[0][8] = link;
        files_disk.fat[0][9] = link >> 8;
        file = os_open(path, OS_READ);
        CHECK(file);
        CHECK_EQ(os_read(file, bytes, sizeof bytes), 512);
        CHECK_EQ(os_error(), OS_FAILED);
        CHECK(file_reach(file, 511) == 1 && file_reach(file, 512) == -1 && os_error() == OS_FAILED);
        s3_files_release();
    }
    files_fixture(true);
    files_disk.cluster[6][13] ^= 1;
    CHECK(!os_look(path, &e) && os_error() == OS_NOT_FOUND);
    CHECK(os_look("/DOCS/DZIENN~1.TXT", &e) && !strcmp(e.name, "DZIENN~1.TXT"));
    s3_files_release();
    files_fixture(true);
    files_disk.cluster[6][5] = 0;
    files_disk.cluster[6][6] = 0xdc;
    CHECK(!os_look(path, &e));
    s3_files_release();
    files_fixture(true);
    files_disk.boot[13] = 3;
    CHECK(!os_look(path, &e) && os_error() == OS_FAILED);
    CHECK(!model.started);
}

static void write_volume(bool wide)
{
    files_fixture(wide);
    os_entry_t e;
    CHECK(!os_make_folder("/") && os_error() == OS_EXISTS);
    CHECK(!os_make_folder("/docs") && os_error() == OS_EXISTS);
    CHECK(!os_make_folder("/public") && os_error() == OS_FAILED);
    CHECK(!os_open("/chat.txt", OS_WRITE) && os_error() == OS_FAILED);
    CHECK(!os_open("/bad/path", OS_WRITE) && os_error() == OS_NOT_FOUND);
    CHECK(!os_open("/docs", OS_READ) && os_error() == OS_NOT_FOUND);
    CHECK(!os_open("/docs", OS_WRITE) && os_error() == OS_FAILED);
    CHECK(!os_open("/docs", OS_APPEND) && os_error() == OS_FAILED);
    CHECK(!model.writes);
    CHECK(os_make_folder("/notes"));
    const char *test = "/notes/Zażółć gęślą 🌲.txt";
    os_file_t *f = os_open(test, OS_WRITE);
    CHECK(f && os_write(f, "gęś", 5));
    CHECK(!os_rename(test, "/moved") && os_error() == OS_FAILED);
    CHECK(!os_remove(test) && os_error() == OS_FAILED);
    CHECK(!os_open(test, OS_READ) && os_error() == OS_FAILED);
    CHECK(os_close(f));
    CHECK(os_look(test, &e));
    CHECK(!strcmp(e.name, test + 7) && e.size == 5 && e.changed == 1797683696);
    f = os_open(test, OS_APPEND);
    CHECK(f && os_write(f, "!", 1) && os_close(f));
    CHECK(os_look(test, &e) && e.size == 6);
    f = os_open(test, OS_READ);
    char bytes[3100];
    CHECK(f && !os_write(f, bytes, 2) && os_error() == OS_FAILED);
    CHECK(os_read(f, bytes, 6) == 6 && !memcmp(bytes, "gęś!", 6) && os_close(f));
    f = os_open("/notes/seek.bin", OS_WRITE);
    CHECK(f && !os_read(f, bytes, 1) && os_error() == OS_FAILED);
    CHECK(os_write(f, "ab", 2) && os_seek(f, 3000) && os_write(f, "z", 1));
    CHECK(os_seek(f, 1) && os_write(f, "B", 1) && os_close(f));
    s3_files_release();
    CHECK(!model.fault && !model.started);
    f = os_open("/NOTES/SEEK.BIN", OS_READ);
    CHECK(f && os_read(f, bytes, sizeof bytes) == 3001 && os_close(f));
    CHECK(!memcmp(bytes, "aB", 2) && bytes[3000] == 'z');
    for (unsigned i = 2; i < 3000; ++i)
        CHECK(!bytes[i]);
    CHECK(!os_remove("/notes") && os_error() == OS_FAILED);
    CHECK(os_make_folder("/a") && os_make_folder("/a/b"));
    CHECK(!os_rename("/a", "/A/b/a") && os_error() == OS_FAILED);
    CHECK(os_rename("/a", "/A2") && os_look("/a2/b", &e) && e.folder);
    CHECK(os_rename("/A2/b", "/notes/b"));
    CHECK(os_remove("/A2"));
    CHECK(!os_rename(test, "/notes/seek.bin") && os_error() == OS_EXISTS);
    CHECK(os_rename(test, "/notes/b/Moved here.txt"));
    CHECK(!os_look(test, &e) && os_error() == OS_NOT_FOUND);
    CHECK(os_look("/NOTES/B/moved here.txt", &e) && e.size == 6);
    CHECK(os_remove("/notes/b/Moved here.txt") && os_remove("/notes/b"));
    CHECK(os_remove("/notes/seek.bin"));
    os_file_t *opened[4];
    char pathbuf[32];
    for (unsigned i = 0; i < 4; ++i) {
        snprintf(pathbuf, sizeof pathbuf, "/notes/file%u", i);
        opened[i] = os_open(pathbuf, OS_WRITE);
        CHECK(opened[i]);
    }
    CHECK(!os_open("/notes/extra", OS_WRITE) && os_error() == OS_FULL);
    CHECK(os_write(opened[0], "x", 1));
    s3_files_release();
    CHECK(os_look("/notes/file0", &e) && e.size == 0);
    CHECK(!os_look("/notes/extra", &e) && os_error() == OS_NOT_FOUND);
    for (unsigned i = 0; i < 4; ++i) {
        snprintf(pathbuf, sizeof pathbuf, "/notes/file%u", i);
        CHECK(os_remove(pathbuf));
    }
    char longpath[OS_NAME_MAX + 8] = "/notes/";
    memset(longpath + 7, 'a', OS_NAME_MAX);
    longpath[7 + OS_NAME_MAX] = 0;
    f = os_open(longpath, OS_WRITE);
    CHECK(f && os_close(f) && os_look(longpath, &e));
    CHECK(strlen(e.name) == OS_NAME_MAX);
    CHECK(os_remove(longpath));
    CHECK(os_remove("/notes"));
    uint32_t available, total;
    CHECK(os_space(&available, &total) && available == total - 3);
    if (wide) {
        uint8_t zero[512] = {0};
        CHECK(!memcmp(files_disk.fat[0], zero, 512));
    } else {
        CHECK(!memcmp(files_disk.fat[0], files_disk.fat[1], 512));
    }
    CHECK(!model.fault);
    s3_files_release();
}

static void interrupted(void)
{
    unsigned operations = 0;
    for (unsigned cut = 0; cut <= operations; ++cut) {
        files_fixture(false);
        model.fail_write = cut;
        os_file_t *f = os_open("/info.txt", OS_WRITE);
        char bytes[600];
        memset(bytes, 'b', sizeof bytes);
        bool wrote = f && os_write(f, bytes, sizeof bytes);
        bool closed = f && os_close(f);
        if (!cut) {
            CHECK(wrote && closed);
            operations = model.writes;
            CHECK(operations > 6 && operations < 20);
        } else {
            CHECK(!wrote || !closed);
            CHECK_EQ(model.writes, cut);
        }
        s3_files_release();
        model.fail_write = 0;
        f = os_open("/info.txt", OS_READ);
        size_t n = os_read(f, bytes, sizeof bytes);
        CHECK(os_error() == OS_OK);
        if (n == 15) {
            CHECK(!memcmp(bytes, "Witaj, SumiOS!\n", 15));
        } else {
            CHECK_EQ(n, 600);
            for (unsigned i = 0; i < n; ++i)
                CHECK_EQ(bytes[i], 'b');
        }
        CHECK(os_close(f));
        s3_files_release();
    }
    files_fixture(false);
    files_disk.fat[0][10] = 5; /* loop */
    files_disk.fat[0][11] = 0;
    CHECK(!os_remove("/info.txt") && !model.writes);
    CHECK(!os_open("/info.txt", OS_WRITE) && !model.writes);
    s3_files_release();
}

/* Every name of a folder, and how many there are. */
static unsigned names(const char *folder, const char *wanted)
{
    os_folder_t *f = os_folder_open(folder);
    CHECK(f);
    os_entry_t e;
    unsigned found = 0;
    while (os_folder_next(f, &e))
        found += !strcmp(e.name, wanted);
    CHECK_EQ(os_error(), OS_OK);
    os_folder_close(f);
    return found;
}

static size_t content(const char *at, char bytes[700])
{
    os_file_t *f = os_open(at, OS_READ);
    CHECK(f);
    size_t n = os_read(f, bytes, 700);
    CHECK_EQ(os_error(), OS_OK);
    CHECK(os_close(f));
    return n;
}

static bool greeting(const char *at)
{
    char bytes[700];
    return content(at, bytes) == 15 && !memcmp(bytes, "Witaj, SumiOS!\n", 15);
}

enum { REPLACE, RENAME, RECASE, MOVE, REMOVE, FOLDER, WORKS };

static unsigned both[WORKS]; /* Cuts that left two names of one file. */

static bool work(int what)
{
    char bytes[600];
    os_file_t *f;
    switch (what) {
    case REPLACE:
        memset(bytes, 'n', sizeof bytes);
        f = s3_temp_open();
        if (!f)
            return false;
        os_write(f, bytes, sizeof bytes);
        return s3_temp_replace(f, "/INFO.TXT");
    case RENAME: return os_rename("/info.txt", "/a much longer name than before.txt");
    case RECASE: return os_rename("/info.txt", "/Info.txt");
    case MOVE: return os_rename("/info.txt", "/DOCS/info.txt");
    case REMOVE: return os_remove("/info.txt");
    default: return os_make_folder("/A new folder");
    }
}

/* A cut between the two tables leaves one sector of links different. The
 * small disk has no other, on the large one new files go elsewhere. */
static bool split(void)
{
    return TEST_FAT == 1 && !files_disk.wide && memcmp(files_disk.fat[0], files_disk.fat[1], sizeof files_disk.fat[0]);
}

/* Power goes at every single write of every change. A file is there whole
 * under one name at least, and clearing up after it never takes it away. */
static void power(bool wide, int what)
{
    static const char *const to[] = {"/info.txt", "/a much longer name than before.txt", "/Info.txt", "/DOCS/info.txt"};
    unsigned writes = 0;
    for (unsigned cut = 0; cut <= writes; ++cut) {
        files_fixture(wide);
        /* CHAT.TXT names the clusters of info.txt. Give it none of its own. */
        memset((wide ? files_disk.cluster[2] : files_disk.root[0]) + 160 + 26, 0, 6);
        model.fail_write = cut;
        bool done = work(what);
        s3_files_release();
        if (!cut) {
            CHECK(done);
            writes = model.writes;
            CHECK(writes >= (what == RENAME || what == RECASE || what == MOVE ? 2 : 3) && writes < 40);
        } else {
            CHECK_EQ(model.writes, cut);
        }
        model.fail_write = 0;
        os_entry_t e;
        char bytes[700];
        if (what == REPLACE) {
            CHECK_EQ(names("/", "info.txt"), 1);
            size_t n = content("/info.txt", bytes);
            CHECK(n == 600 ? bytes[0] == 'n' && !memcmp(bytes, bytes + 1, 599) : greeting("/info.txt"));
            CHECK(cut ? !done || n == 600 : n == 600);
            /* Its clusters are still its own. */
            os_file_t *f = os_open("/other.txt", OS_WRITE);
            char other[700];
            memset(other, 'x', sizeof other);
            CHECK((f && os_write(f, other, 600) && os_close(f)) || split());
            CHECK(n == 600 ? content("/info.txt", other) == 600 && other[0] == 'n' : greeting("/info.txt"));
        } else if (what == REMOVE) {
            CHECK(os_look("/info.txt", &e) ? cut && greeting("/info.txt") : os_error() == OS_NOT_FOUND);
        } else if (what == FOLDER) {
            if (os_look("/A new folder", &e)) {
                CHECK(e.folder);
                os_folder_t *f = os_folder_open("/A new folder");
                CHECK(f && !os_folder_next(f, &e) && os_error() == OS_OK);
                os_folder_close(f);
                CHECK(os_remove("/A new folder"));
            } else {
                CHECK(cut && os_error() == OS_NOT_FOUND);
            }
            CHECK(work(FOLDER) || split());
        } else {
            unsigned old = names("/", "info.txt"), now = names(what == MOVE ? "/DOCS" : "/", strrchr(to[what], '/') + 1);
            CHECK(old + now >= 1 && old <= 1 && now <= 1);
            CHECK(cut || (now && !old));
            if (old)
                CHECK(greeting("/info.txt"));
            if (now)
                CHECK(greeting(to[what]));
            /* Two names of one file: either can go, and the file stays. */
            if (old && now) {
                ++both[what];
                CHECK(os_remove(cut % 2 ? "/info.txt" : to[what]));
                CHECK_EQ(names("/", "info.txt") + (what == MOVE ? names("/DOCS", "info.txt") : names("/", to[what] + 1)), 1);
                os_file_t *f = os_open("/other.txt", OS_WRITE);
                memset(bytes, 'x', sizeof bytes);
                CHECK(f && os_write(f, bytes, sizeof bytes) && os_close(f));
                CHECK(greeting(cut % 2 ? to[what] : "/info.txt"));
            }
        }
        s3_files_release();
        CHECK(!model.fault);
    }
}

/* Clusters in use, on the disk itself. */
static unsigned taken(void)
{
    unsigned width = files_disk.wide ? 4 : 2, count = 0;
    for (unsigned at = 0; at < sizeof files_disk.fat[1]; at += width)
        count += fat_le16(files_disk.fat[1] + at) != 0;
    return count;
}

/* Between folders, a file and a folder with one in it. */
static void moved(bool wide)
{
    static const char *const from[] = {"/box/a.txt", "/box"}, *const to[] = {"/to/b.txt", "/to/box"};
    for (int folder = 0; folder < 2; ++folder) {
        unsigned writes = 0, two = 0;
        for (unsigned cut = 0; cut <= writes; ++cut) {
            files_fixture(wide);
            os_entry_t e;
            char bytes[700];
            CHECK(os_make_folder("/box") && os_make_folder("/to"));
            unsigned before = taken();
            os_file_t *f = os_open("/box/a.txt", OS_WRITE);
            CHECK(f && os_write(f, "Witaj, SumiOS!\n", 15) && os_close(f));
            s3_files_release();
            unsigned start = model.writes;
            model.fail_write = cut ? start + cut : 0;
            CHECK_EQ(os_rename(from[folder], to[folder]), !cut);
            s3_files_release();
            if (!cut)
                writes = model.writes - start;
            model.fail_write = 0;
            bool old = os_look(from[folder], &e), now = os_look(to[folder], &e);
            CHECK((old || now) && (cut || !old));
            const char *names_[] = {from[folder], to[folder]};
            for (int i = 0; i < 2; ++i) {
                char inner[32];
                snprintf(inner, sizeof inner, "%s%s", names_[i], folder ? "/a.txt" : "");
                CHECK(i ? !now || greeting(inner) : !old || greeting(inner));
            }
            two += old && now;
            /* One of two names gets a new content, the other keeps the old. */
            if (old && now && !folder) {
                f = s3_temp_open();
                memset(bytes, 'n', 600);
                CHECK(f && os_write(f, bytes, 600) && s3_temp_replace(f, names_[cut % 2]));
                CHECK(greeting(names_[!(cut % 2)]) && content(names_[cut % 2], bytes) == 600);
            }
            /* Whole again, a move leaves nothing behind when the file goes. */
            if (folder)
                CHECK(os_remove(now ? "/to/box/a.txt" : "/box/a.txt"));
            if (old && now) {
                CHECK(os_remove(names_[cut % 2]));
                CHECK(os_make_folder("/other") && os_make_folder("/other/x"));
                CHECK(folder ? os_look(names_[!(cut % 2)], &e) && !names(names_[!(cut % 2)], "x") : greeting(names_[!(cut % 2)]));
            } else {
                CHECK(os_remove(names_[now]));
            }
            s3_files_release();
            if (!cut)
                CHECK_EQ(taken(), before - folder);
            CHECK(!model.fault);
        }
        CHECK(two >= 1);
    }
}

/* Links in a sector that differs between the tables stay as they are. What
 * is new goes to the next one. */
static void elsewhere(void)
{
    for (int primary = 0; primary < 2; ++primary) {
        files_fixture(false);
        files_disk.fat[primary][32] = 0xff;
        uint8_t before[2][512];
        memcpy(before[0], files_disk.fat[0], 512);
        memcpy(before[1], files_disk.fat[1], 512);
        CHECK(work(FOLDER) && work(REPLACE));
        s3_files_release();
        char bytes[700];
        CHECK(content("/info.txt", bytes) == 600 && bytes[599] == 'n');
        CHECK(!memcmp(before[0], files_disk.fat[0], 512) && !memcmp(before[1], files_disk.fat[1], 512));
        CHECK(!memcmp(files_disk.fat[0] + 512, files_disk.fat[1] + 512, sizeof files_disk.fat[0] - 512));
        /* With every sector like that there is no place left. */
        for (unsigned i = 0; i < TEST_FAT; ++i)
            files_disk.fat[0][i * 512 + 100] ^= 1;
        unsigned writes = model.writes, reads = model.reads;
        CHECK(!os_make_folder("/new") && os_error() == OS_FULL && model.writes == writes);
        CHECK(model.reads - reads < 200);
        s3_files_release();
        /* A card that stops answering is no such sector. */
        files_fixture(false);
        CHECK(os_look("/info.txt", &(os_entry_t){0}));
        model.disconnected = true;
        CHECK(!os_make_folder("/new") && os_error() == OS_NO_CARD);
        s3_files_release();
    }
}

/* What the Portal needs beyond an app's calls. */
#ifdef S3_LARGE_DISK
/* Links of the fixture's one active table, from its own clusters on. */
static void take(uint32_t from, uint32_t to, uint32_t value)
{
    for (uint32_t i = from; i < to; ++i)
        fat_put(files_disk.fat[1] + 4 * i, value, 4);
}

static uint32_t hint(void)
{
    return fat_le32(files_disk.info + 492);
}

/* A new file of one cluster on a card whose clusters from..to are free.
 * It has to take the first one from there on, and every other link stays. */
static unsigned finds(uint32_t from, uint32_t to, uint32_t at, uint32_t want)
{
    static uint8_t before[sizeof files_disk.fat[1]];
    char bytes[700];
    fat_put(files_disk.info + 492, at, 4);
    take(8, TEST_CLUSTERS, 0x0fffffff);
    take(from, to, 0);
    memcpy(before, files_disk.fat[1], sizeof before);
    s3_files_release();
    CHECK(greeting("/info.txt"));
    unsigned reads = model.reads;
    os_file_t *f = os_open("/new.txt", OS_WRITE);
    CHECK(f);
    bool ok = os_write(f, "Nowy", 4) && os_close(f);
    reads = model.reads - reads;
    if (!want) {
        CHECK(!ok && os_error() == OS_FULL);
        s3_files_release();
        CHECK(!memcmp(before, files_disk.fat[1], sizeof before));
    } else {
        CHECK(ok && content("/new.txt", bytes) == 4 && !memcmp(files_disk.cluster[want], "Nowy", 4));
        fat_put(before + 4 * want, 0x0fffffff, 4);
        CHECK(!memcmp(before, files_disk.fat[1], sizeof before));
    }
    CHECK(greeting("/info.txt"));
    s3_files_release();
    return reads;
}

/* FSInfo says where to begin, and nothing more. */
static void begins(void)
{
    enum { ALL = 1008, FEW = 24 }; /* Sectors of links, and what a new file reads besides. */
    static const unsigned signatures[] = {0, 484, 508};
    files_fixture(true);
    /* A card that is full up to 3000, as its last writer left it. */
    CHECK(finds(3000, 4000, 3000, 3000) < FEW);
    CHECK_EQ(hint(), 3001);
    /* The next mount goes on from there. */
    files_fixture(true);
    CHECK(finds(3000, 4000, 3001, 3001) < FEW);
    /* Too low, in clusters that are taken, and in the middle of free ones. */
    files_fixture(true);
    unsigned reads = finds(3000, 4000, 1000, 3000);
    CHECK(reads > (3000 - 1000) / 128 && reads < (3000 - 1000) / 128 + FEW);
    files_fixture(true);
    CHECK(finds(3000, 4000, 3500, 3500) < FEW);
    /* No place on the card, or none given: from the start. */
    static const uint32_t nowhere[] = {0, 1, 200000, 0x0fffffff, UINT32_MAX - 1, UINT32_MAX};
    for (unsigned i = 0; i < sizeof nowhere / sizeof *nowhere; ++i) {
        files_fixture(true);
        CHECK(finds(3000, 4000, nowhere[i], 3000) > 3000 / 128);
    }
    /* The last cluster of the card, and round to the first ones. */
    files_fixture(true);
    CHECK(finds(9, 10, files_disk.sectors - files_disk.data + 1, 9) < FEW);
    /* Without any one of its signatures the sector is somebody else's. */
    for (unsigned i = 0; i < 3; ++i) {
        files_fixture(true);
        files_disk.info[signatures[i]] ^= 1;
        fat_put(files_disk.info + 492, 3500, 4);
        uint8_t info[512];
        memcpy(info, files_disk.info, 512);
        CHECK(finds(3000, 4000, 3500, 3000) > 3000 / 128 && !memcmp(info, files_disk.info, 512));
    }
    /* Full from the hint to the end: once around, to what is free before it. */
    files_fixture(true);
    reads = finds(100, 200, 3000, 100);
    CHECK(reads > ALL - 3000 / 128 && reads < ALL + FEW);
    CHECK_EQ(hint(), 101);
    /* The only one left is just before the hint, and then there is none. */
    files_fixture(true);
    CHECK(finds(2999, 3000, 3000, 2999) < ALL + FEW);
    files_fixture(true);
    CHECK(finds(0, 0, 3000, 0) < ALL + FEW);
    /* The hint skips what is taken in its sector, for the next mount. */
    files_fixture(true);
    take(8, TEST_CLUSTERS, 0);
    take(3001, 3050, 0x0fffffff);
    fat_put(files_disk.info + 492, 3000, 4);
    os_file_t *f = os_open("/new.txt", OS_WRITE);
    CHECK(os_write(f, "Nowy", 4) && os_close(f));
    unsigned writes = model.writes;
    s3_files_release();
    CHECK_EQ(model.writes - writes, 1); /* The count and the hint together. */
    CHECK_EQ(hint(), 3050);
    /* A cut before that leaves the old hint and no count. */
    files_fixture(true);
    fat_put(files_disk.info + 492, 3000, 4);
    CHECK(os_make_folder("/new"));
    volume_release();
    CHECK(hint() == 3000 && fat_le32(files_disk.info + 488) == UINT32_MAX);
    /* Without a count the place is still saved, and only when it moved. */
    CHECK(os_make_folder("/other"));
    writes = model.writes;
    s3_files_release();
    CHECK(model.writes - writes == 1 && hint() == 3002 && fat_le32(files_disk.info + 488) == UINT32_MAX);
    CHECK(os_remove("/other"));
    writes = model.writes;
    s3_files_release();
    CHECK(model.writes == writes && hint() == 3002);
}
#endif

static void portal(bool wide)
{
    files_fixture(wide);
    static const uint8_t data[1500];
    os_entry_t e;
    uint32_t available, total, again;
    CHECK(os_space(&available, &total));
    /* A place in a folder outlives the handle, and what goes meanwhile. */
    os_folder_t *f = os_folder_open("/");
    CHECK_EQ(file_place(f), 0);
    CHECK(os_folder_next(f, &e) && !strcmp(e.name, "DOCS"));
    CHECK(os_folder_next(f, &e) && !strcmp(e.name, "info.txt"));
    uint32_t place = file_place(f);
    os_folder_close(f);
    CHECK(os_remove("/info.txt"));
    f = os_folder_open("/");
    file_resume(f, place);
    CHECK(os_folder_next(f, &e) && !strcmp(e.name, "EMPTY.TXT"));
    file_resume(f, UINT32_MAX);
    CHECK(!os_folder_next(f, &e) && os_error() == OS_OK);
    os_folder_close(f);
    /* Replacing keeps the name that is there and gives back every cluster. */
    CHECK(os_space(&available, &total));
    for (unsigned i = 0; i < 3; ++i) {
        os_file_t *file = s3_temp_open();
        CHECK(file && os_write(file, data, i ? 700 : 5));
        CHECK(s3_temp_replace(file, i ? "/NOTE.TXT" : "/note.txt"));
    }
    CHECK_EQ(names("/", "note.txt"), 1);
    CHECK(os_look("/note.txt", &e) && e.size == 700);
    os_file_t *reader = os_open("/note.txt", OS_READ), *file = s3_temp_open();
    CHECK(file_held("/note.txt") && !file_held("/EMPTY.TXT") && !file_held("/missing"));
    CHECK(!s3_temp_replace(file, "/note.txt") && os_error() == OS_FAILED);
    CHECK(os_close(reader) && !file_held("/note.txt"));
    file = s3_temp_open();
    CHECK(!s3_temp_replace(file, "/DOCS") && os_error() == OS_EXISTS);
    file = s3_temp_open();
    CHECK(!s3_temp_replace(file, "/missing/a") && os_error() == OS_NOT_FOUND);
    file = s3_temp_open();
    CHECK(!s3_temp_replace(file, "/chat.txt"));
    CHECK(s3_temp_open() != NULL); /* No handle is lost by a refusal. */
    s3_files_release();
    CHECK(os_remove("/note.txt"));
    CHECK(os_space(&again, &total));
    CHECK_EQ(again, available);
    /* A long file goes with one write to each table, its name with another. */
    file = os_open("/long.bin", OS_WRITE);
    for (unsigned i = 0; i < 12; ++i)
        CHECK(os_write(file, data, sizeof data));
    CHECK(os_close(file));
    unsigned before = model.writes;
    CHECK(os_remove("/long.bin"));
    CHECK(model.writes - before <= 4);
    CHECK(os_space(&again, &total));
    CHECK_EQ(again, available);
    CHECK(file_storable("/a/b c.txt") && file_storable("/") && !file_storable("/a?b") && !file_storable("/a/b."));
    CHECK(os_rename("/EMPTY.TXT", "/Empty.txt") && names("/", "Empty.txt") == 1 && !names("/", "EMPTY.TXT"));
    CHECK(!os_rename("/Empty.txt", "/Empty.txt") && os_error() == OS_EXISTS);
    CHECK(!os_rename("/Empty.txt", "/docs") && os_error() == OS_EXISTS);
    if (!wide)
        return s3_files_release();
    /* Without FSInfo the count goes on in steps, and follows the changes. */
    s3_files_release();
    memset(files_disk.info, 0, sizeof files_disk.info);
    CHECK(!volume_space(&again, &total) && os_error() == OS_OK);
    reader = os_open("/late.txt", OS_WRITE);
    CHECK(os_write(reader, data, sizeof data) && os_close(reader));
    unsigned steps = 1, reads = model.reads;
    while (!volume_space(&again, &total)) {
        CHECK_EQ(os_error(), OS_OK);
        CHECK(model.reads - reads <= 6 && ++steps < 400);
        reads = model.reads;
    }
    CHECK(steps > 100);
    CHECK_EQ(again, available - 2); /* Three clusters more and one KB rounded. */
    model.disconnected = true;
    s3_files_release();
    CHECK(!volume_space(&again, &total) && os_error() == OS_NO_CARD);
    s3_files_release();
}

/* Many sectors at once, on clusters that lie in one piece and on scattered ones. */
static void scratch_runs(bool wide, bool scattered)
{
    enum { LARGE = 20000 };
    static uint8_t is[LARGE], want[LARGE], from[LARGE];
    files_fixture(wide);
    uint8_t before[sizeof files_disk.fat];
    if (scattered)
        for (unsigned i = 9; i < 40; i += 1 + i % 5)
            for (unsigned copy = 0; copy < 2; ++copy)
                memset(files_disk.fat[copy] + i * (wide ? 4 : 2), 0xff, wide ? 4 : 2);
    memcpy(before, files_disk.fat, sizeof before);
    for (unsigned i = 0; i < LARGE; ++i)
        from[i] = (uint8_t)(i * 13 + i / 512);
    os_file_t *f = s3_temp_open();
    CHECK(f && os_write(f, from, LARGE));
    CHECK(scattered ? model.runs > 4 : model.runs == 2); /* 39 sectors */
    memcpy(want, from, LARGE);
    CHECK(s3_temp_read(f, 0, is, LARGE) && !memcmp(is, want, LARGE));
    uint32_t seed = 7;
    unsigned size = LARGE;
    for (unsigned i = 0; i < 400; ++i) {
        seed = seed * 1103515245 + 12345;
        unsigned at = seed / 65536 % size, n = seed / 256 % 5000;
        if (i % 3 == 0)
            at &= ~511u;
        if (n > LARGE - at)
            n = LARGE - at;
        CHECK(os_seek(f, at));
        if (i % 4 == 3) {
            CHECK(os_read(f, is, n) == n && !memcmp(is, want + at, n));
            continue;
        }
        const uint8_t *source = from + seed / 1024 % (LARGE - n + 1);
        CHECK(os_write(f, source, n));
        memcpy(want + at, source, n);
    }
    CHECK(s3_temp_read(f, 0, is, LARGE) && !memcmp(is, want, LARGE));
    CHECK(os_close(f) && !memcmp(before, files_disk.fat, sizeof before));
    /* It gets its name with everything in it, and a file that has one is written as before. */
    f = s3_temp_open();
    CHECK(f && os_write(f, from, 7000) && s3_temp_finish(f, "/run.bin"));
    f = os_open("/run.bin", OS_READ);
    CHECK(f && os_read(f, is, LARGE) == 7000 && !memcmp(is, from, 7000) && os_close(f));
    unsigned runs = model.runs;
    f = os_open("/run.bin", OS_WRITE);
    CHECK(f && os_write(f, from, 3000) && os_close(f) && model.runs == runs);
    CHECK(os_remove("/run.bin") && !memcmp(before, files_disk.fat, sizeof before));
    /* No room for all of it: none of it stays taken. Only the large FAT32 one has an end. */
    if (TEST_FAT > 1 && wide) {
        f = s3_temp_open();
        for (unsigned i = 0; i < TEST_CLUSTERS * 512 / LARGE + 1 && f && os_write(f, from, LARGE); ++i)
            ;
        CHECK(os_error() == OS_FULL && !os_write(f, from, 1) && !os_close(f));
        CHECK(!memcmp(before, files_disk.fat, sizeof before));
    }
    s3_files_release();
    CHECK(!model.fault && !model.started);
    /* The card goes at any of its sectors. */
    unsigned all = 0;
    for (unsigned cut = 0; cut <= all; ++cut) {
        files_fixture(wide);
        model.fail_write = cut;
        f = s3_temp_open();
        bool wrote = f && os_write(f, from, 6000);
        CHECK(wrote || os_error() == OS_NO_CARD);
        bool closed = f && os_close(f);
        if (!cut)
            all = model.writes;
        CHECK((wrote && closed) == !cut);
        s3_files_release();
        CHECK(!model.fault && !model.started);
    }
    CHECK(all > 12);
}

static void temporary(bool wide)
{
    files_fixture(wide);
    uint8_t before[sizeof files_disk.fat];
    memcpy(before, files_disk.fat, sizeof before);
    os_entry_t entry;
    uint8_t body[1050] = {1, 2, 3, [513] = 0x7d};
    os_file_t *f = s3_temp_open();
    CHECK(f && os_write(f, body, sizeof body));
    CHECK(!os_look("/voice.wav", &entry) && os_error() == OS_NOT_FOUND);
    CHECK(s3_temp_finish(f, NULL));
    CHECK(!memcmp(before, files_disk.fat, sizeof before));
    /* A swap page replaces a complete sector. With a cold cache there
     * is no read of its old contents. A partial write still needs them. */
    f = os_open("", OS_TEMP);
    CHECK(f && os_write(f, body, sizeof body));
    uint8_t sector[512], copy[sizeof body];
    memset(sector, 0x5a, sizeof sector);
    CHECK(s3_temp_read(f, 0, copy, sizeof copy));
    volume_wipe();
    unsigned reads = model.reads;
    CHECK(os_seek(f, 0) && os_write(f, sector, sizeof sector));
    CHECK_EQ(model.reads, reads);
    CHECK(s3_temp_read(f, 0, copy, sizeof copy));
    CHECK(!memcmp(copy, sector, sizeof sector));
    CHECK(!memcmp(copy + 512, body + 512, sizeof body - 512));
    volume_wipe();
    reads = model.reads;
    CHECK(os_seek(f, 1) && os_write(f, body, 512));
    CHECK(model.reads > reads);
    CHECK(s3_temp_read(f, 0, copy, sizeof copy));
    CHECK_EQ(copy[0], 0x5a);
    CHECK(!memcmp(copy + 1, body, 512));
    CHECK(!memcmp(copy + 513, body + 513, sizeof body - 513));
    CHECK(os_close(f));
    CHECK(!memcmp(before, files_disk.fat, sizeof before));
    f = s3_temp_open();
    CHECK(f && os_write(f, body, sizeof body));
    CHECK(!s3_temp_finish(f, "/INFO.txt"));
    CHECK_EQ(os_error(), OS_EXISTS);
    CHECK(os_look("/info.txt", &entry) && entry.size == 15);
    CHECK(!memcmp(before, files_disk.fat, sizeof before));
    f = s3_temp_open();
    CHECK(f && os_write(f, body, sizeof body));
    s3_files_release();
    CHECK(!memcmp(before, files_disk.fat, sizeof before));
    f = s3_temp_open();
    CHECK(f && os_write(f, body, sizeof body));
    CHECK(os_seek(f, 0) && os_write(f, "ABC", 3));
    /* Read back before it has a name, wherever it stands and across the end
     * of a sector. The writing goes on after "ABC". */
    uint8_t back[600];
    CHECK(s3_temp_read(f, 0, back, sizeof back) && !memcmp(back, "ABC", 3) && !back[3]);
    CHECK(s3_temp_read(f, 1000, back, 50) && s3_temp_read(f, sizeof body, back, 0));
    CHECK(!s3_temp_read(f, 1001, back, 50) && !s3_temp_read(f, UINT32_MAX, back, 2));
    CHECK(os_write(f, "D", 1) && s3_temp_read(f, 0, back, 5) && !memcmp(back, "ABCD", 5));
    CHECK(s3_temp_finish(f, "/voice.wav"));
    CHECK(!s3_temp_read(f, 0, back, 1));
    s3_files_release();
    CHECK(os_look("/voice.wav", &entry) && entry.size == sizeof body);
    f = os_open("/voice.wav", OS_READ);
    CHECK(!s3_temp_finish(f, NULL) && !s3_temp_read(f, 0, back, 1));
    CHECK(f && os_read(f, body, sizeof body) == sizeof body && !memcmp(body, "ABCD", 5));
    CHECK(os_close(f));
    s3_files_release();
}

/* What the owner gave an app that declares its hosts: one file for an id,
 * read line by line for the app, and nothing left when the app goes. */
static void allowed(bool wide)
{
    files_fixture(wide);
    static char text[RULES_ACCOUNT + 8], out[RULES_ACCOUNT + 8], digest[RULES_DIGEST + 1];
    char value[RULES_VALUE + 1];
    memset(digest, 'd', RULES_DIGEST);
    CHECK_EQ(access_load("weather-of-15ch", out, sizeof out), -1);
    CHECK(!access_field("weather-of-15ch", digest, "user", value, sizeof value));
    /* The longest file: eight fields of the longest name and value. */
    int n = snprintf(text, sizeof text, "agreed %s\n", digest);
    for (int i = 0; i < 8; ++i)
        n += snprintf(text + n, sizeof text - (size_t)n, "abcdefghijklmn%c%s=%0256d\n", 'a' + i,
                      i & 1 ? "*" : "", i);
    CHECK(access_store("weather-of-15ch", text));
    CHECK_EQ(access_load("weather-of-15ch", out, RULES_ACCOUNT), n);
    CHECK(!strcmp(out, text));
    for (int i = 0; i < 8; ++i) {
        char typed[] = "abcdefghijklmna";
        typed[14] = (char)('a' + i);
        /* Every other one is a secret. */
        CHECK_EQ(access_field("weather-of-15ch", digest, typed, value, sizeof value), !(i & 1));
        CHECK((i & 1) || (strlen(value) == 256 && value[255] == '0' + i));
        CHECK(!access_field("weather-of-15ch", digest, typed, value, 256));
    }
    CHECK(!access_field("weather-of-15ch", digest, "agreed", value, sizeof value));
    /* Not below another word, nor without one. */
    digest[0] = 'e';
    CHECK(!access_field("weather-of-15ch", digest, "abcdefghijklmna", value, sizeof value));
    CHECK(access_store("weather-of-15ch", "user=ann\n"));
    CHECK(!access_field("weather-of-15ch", digest, "user", value, sizeof value));
    /* A line that never ends. */
    snprintf(text, sizeof text, "agreed %s\nuser=%0600d\nb=1\n", digest, 1);
    CHECK(access_store("weather-of-15ch", text));
    CHECK(!access_field("weather-of-15ch", digest, "b", value, sizeof value));
    snprintf(text, sizeof text, "agreed %s\nuser=ann\nb=1\n", digest);
    CHECK(access_store("weather-of-15ch", text));
    CHECK(access_field("weather-of-15ch", digest, "b", value, sizeof value) && !strcmp(value, "1"));
    /* A save cut between its two renames: the app still reads what was there. */
    volume_private = true;
    CHECK(os_rename("/accounts/weather-of-15ch.net", "/accounts/weather-of-15ch.old"));
    volume_private = false;
    value[0] = 0;
    CHECK(access_load("weather-of-15ch", out, sizeof out) > 0 && !strcmp(out, text));
    CHECK(access_field("weather-of-15ch", digest, "user", value, sizeof value) && !strcmp(value, "ann"));
    CHECK(access_store("weather-of-15ch", text));
    CHECK(access_field("weather-of-15ch", digest, "b", value, sizeof value) && !strcmp(value, "1"));
    /* Beside an official service's own file of the same id. */
    CHECK(profile_store("news", "[profile]\nname=Tech\n"));
    CHECK(access_store("news", text));
    CHECK_EQ(profile_load("news.ini", out, sizeof out), 20);
    /* Ids that are none, and too much text. */
    CHECK(!access_store("", text) && !access_store("../info", text) && !access_store(NULL, text));
    CHECK(!access_store("Weather", text) && !access_store("abcdefghijklmnop", text));
    memset(text, 'x', RULES_ACCOUNT);
    text[RULES_ACCOUNT] = 0;
    CHECK(!access_store("news", text));
    CHECK(access_load("news", out, sizeof out) > 0);
    CHECK(!os_open("/accounts/news.net", OS_READ));
    /* The app is removed: its file goes and the others stay. */
    CHECK(access_store("news", ""));
    CHECK_EQ(access_load("news", out, sizeof out), -1);
    CHECK_EQ(profile_load("news.ini", out, sizeof out), 20);
    CHECK(access_load("weather-of-15ch", out, sizeof out) > 0);
    volume_private = true;
    os_entry_t e;
    CHECK(!os_look("/accounts/news.net", &e) && !os_look("/accounts/news.old", &e) &&
          !os_look("/accounts/news.new", &e));
    volume_private = false;
    s3_files_release();
}

/* An app is removed: of its files in /accounts nothing may stay, whatever a
 * cut save has left, and the files of the others do. */
static void removed(bool wide)
{
    static const char *const left[] = {"shop.net", "shop.new", "shop.old", "shop.had", "shop.hnw", "shop.hol",
                                       "news.ini", "news.tmp", "news.bak", "shop-2.net", "newsy.had"};
    enum { GO = 9, LEFT = sizeof left / sizeof *left };
    os_entry_t e;
    files_fixture(wide);
    /* A folder is not made only to take a file away. */
    CHECK(access_remove("shop") && profile_store("news", ""));
    CHECK(!accounts_docker());
    volume_private = true;
    CHECK(!os_look("/accounts", &e) && os_error() == OS_NOT_FOUND);
    volume_private = false;
    /* Each of them alone, then all but each. */
    for (unsigned round = 0; round < 2 * GO; ++round) {
        char at[32];
        s3_files_release();
        files_fixture(wide);
        volume_private = true;
        CHECK(os_make_folder("/accounts"));
        for (unsigned i = 0; i < LEFT; ++i) {
            if (i < GO && (i == round % GO) != (round < GO))
                continue;
            snprintf(at, sizeof at, "/accounts/%s", left[i]);
            os_file_t *f = os_open(at, OS_WRITE);
            CHECK(f && os_write(f, "token*=t\n", 9) && os_close(f));
        }
        volume_private = false;
        CHECK(access_remove("shop") && profile_store("news", ""));
        volume_private = true;
        for (unsigned i = 0; i < LEFT; ++i) {
            snprintf(at, sizeof at, "/accounts/%s", left[i]);
            CHECK(os_look(at, &e) == (i >= GO));
        }
        volume_private = false;
    }
    s3_files_release();
}

/* Docker's certificates are the owner's own files, and the question before
 * the app goes names them only if one is there. */
static void certificates(bool wide)
{
    static const struct {
        const char *file;
        bool counts;
    } files[] = {
        {"dock1.ca", true}, {"dock8.crt", true}, {"DOCK2.KEY", true}, {"dock0.ca", false}, {"dock9.ca", false},
        {"dock1.pem", false}, {"dock1.ca2", false}, {"dock12.ca", false}, {"docker.ini", false}, {"dock", false},
    };
    for (unsigned i = 0; i < sizeof files / sizeof *files; ++i) {
        char at[32];
        files_fixture(wide);
        snprintf(at, sizeof at, "/accounts/%s", files[i].file);
        volume_private = true;
        CHECK(os_make_folder("/accounts"));
        os_file_t *f = os_open(at, OS_WRITE);
        CHECK(f && os_write(f, "x", 1) && os_close(f));
        volume_private = false;
        CHECK_EQ(accounts_docker(), files[i].counts);
        CHECK(!volume_private);
        s3_files_release();
    }
}

/* The owner's word on a section, the copy of it that shows what an update
 * changed, and the end of both. */
static void agreed(bool wide)
{
    files_fixture(wide);
    static const char one[] = "fserver\0ftoken*\0H{server}\0aX-Key: {token}\0";
    static const char two[] = "fserver\0ftoken*\0H{server}\0hcdn.example.com\0aX-Key: {token}\0";
    static char work[RULES_ACCOUNT], text[RULES_ACCOUNT], had[RULES_SECTION + 1];
    const char *id = "weather-of-15ch";
    char digest[RULES_DIGEST + 1];
    CHECK(access_store(id, "server=a.example.com\ntoken*=t\n"));
    CHECK(access_load(id, text, sizeof text) > 0 && !access_before(id, text, had));
    CHECK(access_agree(id, one, sizeof one, work));
    for (size_t i = 0; i < sizeof work; ++i)
        CHECK(!work[i]);
    CHECK(access_load(id, text, sizeof text) > 0);
    access_digest(one, sizeof one, digest);
    CHECK(rules_agreed(text, digest));
    CHECK_EQ(access_before(id, text, had), sizeof one);
    CHECK(!memcmp(had, one, sizeof one));
    /* A copy that is not what the word says is not shown. */
    CHECK(access_keep(id, two, sizeof two) && !access_before(id, text, had));
    CHECK(access_keep(id, one, sizeof one - 1) && !access_before(id, text, had));
    CHECK(access_keep(id, "", 0) && !access_before(id, text, had));
    CHECK(access_agree(id, two, sizeof two, work));
    CHECK(access_load(id, text, sizeof text) > 0 && access_before(id, text, had) == sizeof two);
    CHECK(strstr(text, "\nserver=a.example.com\ntoken*=t\n"));
    CHECK(!access_keep("../info", one, sizeof one) && access_had("../info", had, sizeof had) == -1);
    CHECK(!access_keep(id, one, RULES_SECTION + 1));
    CHECK(access_remove(id));
    CHECK_EQ(access_load(id, text, sizeof text), -1);
    CHECK_EQ(access_had(id, had, sizeof had), -1);
    volume_private = true;
    os_entry_t e;
    CHECK(!os_look("/accounts/weather-of-15ch.net", &e) && !os_look("/accounts/weather-of-15ch.had", &e));
    volume_private = false;
    CHECK(access_remove(id));
    s3_files_release();
}

#define WORD "agreed 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
static const char *form_section;
static bool form(const char *old, const char *lines, int result, const char *want)
{
    static char out[RULES_ACCOUNT];
    int e = access_form(form_section, old, lines, out);
    return e == result && (e || !strcmp(out, want));
}

/* A form's lines into the account's text. */
static void forms(void)
{
    static const char section[] = "fserver?\0fcdn?\0fuser?\0ftoken*\0fkey?*\0fall!\0H{server}\0h{cdn}\0"
                                  "aAuthorization: Basic {user,token:basic}\0";
    form_section = section;
    CHECK(rules_section(section, sizeof section) == sizeof section);
    /* In the section's order, secrets marked, empty ones left out. */
    CHECK(form("", "all=1\ntoken=t\nuser=a=b\nkey=\n", 0, "user=a=b\ntoken*=t\nall=1\n"));
    CHECK(form(WORD "token*=t\n", "", 0, WORD "token*=t\n"));
    CHECK(form(WORD "token*=t\nkey*=k", "key=", 0, WORD "token*=t\n"));
    CHECK(form(WORD "token*=t\nkey*=k", "key=n\ntoken=m", 0, WORD "token*=m\nkey*=n\n"));
    CHECK(form("token*=t\n", "token=", OS_DENIED, ""));
    CHECK(form("", "token", OS_DENIED, ""));
    /* What the section does not declare is dropped from the file and
     * refused in the form. */
    CHECK(form("gone*=x\ntoken*=t\nold=1\n", "user=a", 0, "user=a\ntoken*=t\n"));
    CHECK(form("gone*=x\ntoken*=t\n", "gone=y", OS_DENIED, ""));
    /* A secret stays one, and a value saved in the open that is one now
     * is kept as one. */
    CHECK(form("user*=a\ntoken=t\n", "all=0", 0, "user*=a\ntoken*=t\nall=0\n"));
    CHECK(form("user*=a\ntoken*=t\n", "user=b", 0, "user=b\ntoken*=t\n"));
    /* A server that gets the account changes only with every secret typed
     * again. Another one is free. */
    CHECK(form("server=a.example\ntoken*=t\n", "server=b.example", OS_CHANGED, ""));
    CHECK(form("server=a.example\ntoken*=t\n", "server=", OS_CHANGED, ""));
    CHECK(form("token*=t\n", "server=a.example", OS_CHANGED, ""));
    CHECK(form("server=a.example\ntoken*=t\nkey*=k\n", "server=b.example\ntoken=n", OS_CHANGED, ""));
    CHECK(form("server=a.example\ntoken*=t\nkey*=k\n", "server=b.example\ntoken=n\nkey=", 0,
               "server=b.example\ntoken*=n\n"));
    CHECK(form("server=a.example\ntoken*=t\n", "server=a.example", 0, "server=a.example\ntoken*=t\n"));
    CHECK(form("cdn=a.example\ntoken*=t\n", "cdn=b.example", 0, "cdn=b.example\ntoken*=t\n"));
    /* A server is a host, and never a secret. */
    CHECK(form("token*=t\n", "cdn=10.0.0.1", OS_DENIED, ""));
    CHECK(form("cdn*=a.example\ntoken*=t\n", "", OS_DENIED, ""));
    /* A colon would end the user's name in the header. */
    CHECK(form("", "user=a:b\ntoken=t", OS_DENIED, ""));
    CHECK(form("agreed 12\ntoken*=t\n", "", OS_DENIED, ""));

    /* Any lines give a text the rules read back, or a refusal. */
    static const char *const bits[] = {"server", "cdn", "user", "token", "key", "all", "agreed ", "=", "=", "\n",
                                       "\n", "a.example", "*", "1", "x", "\r", "0", ":"};
    uint32_t seed = 1;
    unsigned accepted = 0;
    static char out[RULES_ACCOUNT];
    for (int round = 0; round < 60000; ++round) {
        static char text[2][RULES_ACCOUNT];
        for (int k = 0; k < 2; ++k) {
            strcpy(text[k], k ? "" : "token*=t\n");
            for (int i = 0; i < 12; ++i) {
                seed = seed * 1103515245 + 12345;
                strcat(text[k], bits[(seed >> 16) % (sizeof bits / sizeof *bits)]);
            }
        }
        if (access_form(section, text[0], text[1], out))
            continue;
        ++accepted;
        size_t n;
        bool secret;
        CHECK(rules_value(out, "token", 5, &n, &secret) && secret);
        const char *value = rules_value(out, "server", 6, &n, &secret);
        size_t host;
        uint16_t port;
        CHECK(!value || (!secret && rules_host(value, n, &host, &port)));
        CHECK(!strchr(out, '\r') || strchr(text[0], '\r'));
        CHECK(!access_form(section, out, "", text[0]) && !strcmp(text[0], out));
    }
    CHECK(accepted > 100);
}

/* The system's private files (svc/accounts.c): profiles kept whole under
 * /accounts and Chat's /chat.txt, which no app call reaches. */
static void accounts(bool wide)
{
    files_fixture(wide);
    char out[128];
    os_entry_t e;
    CHECK_EQ(profile_load("news.ini", out, sizeof out), -1);
    /* The fixture's own /chat.txt, which read_volume finds hidden. */
    CHECK(files_chat(out, sizeof out));
    CHECK(!os_open("/notes.txt", OS_READ) && os_error() == OS_NOT_FOUND);
    CHECK(profile_store("news", "[profile]\nname=Tech\n"));
    CHECK_EQ(os_error(), OS_NOT_FOUND); /* the app's last error kept */
    CHECK_EQ(profile_load("news.ini", out, sizeof out), 20);
    CHECK(!strcmp(out, "[profile]\nname=Tech\n"));
    /* Replaced whole, nothing left beside it. */
    CHECK(profile_store("news", "[profile]\nname=Two\n"));
    CHECK_EQ(profile_load("news.ini", out, sizeof out), 19);
    CHECK_EQ(profile_load("news.ini", out, 10), -2);
    CHECK_EQ(profile_load("NEWS.INI", out, sizeof out), 19);
    CHECK_EQ(profile_load("news.in", out, sizeof out), -1);
    CHECK_EQ(profile_load("../info.txt", out, sizeof out), -1);
    CHECK(!profile_store("paint", "x"));
    /* A save cut after the old file stepped aside comes back first. */
    volume_private = true;
    CHECK(os_rename("/accounts/news.ini", "/accounts/news.bak"));
    os_file_t *f = os_open("/chat.txt", OS_WRITE);
    CHECK(f && os_write(f, "url=https://chat.example.test\n", 30) && os_close(f));
    volume_private = false;
    s3_files_release();
    CHECK_EQ(profile_load("news.ini", out, sizeof out), 19);
    CHECK_EQ(profile_load("news.in", out, sizeof out), -1);
    CHECK(profile_store("mail", "[profile]\nname=Home\n"));
    CHECK(profile_store("news", "[profile]\nname=Three\n"));
    CHECK_EQ(profile_load("news.ini", out, sizeof out), 21);
    CHECK(files_chat(out, sizeof out) && !strcmp(out, "url=https://chat.example.test\n"));
    /* An empty text removes the profile. */
    CHECK(profile_store("mail", ""));
    CHECK_EQ(profile_load("mail.ini", out, sizeof out), -1);
    /* Apps see none of it. */
    CHECK(!os_look("/accounts", &e) && !os_look("/chat.txt", &e));
    CHECK(!os_open("/accounts/news.ini", OS_READ));
    CHECK(!os_make_folder("/accounts"));
    os_folder_t *d = os_folder_open("/");
    CHECK(d);
    while (d && os_folder_next(d, &e))
        CHECK(strcasecmp(e.name, "accounts") && strcasecmp(e.name, "chat.txt"));
    if (d)
        os_folder_close(d);
    s3_files_release();
    /* The VPN profiles: missing, read whole, too long, and never an app's. */
    CHECK_EQ(vpn_read_profile(VPN_WIREGUARD, out, 64), 0);
    volume_private = true;
    /* The fixture's card already holds the folder, as "vpn" over the alias PUBLIC. */
    CHECK(os_look("/vpn", &e) && e.folder && !os_make_folder("/vpn") && os_error() == OS_EXISTS);
    f = os_open("/vpn/wg0.conf", OS_WRITE);
    CHECK(f && os_write(f, "[Interface]\n", 12) && os_close(f));
    CHECK(!os_look("/vpn~1", &e) && !os_look("/vpn./wg0.conf", &e));
    volume_private = false;
    s3_files_release();
    CHECK_EQ(vpn_read_profile(VPN_WIREGUARD, out, 64), 12);
    CHECK(!memcmp(out, "[Interface]\n", 12));
    CHECK_EQ(vpn_read_profile(VPN_WIREGUARD, out, 11), -1);
    CHECK_EQ(vpn_read_profile(VPN_OPENVPN, out, 64), 0);
    CHECK_EQ(vpn_read_profile(VPN_TAILSCALE, out, 64), -1);
    CHECK(!os_look("/vpn", &e) && !os_open("/vpn/wg0.conf", OS_READ) && !os_make_folder("/vpn"));
    s3_files_release();
}

/* No format, exFAT and no card at all are told apart, also after one another. */
static void formats(void)
{
    uint32_t available, total;
    for (int wide = 0; wide < 2; ++wide) {
        files_fixture(wide);
        CHECK(os_space(&available, &total) && !s3_card_foreign());
        s3_files_release();

        uint8_t fat[512], *b = files_disk.boot;
        memcpy(fat, b, sizeof fat);
        /* A real exFAT boot sector: no FAT fields up to byte 63, then its own, and boot code. In
         * place of a partition table the code here looks like one that points at a FAT32. */
        memset(b, 0, 512);
        memcpy(b, "\xeb\x76\x90" "EXFAT   ", 11);
        b[108] = 9;
        b[109] = 8;
        b[110] = 1;
        b[450] = 12;
        b[454] = 1;
        b[458] = 100;
        b[510] = 0x55;
        b[511] = 0xaa;
        CHECK(!os_space(&available, &total) && os_error() == OS_FAILED);
        CHECK(s3_card_foreign() && !model.started);

        memset(b, 0, 512); /* Never formatted. */
        CHECK(!os_space(&available, &total) && s3_card_foreign());

        model.disconnected = true;
        CHECK(!os_space(&available, &total) && os_error() == OS_NO_CARD);
        CHECK(!s3_card_foreign());
        model.disconnected = false;
        CHECK(!os_space(&available, &total) && s3_card_foreign());

        memcpy(b, fat, sizeof fat);
        CHECK(os_space(&available, &total) && !s3_card_foreign());
        s3_files_release();
    }
}

static unsigned link_of(unsigned cluster)
{
    const uint8_t *fat = files_disk.fat[1];
    return files_disk.wide ? fat_le32(fat + cluster * 4) & 0x0fffffff : fat_le16(fat + cluster * 2);
}

/* Follows one chain of the disk itself, without the driver. */
static unsigned walk_chain(unsigned first, uint8_t *owners)
{
    unsigned count = 0, last = files_disk.wide ? 0x0ffffff8 : 0xfff8;
    for (unsigned c = first; c && c < last; c = link_of(c)) {
        CHECK(c >= 2 && c < TEST_CLUSTERS);
        if (c < 2 || c >= TEST_CLUSTERS || ++owners[c] > 1)
            break;
        ++count;
    }
    return count;
}

static void walk_folder(const uint8_t *sector, uint8_t *owners)
{
    for (const uint8_t *p = sector; p < sector + 512 && *p; p += 32) {
        if (*p == 0xe5 || *p == '.' || p[11] == 15)
            continue;
        unsigned first = fat_le16(p + 26), size = fat_le32(p + 28);
        unsigned count = walk_chain(first, owners);
        if (p[11] & 16) {
            for (unsigned c = first, i = 0; i < count; ++i, c = link_of(c))
                walk_folder(files_disk.cluster[c], owners);
        } else {
            CHECK_EQ(count, (size + 511) / 512);
        }
    }
}

/* Every cluster in use has one owner, and every owner a cluster in use. */
static unsigned clusters_used(void)
{
    uint8_t owners[TEST_CLUSTERS] = {0};
    unsigned count = 0;
    if (files_disk.wide) {
        unsigned n = walk_chain(2, owners);
        for (unsigned c = 2, i = 0; i < n; ++i, c = link_of(c))
            walk_folder(files_disk.cluster[c], owners);
    } else {
        walk_folder(files_disk.root[0], owners);
        walk_folder(files_disk.root[1], owners);
        CHECK(!memcmp(files_disk.fat[0], files_disk.fat[1], 512));
    }
    for (unsigned c = 2; c < TEST_CLUSTERS; ++c) {
        CHECK_EQ(owners[c], link_of(c) != 0);
        count += link_of(c) != 0;
    }
    return count;
}

/* The common disk has two names for one folder and for one file. */
static void clean_fixture(bool wide)
{
    files_fixture(wide);
    memset((wide ? files_disk.cluster[2] : files_disk.root[0]) + 96, 0, 96);
    if (!wide)
        for (unsigned i = 0; i < 2; ++i)
            memset(files_disk.fat[i] + 4, 0, 2);
}

static bool holds(const char *name_, const char *head, size_t head_size, char fill, size_t fills)
{
    char bytes[2400];
    os_file_t *f = os_open(name_, OS_READ);
    size_t size = f ? os_read(f, bytes, sizeof bytes) : 0;
    bool same = f && os_error() == OS_OK && size == head_size + fills &&
                !memcmp(bytes, head, head_size);
    for (size_t i = head_size; same && i < size; ++i)
        same = bytes[i] == fill;
    return f && os_close(f) && same;
}

enum { OLD = 15 };
static const char old[] = "Witaj, SumiOS!\n";

/* What an app leaves open: a new content is dropped, an addition stays. */
static void left_open(bool wide)
{
    char bytes[1300];
    memset(bytes, 'n', sizeof bytes);
    clean_fixture(wide);
    unsigned before = clusters_used();

    CHECK(!os_open("/named", OS_TEMP));
    os_file_t *scratch = os_open("", OS_TEMP);
    char sample[5];
    CHECK(scratch && os_write(scratch, bytes, 1200));
    CHECK(os_seek(scratch, 510) && os_write(scratch, "hello", 5));
    CHECK(os_seek(scratch, 510) && os_read(scratch, sample, 5) == 5);
    CHECK(!memcmp(sample, "hello", 5));
    CHECK(os_seek(scratch, 2048) && os_seek(scratch, 2043));
    CHECK(os_read(scratch, sample, 5) == 5 && !memcmp(sample, (char[5]){0}, 5));
    CHECK(os_close(scratch));
    CHECK_EQ(clusters_used(), before);

    /* Over an old file, with whole pages written and one waiting. */
    os_file_t *f = os_open("/info.txt", OS_WRITE);
    CHECK(f && os_write(f, bytes, sizeof bytes));
    s3_files_release();
    CHECK(holds("/info.txt", old, OLD, 0, 0));
    CHECK_EQ(clusters_used(), before);
    /* Opened, and nothing written. */
    CHECK(os_open("/info.txt", OS_WRITE));
    s3_files_release();
    CHECK(holds("/info.txt", old, OLD, 0, 0));
    CHECK_EQ(clusters_used(), before);

    /* A new file stays as the empty one that os_open made. */
    f = os_open("/new.txt", OS_WRITE);
    CHECK(f && os_write(f, bytes, sizeof bytes));
    s3_files_release();
    CHECK(holds("/new.txt", "", 0, 0, 0));
    CHECK_EQ(clusters_used(), before);

    /* A write that had failed on a card that still answers. */
    f = os_open("/info.txt", OS_WRITE);
    CHECK(f && os_write(f, bytes, sizeof bytes));
    CHECK(!os_seek(f, UINT32_MAX) && os_error() == OS_FULL);
    CHECK(!os_write(f, bytes, 1) && os_error() == OS_FULL);
    s3_files_release();
    CHECK(holds("/info.txt", old, OLD, 0, 0));
    CHECK_EQ(clusters_used(), before);

    /* An addition stays, to an old file and to a new one. */
    f = os_open("/info.txt", OS_APPEND);
    CHECK(f && os_write(f, bytes, sizeof bytes));
    s3_files_release();
    CHECK(holds("/info.txt", old, OLD, 'n', sizeof bytes));
    CHECK_EQ(clusters_used(), before + 2);
    f = os_open("/added.txt", OS_APPEND);
    CHECK(f && os_write(f, bytes, 600));
    s3_files_release();
    CHECK(holds("/added.txt", "", 0, 'n', 600));
    CHECK_EQ(clusters_used(), before + 4);
    /* One with a failed write is not kept in part. */
    f = os_open("/added.txt", OS_APPEND);
    CHECK(f && os_write(f, bytes, sizeof bytes) && !os_seek(f, UINT32_MAX));
    s3_files_release();
    CHECK(holds("/added.txt", "", 0, 'n', 600));
    CHECK_EQ(clusters_used(), before + 4);

    /* Several at once, their clusters taken in turns. */
    CHECK(os_remove("/added.txt"));
    os_file_t *writer = os_open("/info.txt", OS_WRITE), *made = os_open("/made.txt", OS_WRITE);
    os_file_t *adds = os_open("/new.txt", OS_APPEND), *temp = s3_temp_open();
    CHECK(writer && made && adds && temp);
    for (unsigned i = 0; i < 3; ++i)
        CHECK(os_write(writer, bytes, 400) && os_write(adds, bytes, 400) &&
              os_write(made, bytes, 400) && os_write(temp, bytes, 400));
    s3_files_release();
    CHECK(holds("/info.txt", old, OLD, 'n', sizeof bytes));
    CHECK(holds("/new.txt", "", 0, 'n', 1200));
    CHECK(holds("/made.txt", "", 0, 0, 0));
    CHECK_EQ(clusters_used(), before + 5);
    s3_files_release();
    CHECK(!model.fault && !model.started);
}

/* After a failed write os_close says so, and the old file stays. */
/* An app goes on as its other table: its temporary files stay, all else ends. */
static void other_table(bool wide)
{
    uint8_t bytes[1500], is[1500];
    os_entry_t e;
    clean_fixture(wide);
    unsigned before = clusters_used();
    for (unsigned i = 0; i < sizeof bytes; ++i)
        bytes[i] = (uint8_t)(i * 31 + i / 256);
    os_file_t *a = os_open("", OS_TEMP), *b = os_open("", OS_TEMP), *writer = os_open("/info.txt", OS_WRITE);
    os_folder_t *folder = os_folder_open("/");
    CHECK(a && b && folder && writer && os_write(writer, bytes, 700));
    CHECK(os_write(a, bytes, sizeof bytes) && os_write(b, bytes + 1, 600) && os_seek(a, 3));
    for (int i = 0; i < 2; ++i) {
        s3_files_release_named();
        CHECK(holds("/info.txt", old, OLD, 0, 0));
        CHECK(!os_folder_next(folder, &e) && !os_write(writer, bytes, 1));
        CHECK(os_read(a, is, sizeof is) == sizeof is - 3 && !memcmp(is, bytes + 3, sizeof is - 3) && os_seek(a, 3));
    }
    /* The two other places are free again, and only those. */
    os_file_t *c = os_open("", OS_TEMP), *d = os_open("/info.txt", OS_READ);
    CHECK(c && d && !os_open("", OS_TEMP) && os_error() == OS_FULL && os_close(c) && os_close(d));
    CHECK(os_write(b, bytes + 601, 400) && os_seek(b, 0) && os_read(b, is, 1000) == 1000);
    CHECK(!memcmp(is, bytes + 1, 1000) && os_close(b));
    s3_files_release();
    CHECK(!os_read(a, is, 1));
    CHECK_EQ(clusters_used(), before);
}

static void failed_write(bool wide)
{
    char bytes[1300];
    memset(bytes, 'n', sizeof bytes);
    clean_fixture(wide);
    unsigned before = clusters_used();
    os_file_t *f = os_open("/info.txt", OS_WRITE);
    CHECK(f && os_write(f, bytes, sizeof bytes));
    CHECK(!os_seek(f, UINT32_MAX) && os_error() == OS_FULL);
    CHECK(!os_close(f) && os_error() == OS_FULL);
    CHECK(holds("/info.txt", old, OLD, 0, 0));
    CHECK_EQ(clusters_used(), before);
    f = os_open("/info.txt", OS_WRITE);
    CHECK(f && os_write(f, bytes, 600) && !os_write(f, NULL, 1) && os_error() == OS_FAILED);
    CHECK(!os_close(f) && os_error() == OS_FAILED);
    CHECK(holds("/info.txt", old, OLD, 0, 0));
    CHECK_EQ(clusters_used(), before);
    /* The whole new file, closed, for comparison. */
    f = os_open("/info.txt", OS_WRITE);
    CHECK(f && os_write(f, bytes, sizeof bytes) && os_close(f));
    CHECK(holds("/info.txt", "", 0, 'n', sizeof bytes));
    CHECK_EQ(clusters_used(), before + 2);
    s3_files_release();

    /* The card itself refuses a write, and answers again afterwards. What was
     * taken for the new content may stay taken, but no file loses anything. */
    clean_fixture(wide);
    f = os_open("/info.txt", OS_WRITE);
    CHECK(f && os_write(f, bytes, 600));
    model.fail_write = model.writes + 1;
    CHECK(!os_write(f, bytes, sizeof bytes) && os_error() == OS_NO_CARD);
    CHECK(holds("/info.txt", old, OLD, 0, 0));
    CHECK(!os_write(f, bytes, 1) && !os_close(f) && os_error() == OS_NO_CARD);
    CHECK(holds("/info.txt", old, OLD, 0, 0));
    s3_files_release();
}

static void refused(bool ok)
{
    CHECK(!ok && os_error() == OS_NO_CARD);
}

/* The card lent to the USB drive: every call ends as without a card, and not
 * one byte moves on the bus the drive now owns. */
static void lent(bool wide)
{
    files_fixture(wide);
    os_entry_t entry;
    uint32_t size, total;
    char text[16];
    os_file_t *reader = os_open("/info.txt", OS_READ);
    CHECK(reader && !blocks_lend(true) && !blocks_lent());
    CHECK_EQ(os_read(reader, text, 5), 5);
    s3_files_release();

    reader = os_open("/info.txt", OS_READ);
    os_file_t *writer = os_open("/new.txt", OS_WRITE);
    os_folder_t *folder = os_folder_open("/");
    CHECK(reader && writer && folder && !blocks_lend(true));
    CHECK(os_write(writer, "abc", 3));
    /* The mount goes and the handles stay, as after a read error. */
    volume_release();
    CHECK(!model.started && blocks_lend(true) && blocks_lent());

    static files_disk_t before;
    before = files_disk;
    unsigned transfers = model.transfers;
    uint32_t generation = volume_generation;
    refused(os_look("/info.txt", &entry));
    refused(os_open("/info.txt", OS_READ));
    refused(os_open("/info.txt", OS_APPEND));
    refused(os_open("/more.txt", OS_WRITE));
    refused(os_folder_open("/"));
    refused(os_make_folder("/more"));
    refused(os_rename("/info.txt", "/more.txt"));
    refused(os_remove("/info.txt"));
    refused(os_space(&size, &total));
    refused(s3_temp_open());
    CHECK(profile_load("/accounts/mail.txt", text, sizeof text) <= 0);
    CHECK(!profile_store("mail", "user=ann\n"));
    refused(os_read(reader, text, 1));
    refused(os_seek(reader, 0));
    refused(os_write(writer, "d", 1));
    refused(os_folder_next(folder, &entry));
    uint8_t sector[SD_BYTES] = {0};
    CHECK(!blocks_start() && !blocks_read(0, sector) && !blocks_write(5, sector));
    blocks_stop();
    CHECK(!s3_card_foreign() && !volume_live() && volume_generation == generation);

    CHECK(blocks_lend(false) && !blocks_lent());
    CHECK_EQ(model.transfers, transfers);
    CHECK(!memcmp(&before, &files_disk, sizeof before));
    CHECK(os_look("/info.txt", &entry) && entry.size == 15);
    CHECK(volume_generation == generation + 1);
    refused(os_read(reader, text, 1));
    refused(os_folder_next(folder, &entry));
    refused(os_close(writer));
    /* Opened before, so it exists, without what was never closed. */
    CHECK(os_look("/new.txt", &entry) && !entry.size);
    s3_files_release();

    /* The release while lent leaves the bus alone as well. */
    CHECK(blocks_lend(true));
    transfers = model.transfers;
    s3_files_release();
    CHECK(model.transfers == transfers && !model.started && !model.fault);
    CHECK(blocks_lend(false) && os_look("/info.txt", &entry));
    s3_files_release();
}

/* The list of three profiles with Docker's files, where the first letter of
 * each file says whose it is. */
enum { PLACES = 8 }; /* PROFILES of direct.h */

static void docker_put(const char *file, char whose)
{
    char at[40], bytes[600];
    snprintf(at, sizeof at, "/accounts/%s", file);
    memset(bytes, whose, sizeof bytes);
    volume_private = true;
    os_file_t *f = os_open(at, OS_WRITE);
    CHECK(f && os_write(f, bytes, sizeof bytes) && os_close(f));
    volume_private = false;
}

static const char docker_list[] = "[profile]\r\nname=A\r\n# two\n[profile]\nname=B\n[profile]\nname=C\n";

static void docker_fixture(bool wide)
{
    static const char *const files[] = {"dock1.ca", "dock1.key", "dock2.ca", "dock2.crt", "dock2.key",
                                        "DOCK3.CA", "dock3.key", "dock4.crt"};
    s3_files_release();
    files_fixture(wide);
    CHECK(profile_store("docker", docker_list));
    for (unsigned i = 0; i < sizeof files / sizeof *files; ++i)
        docker_put(files[i], "AABBBCCD"[i]);
}

/* No profile has the file of another, whatever is missing. How many there
 * are, and in `whose` the letters of the list. */
static unsigned docker_right(char whose[PLACES + 2])
{
    static const char *const kinds[] = {"ca", "crt", "key"};
    char text[700], at[40];
    unsigned found = 0, n = 0;
    memset(whose, 0, PLACES + 2);
    int size = profile_load("docker.ini", text, sizeof text);
    for (const char *p = size > 0 ? text : ""; (p = strstr(p, "name=")); p += 5)
        whose[n++] = p[5];
    /* The owner's file for a fourth profile waits behind the list. */
    whose[n] = n ? 'D' : 0;
    for (unsigned i = 1; i <= PLACES; ++i)
        for (unsigned kind = 0; kind < 3; ++kind) {
            snprintf(at, sizeof at, "dock%u.%s", i, kinds[kind]);
            size = profile_load(at, text, sizeof text);
            if (size == -1)
                continue;
            CHECK(size == 600 && i <= n + 1 && text[0] == whose[i - 1] && text[599] == text[0]);
            ++found;
        }
    whose[n] = 0;
    return found;
}

static unsigned docker_names(void)
{
    volume_private = true;
    unsigned count = 0;
    os_entry_t e;
    os_folder_t *f = os_folder_open("/accounts");
    while (f && os_folder_next(f, &e))
        count += strncasecmp(e.name, "docker", 6) && (e.name[0] | 32) != 'h';
    if (f)
        os_folder_close(f);
    volume_private = false;
    return count;
}

static void docker_drop(bool wide)
{
    static char one[4096], two[4096];
    static const struct { unsigned n; const char *left; unsigned files; } cases[] = {{1, "BC", 6}, {2, "AC", 5}, {3, "AB", 6}};
    char whose[PLACES + 2];
    uint32_t there;
    for (unsigned i = 0; i < 3; ++i) {
        docker_fixture(wide);
        CHECK_EQ(docker_right(whose), 8);
        CHECK(accounts_drop(4, one, two, sizeof one) == OS_DENIED && docker_right(whose) == 8 && !strcmp(whose, "ABC"));
        CHECK_EQ(accounts_drop(cases[i].n, one, two, sizeof one), 0);
        CHECK_EQ(docker_right(whose), cases[i].files);
        CHECK(!strcmp(whose, cases[i].left) && docker_names() == cases[i].files);
    }
    /* To the last, which takes the list away. What belongs to nobody stays. */
    CHECK(!accounts_drop(1, one, two, sizeof one) && !accounts_drop(1, one, two, sizeof one));
    CHECK_EQ(profile_load("docker.ini", one, sizeof one), -1);
    CHECK(accounts_drop(1, one, two, sizeof one) == OS_DENIED && docker_names() == 1);
    CHECK(accounts_keys(&there) && there == docker_bit(1, DOCKER_CRT));
    s3_files_release();

    /* A write that fails, and the power that goes at each write. */
    for (unsigned n = 1; n <= 3; ++n)
        for (int power_cut = 0; power_cut < 2; ++power_cut) {
            unsigned writes = 0, whole = 0, gone = 0;
            for (unsigned cut = 0; cut <= writes; ++cut) {
                docker_fixture(wide);
                model.writes = 0;
                *(power_cut ? &model.last_write : &model.fail_write) = cut;
                int done = accounts_drop(n, one, two, sizeof one);
                s3_files_release();
                if (!cut)
                    writes = model.writes;
                model.last_write = model.fail_write = 0;
                CHECK(done == 0 || (cut && done == OS_FAILED_REQUEST));
                unsigned files = docker_right(whose);
                /* The answer tells what became of the list, but for a cut that nobody hears of. */
                bool stays = !strcmp(whose, "ABC");
                CHECK(stays || !strcmp(whose, cases[n - 1].left));
                CHECK(power_cut || stays == (done != 0) || !*whose);
                whole += stays && files == 8;
                gone += !stays && files == cases[n - 1].files;
                /* The next look clears up, and is right as well. */
                CHECK(accounts_keys(&there));
                files = docker_right(whose);
                if (split()) { /* Nobody writes to such a card, and nothing is mixed up on it. */
                    CHECK_EQ(files, (unsigned)__builtin_popcount(there));
                    s3_files_release();
                    continue;
                }
                CHECK_EQ(docker_names(), files);
                CHECK_EQ(files, (unsigned)__builtin_popcount(there));
                CHECK(stays == !strcmp(whose, "ABC"));
                /* And the same again goes through. */
                CHECK(accounts_drop(1, one, two, sizeof one) == 0 && docker_right(whose) == docker_names());
                CHECK(!strcmp(whose, stays ? "BC" : cases[n - 1].left + 1));
                s3_files_release();
                CHECK(!model.fault);
            }
            CHECK(writes > 20 && whole && gone);
        }
}

static void docker_key(bool wide)
{
    static char was[700], pem[DOCKER_PEM];
    uint32_t there;
    char whose[PLACES + 2];
    files_fixture(wide);
    CHECK(accounts_keys(&there) && !there && !accounts_docker());
    CHECK(accounts_key(1, DOCKER_CA, "", 0) && accounts_keys(&there) && !there);
    memset(pem, 'A', sizeof pem);
    CHECK(accounts_key(8, DOCKER_KEY, pem, sizeof pem) && accounts_docker());
    CHECK(accounts_keys(&there) && there == docker_bit(8, DOCKER_KEY));
    CHECK(accounts_key(8, DOCKER_KEY, "", 0) && accounts_keys(&there) && !there);
    /* A file that network.c would not take is none, but it is there. */
    volume_private = true;
    os_file_t *f = os_open("/accounts/dock1.ca", OS_WRITE);
    CHECK(f && os_close(f));
    f = os_open("/accounts/dock1.crt", OS_WRITE);
    CHECK(f && os_write(f, pem, sizeof pem) && os_write(f, "A", 1) && os_close(f));
    volume_private = false;
    CHECK(accounts_keys(&there) && !there && accounts_docker());
    s3_files_release();
    /* A cut leaves the old file or the new one, whole. */
    for (int power_cut = 0; power_cut < 2; ++power_cut) {
        unsigned writes = 0, news = 0, olds = 0;
        for (unsigned cut = 0; cut <= writes; ++cut) {
            docker_fixture(wide);
            memset(pem, 'x', sizeof pem);
            model.writes = 0;
            *(power_cut ? &model.last_write : &model.fail_write) = cut;
            bool ok = accounts_key(2, DOCKER_CRT, pem, 650);
            s3_files_release();
            if (!cut)
                writes = model.writes;
            CHECK(ok || cut);
            model.last_write = model.fail_write = 0;
            CHECK(accounts_keys(&there) && there & docker_bit(2, DOCKER_CRT));
            int n = profile_load("dock2.crt", was, sizeof was);
            CHECK((n == 650 && was[0] == 'x' && was[649] == 'x') || (n == 600 && was[0] == 'B' && was[599] == 'B'));
            news += n == 650;
            olds += n == 600;
            CHECK(!ok || n == 650);
            CHECK_EQ(docker_names(), 8);
            if (split()) {
                s3_files_release();
                continue;
            }
            /* Even one that waits for its place goes with its own profile. */
            CHECK(!accounts_drop(1, was, pem, sizeof was));
            n = profile_load("dock1.crt", was, sizeof was);
            CHECK(n == 650 || (n == 600 && was[0] == 'B'));
            s3_files_release();
        }
        CHECK(writes > 5 && news && olds);
    }
    /* The card goes. */
    docker_fixture(wide);
    model.disconnected = true;
    CHECK(!accounts_keys(&there) && !accounts_key(1, DOCKER_CA, "x", 1) && accounts_drop(1, was, pem, sizeof was));
    model.disconnected = false;
    CHECK(docker_right(whose) == 8 && !strcmp(whose, "ABC"));
    s3_files_release();
}

/* The keys of SSH logins: slots on the card, and a list that names them. */
static void ssh_make(uint8_t key[SSH_KEY], char whose)
{
    memset(key, whose, SSH_KEY);
    key[32] ^= 0x80; /* not the same halves */
}

static size_t ssh_name(char *out, unsigned slot, char whose)
{
    uint8_t key[SSH_KEY];
    char tail[SSH_KEY_TAIL + 1];
    ssh_make(key, whose);
    ssh_key_tail(key + 32, tail);
    return (size_t)snprintf(out, 80, "[profile]\nname=%c\nkey=%u %s\n", whose, slot, tail);
}

static bool ssh_has(unsigned slot, char whose)
{
    uint8_t want[SSH_KEY], got[SSH_KEY], none[SSH_KEY] = {0};
    ssh_make(want, whose);
    memset(got, 7, sizeof got);
    if (accounts_ssh_load(slot, want + 32, got)) {
        CHECK(!memcmp(got, want, SSH_KEY));
        return true;
    }
    CHECK(!memcmp(got, none, SSH_KEY));
    return false;
}

/* How many files of keys are there, whole or not. */
static unsigned ssh_files(void)
{
    volume_private = true;
    unsigned count = 0;
    os_entry_t e;
    os_folder_t *f = os_folder_open("/accounts");
    while (f && os_folder_next(f, &e))
        count += !strncasecmp(e.name, "ssh", 3) && e.name[3] != '.'; /* not the list */
    if (f)
        os_folder_close(f);
    volume_private = false;
    return count;
}

static void ssh_put(const char *file, const void *bytes, size_t size)
{
    volume_private = true;
    os_file_t *f = os_open(file, OS_WRITE);
    CHECK(f && os_write(f, bytes, size) && os_close(f));
    volume_private = false;
}

static void ssh_slots(bool wide)
{
    static char text[4096], list[2000];
    uint8_t key[SSH_KEY];
    files_fixture(wide);
    CHECK(!ssh_has(1, 'a') && accounts_ssh_tidy(text, sizeof text)); /* no folder yet */
    for (unsigned i = 0; i < SSH_KEY_SLOTS; ++i) {
        ssh_make(key, (char)('a' + i));
        CHECK_EQ(accounts_ssh_put(key), i + 1);
    }
    CHECK(!accounts_ssh_put(key) && ssh_files() == SSH_KEY_SLOTS);
    /* Each opens for its own public half only, and no slot is outside. */
    for (unsigned i = 0; i < SSH_KEY_SLOTS; ++i)
        for (unsigned j = 0; j < SSH_KEY_SLOTS; ++j)
            CHECK(ssh_has(i + 1, (char)('a' + j)) == (i == j));
    CHECK(!ssh_has(0, 'a') && !ssh_has(SSH_KEY_SLOTS + 1, 'a'));
    /* The list keeps those it names, and a name in a comment is none. */
    size_t n = ssh_name(list, 3, 'c');
    n += ssh_name(list + n, 16, 'p');
    snprintf(list + n, sizeof list - n, "# key=5\nkey=99 x\n");
    CHECK(profile_store("ssh", list) && accounts_ssh_tidy(text, sizeof text));
    CHECK(ssh_files() == 2 && ssh_has(3, 'c') && ssh_has(16, 'p'));
    for (unsigned i = 0; i < sizeof text; ++i)
        CHECK(!text[i]);
    /* The first free slot is taken, also after what a cut left. */
    ssh_put("/accounts/ssh1.ken", "x", 1);
    ssh_put("/accounts/SSH2.KEO", "x", 1);
    ssh_put("/accounts/ssh3.ken", "x", 1);
    ssh_make(key, 'z');
    CHECK(accounts_ssh_put(key) == 4 && ssh_has(4, 'z'));
    /* Files that are no keys of ours, a list that cannot be read. */
    ssh_put("/accounts/ssh17.key", "x", 1);
    ssh_put("/accounts/ssh01.key", "x", 1);
    ssh_put("/accounts/ssh5.pem", "x", 1);
    CHECK(!accounts_ssh_tidy(text, 8) && ssh_has(3, 'c') && ssh_has(4, 'z'));
    CHECK(accounts_ssh_tidy(text, sizeof text) && ssh_files() == 5 && !ssh_has(4, 'z'));
    /* A short file, and a long one. */
    ssh_make(key, 'c');
    ssh_put("/accounts/ssh3.key", key, SSH_KEY - 1);
    CHECK(!ssh_has(3, 'c'));
    ssh_put("/accounts/ssh3.key", list, SSH_KEY + 1);
    CHECK(!ssh_has(3, 'c'));
    ssh_put("/accounts/ssh3.key", key, SSH_KEY);
    CHECK(ssh_has(3, 'c'));
    /* Without a card nothing is taken for an empty list. */
    s3_files_release();
    model.disconnected = true;
    CHECK(!accounts_ssh_put(key) && !ssh_has(3, 'c') && !accounts_ssh_tidy(text, sizeof text));
    model.disconnected = false;
    CHECK(ssh_has(3, 'c') && ssh_has(16, 'p'));
    /* No program and no listing gets to them. */
    os_entry_t e;
    CHECK(!os_look("/accounts/ssh3.key", &e) && !os_open("/accounts/ssh3.key", OS_READ));
    /* With the app all go. */
    CHECK(profile_store("ssh", "") && accounts_ssh_tidy(NULL, 0));
    CHECK_EQ(ssh_files(), 3);
    s3_files_release();
}

/* The buffers of the card after a key went through them. */
static void ssh_traces(bool wide)
{
    uint8_t key[SSH_KEY], got[SSH_KEY];
    files_fixture(wide);
    for (unsigned i = 0; i < SSH_KEY; ++i)
        key[i] = (uint8_t)(i * 37 + 11);
    /* Where they are: open files are in the table of files.c, with the bytes
     * near the beginning, and a key is at the start of its file. */
    const uint8_t *places[4];
    os_file_t *open[3] = {os_open("/info.txt", OS_READ), os_open("/new.txt", OS_WRITE), os_open("/other.txt", OS_WRITE)};
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(open[i]);
        places[i + 1] = (const uint8_t *)open[i];
    }
    CHECK(os_write(open[1], "a", 1) && os_write(open[2], "b", 1));
    for (unsigned i = 0; i < 3; ++i)
        CHECK(os_close(open[i]));
    places[0] = volume_read(0);
    CHECK(places[0]);
    unsigned slot = accounts_ssh_put(key);
    for (int turn = 0; turn < 2; ++turn) {
        for (unsigned i = 0; i < 4; ++i)
            for (unsigned at = 0; at + 16 <= 512; ++at)
                CHECK(memcmp(places[i] + at, key, 16));
        CHECK(accounts_ssh_load(slot, key + 32, got) && !memcmp(got, key, SSH_KEY));
    }
    s3_files_release();
}

/* The change of a list: a second host gets a key, and the first one goes with
 * its own. The power goes at each write. */
static void ssh_cut(bool wide)
{
    static char text[4096], before[200], after[200];
    uint8_t key[SSH_KEY];
    ssh_name(before, 1, 'a');
    ssh_name(after, 2, 'b');
    for (int power_cut = 0; power_cut < 2; ++power_cut) {
        unsigned writes = 0, olds = 0, news = 0;
        for (unsigned cut = 0; cut <= writes; ++cut) {
            s3_files_release();
            files_fixture(wide);
            ssh_make(key, 'a');
            CHECK(accounts_ssh_put(key) == 1 && profile_store("ssh", before));
            s3_files_release();
            model.writes = 0;
            *(power_cut ? &model.last_write : &model.fail_write) = cut;
            ssh_make(key, 'b');
            unsigned slot = accounts_ssh_put(key);
            /* As settings.c: the list is saved only with a key that is there. */
            bool saved = slot == 2 && ssh_has(2, 'b') && profile_store("ssh", after);
            if (saved)
                accounts_ssh_tidy(text, sizeof text);
            s3_files_release();
            if (!cut)
                writes = model.writes;
            CHECK(saved || cut);
            model.last_write = model.fail_write = 0;
            for (int look = 0; look < 2; ++look) {
                int n = profile_load("ssh.ini", text, sizeof text);
                bool was = n > 0 && !strcmp(text, before), new = n > 0 && !strcmp(text, after);
                CHECK(was != new);
                /* The key that the list names is there and whole. */
                CHECK(was ? ssh_has(1, 'a') : ssh_has(2, 'b'));
                if (look)
                    olds += was, news += new;
                if (split())
                    break;
                CHECK(accounts_ssh_tidy(text, sizeof text));
                CHECK_EQ(ssh_files(), 1);
            }
            CHECK(!model.fault);
        }
        CHECK(writes > 10 && news && olds);
    }
    s3_files_release();
}

static bool put(const char *target, bool replace)
{
    os_file_t *f = replace ? s3_temp_open() : os_open(target, OS_WRITE);
    return f && os_write(f, "CAPP", 4) && (replace ? s3_temp_replace(f, target) : os_close(f));
}

/* Each way a package comes, goes or changes is told once, and nothing else is. */
static void packages_change(bool wide)
{
    files_fixture(wide);
    s3_files_packages();
    CHECK(os_make_folder("/apps") && put("/apps/notes.txt", false) && put("/apps/my app", true));
    CHECK(os_make_folder("/apps/old.app") && os_remove("/apps/old.app"));
    CHECK(!s3_files_packages());
    CHECK(put("/apps/tally.app", true) && s3_files_packages() && !s3_files_packages()); /* New, */
    CHECK(put("/apps/tally.app", true) && s3_files_packages());                       /* replaced, */
    CHECK(put("/apps/tally.app", false) && s3_files_packages());                      /* and by an app. */
    CHECK(put("/apps/A longer name of it.app", true) && s3_files_packages());
    CHECK(os_rename("/apps/tally.app", "/apps/tally.txt") && s3_files_packages());
    CHECK(os_rename("/apps/tally.txt", "/apps/Tally counter.app") && s3_files_packages());
    CHECK(os_rename("/apps/Tally counter.app", "/tally.app") && s3_files_packages());
    CHECK(os_remove("/apps/A longer name of it.app") && s3_files_packages());
    /* Reading, and a write that is given up, change nothing. */
    os_file_t *f = os_open("/tally.app", OS_READ);
    CHECK(f && os_close(f));
    f = s3_temp_open();
    CHECK(f && os_write(f, "CAPP", 4) && os_close(f));
    CHECK(!s3_files_packages());
    s3_files_release();
}

int main(void)
{
    if (TEST_FAT > 1) { /* The large disk is for what needs more than one sector of links. */
        for (int i = 0; i < 4; ++i)
            scratch_runs(i & 1, i & 2);
        elsewhere();
#ifdef S3_LARGE_DISK
        begins();
#endif
        for (int what = 0; what < WORKS; ++what)
            power(false, what);
        moved(false);
        TEST_END();
    }
    left_open(false);
    left_open(true);
    other_table(false);
    other_table(true);
    failed_write(false);
    failed_write(true);
    lent(false);
    lent(true);
    accounts(false);
    accounts(true);
    allowed(false);
    allowed(true);
    removed(false);
    removed(true);
    certificates(false);
    certificates(true);
    docker_drop(false);
    docker_drop(true);
    docker_key(false);
    docker_key(true);
    ssh_slots(false);
    ssh_slots(true);
    ssh_traces(false);
    ssh_traces(true);
    ssh_cut(false);
    ssh_cut(true);
    packages_change(false);
    packages_change(true);
    agreed(false);
    agreed(true);
    forms();
    read_volume(false);
    read_volume(true);
    failure();
    formats();
    write_volume(false);
    write_volume(true);
    temporary(false);
    temporary(true);
    for (int i = 0; i < 4; ++i)
        scratch_runs(i & 1, i & 2);
    interrupted();
    for (int what = 0; what < WORKS; ++what) {
        power(false, what);
        power(true, what);
    }
    CHECK(both[RENAME] && both[MOVE]);
    moved(false);
    moved(true);
    portal(false);
    portal(true);
    TEST_END();
}
