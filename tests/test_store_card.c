/* A removable FAT volume. The fake digest compares every byte with the expected
 * package so these tests need neither PSA nor network access. */
#include <string.h>
#include <strings.h>

#include "files.h"
#include "system/catalog.h"
#include "system/store_card.h"
#include "test.h"

enum { SIZE = 9156 };
typedef union {
    os_package_t head;
    uint8_t bytes[SIZE];
} package_t;
typedef struct {
    char name[64];
    package_t data;
    uint32_t size, at;
} file_t;

static file_t files[5];
static uint32_t mount = 1, serial = 80;
static bool locked, no_dir, bad_read, bad_write, bad_close, bad_move, bad_remove;
static os_error_t status;
static link_app_t app = {.id = "test", .version = "1.0", .size = SIZE, .api = 4};
static package_t package;
static uint32_t hashed;

static file_t *find(const char *path)
{
    for (unsigned i = 0; i < 5; i++)
        if (!strcasecmp(files[i].name, path))
            return &files[i];
    return NULL;
}

os_error_t files_store_enter(uint32_t *epoch, uint32_t *card)
{
    CHECK(!locked);
    if (status != OS_OK)
        return status;
    if (*epoch && *epoch != mount)
        return OS_FAILED;
    locked = true;
    *epoch = mount;
    *card = serial;
    return OS_OK;
}

void files_store_leave(void)
{
    CHECK(locked);
    locked = false;
}

bool files_store_folder(void)
{
    CHECK(locked);
    return !no_dir;
}

bool files_store_list(void (*visit)(void *, const char *), void *arg)
{
    CHECK(locked);
    for (unsigned i = 0; i < 5; i++)
        if (files[i].name[0])
            visit(arg, files[i].name + 6);
    return !no_dir;
}

void *files_store_open(const char *path, bool create, uint32_t *size)
{
    CHECK(locked);
    file_t *f = find(path);
    if (create) {
        if (f || !(f = find("")))
            return NULL;
        strcpy(f->name, path);
        f->size = 0;
    } else if (f) {
        *size = f->size;
    }
    if (f)
        f->at = 0;
    return f;
}

bool files_store_read(void *file, void *data, size_t size)
{
    file_t *f = file;
    CHECK(locked);
    if (bad_read || size > f->size - f->at)
        return false;
    memcpy(data, f->data.bytes + f->at, size);
    f->at += size;
    return true;
}

bool files_store_write(void *file, const void *data, size_t size)
{
    file_t *f = file;
    CHECK(locked);
    if (bad_write || size > SIZE - f->size)
        return false;
    memcpy(f->data.bytes + f->size, data, size);
    f->size += size;
    return true;
}

bool files_store_close(void *file, bool mounted)
{
    CHECK(file && locked == mounted);
    return mounted && !bad_close;
}

bool files_store_exists(const char *path)
{
    CHECK(locked);
    return find(path) != NULL;
}

bool files_store_seal(void *file, const char *path)
{
    return files_store_close(file, true) && find(path) == file;
}

bool files_store_move(const char *from, const char *to)
{
    file_t *f = find(from);
    CHECK(locked && f);
    if (bad_move || find(to))
        return false;
    strcpy(f->name, to);
    return true;
}

bool files_store_remove(const char *path)
{
    file_t *f = find(path);
    CHECK(locked && f);
    if (bad_remove)
        return false;
    *f = (file_t){0};
    return true;
}

static store_card_info_t lookup(void)
{
    store_card_info_t info;
    CHECK(store_card_list(&app, 1, &info));
    return info;
}

static bool verify(void *arg, const void *bytes, size_t n)
{
    CHECK(locked);
    if (!bytes)
        return hashed == SIZE && !arg;
    CHECK(n && n <= CATALOG_SECTOR && hashed + n <= SIZE);
    if (memcmp(package.bytes + hashed, bytes, n))
        return false;
    hashed += n;
    return true;
}

static void prepare(void)
{
    package.head = (os_package_t){
        .magic = OS_PACKAGE_MAGIC, .format = OS_PACKAGE_FORMAT, .header = sizeof(os_package_t),
        .size = SIZE, .api = 4, .app = OS_APP_DATA + 256, .code = 512, .code_end = SIZE,
        .id = "test", .name = "Test", .version = "1.0",
    };
    strcpy(package.head.version, app.version);
}

static void stream(store_card_t *ctx, const store_card_info_t *old)
{
    hashed = 0;
    package.head.crc = catalog_crc(0, package.bytes + 16, SIZE - 16);
    CHECK(store_card_start(ctx, &app, old));
    CHECK(store_card_piece(ctx, package.bytes, 11));
    CHECK(store_card_piece(ctx, package.bytes + 11, SIZE - 11));
    CHECK_EQ(ctx->done, SIZE);
}

int main(void)
{
    store_card_info_t old;
    store_card_t ctx;
    prepare();
    status = OS_NO_CARD;
    CHECK(!store_card_list(&app, 1, &old));
    status = OS_FAILED;
    CHECK_EQ(lookup().state, STORE_CARD_ERROR);
    status = OS_OK;
    no_dir = true;
    CHECK_EQ(lookup().state, STORE_CARD_ERROR);
    no_dir = false;
    old = lookup();
    CHECK_EQ(old.state, STORE_CARD_MISSING);
    CHECK(!store_card_remove(app.id, &old));
    strcpy(app.id, "../test");
    CHECK(!store_card_start(&ctx, &app, &old));
    strcpy(app.id, "test");
    serial++;
    CHECK(!store_card_start(&ctx, &app, &old));
    serial--;
    strcpy(files[0].name, "/apps/SUMI-TEST-0.TMP");
    CHECK(store_card_start(&ctx, &app, &old));
    CHECK(strcmp(ctx.temp, "/apps/sumi-test-0.tmp"));
    store_card_cancel(&ctx);
    CHECK(files[0].name[0]);
    stream(&ctx, &old);
    strcpy(find(ctx.temp)->name, "/apps/moved.tmp");
    strcpy(files[2].name, ctx.temp);
    CHECK(!store_card_finish(&ctx, verify, NULL));
    CHECK(files[2].name[0]); /* An unrelated file replaced the download. */
    files[1].name[0] = files[2].name[0] = 0;
    strcpy(files[0].name, "/apps/test.app"); /* Never a Store file. */
    CHECK(store_card_start(&ctx, &app, &old));
    CHECK(!store_card_piece(&ctx, package.bytes, SIZE + 1));
    CHECK(!find(ctx.temp));
    CHECK(store_card_start(&ctx, &app, &old));
    CHECK(store_card_piece(&ctx, package.bytes, 20));
    CHECK(!store_card_finish(&ctx, verify, NULL));
    CHECK(!find(ctx.temp));
    CHECK(store_card_start(&ctx, &app, &old));
    bad_write = true;
    CHECK(!store_card_piece(&ctx, package.bytes, SIZE));
    bad_write = false;
    stream(&ctx, &old);
    store_card_cancel(&ctx);
    CHECK(!find(ctx.temp));
    stream(&ctx, &old);
    mount++;
    CHECK(!store_card_finish(&ctx, verify, NULL));
    CHECK(find(ctx.temp)); /* An identically named file on another mount is untouched. */
    file_t *orphan = find(ctx.temp);
    stream(&ctx, &old);
    CHECK(find(ctx.temp) != orphan);
    store_card_cancel(&ctx);
    CHECK(orphan->name[0]);
    *orphan = (file_t){0};
    stream(&ctx, &old);
    CHECK(!store_card_finish(&ctx, verify, &ctx)); /* Digest mismatch. */
    stream(&ctx, &old);
    find(ctx.temp)->data.bytes[SIZE - 1]++;
    package.bytes[SIZE - 1]++; /* Digest matches the bytes, but the CRC is wrong. */
    CHECK(!store_card_finish(&ctx, verify, NULL));
    for (int i = 0; i < 4; i++) {
        prepare();
        if (i == 0)
            package.head.api++;
        if (i == 1)
            package.head.id[0] = 'z';
        if (i == 2)
            package.head.version[0] = '9';
        if (i == 3)
            package.head.size--;
        stream(&ctx, &old);
        CHECK(!store_card_finish(&ctx, verify, NULL));
    }
    prepare();
    stream(&ctx, &old);
    CHECK(store_card_finish(&ctx, verify, NULL));
    CHECK_EQ(ctx.crc, package.head.crc);
    old = lookup();
    CHECK_EQ(old.state, STORE_CARD_OWNED);
    CHECK_EQ(old.crc, ctx.crc);
    CHECK(store_card_name(files[1].name + 6, app.id, old.crc));
    files[1].name[6] = 'S';
    CHECK_EQ(lookup().state, STORE_CARD_FOREIGN);
    CHECK(!store_card_remove(app.id, &old));
    files[1].name[6] = 's';
    files[1].data.bytes[SIZE - 1]++;
    CHECK(!store_card_remove(app.id, &old));
    CHECK(!store_card_start(&ctx, &app, &old));
    files[1].data.bytes[SIZE - 1]--;
    strcpy(app.version, "2.0");
    prepare();
    bool *faults[] = {&bad_close, &bad_read, &bad_move};
    for (int i = 0; i < 3; i++) {
        stream(&ctx, &old);
        *faults[i] = true;
        CHECK(!store_card_finish(&ctx, verify, NULL));
        *faults[i] = false;
        CHECK_EQ(lookup().crc, old.crc);
    }
    stream(&ctx, &old);
    strcpy(files[4].name, "/apps/sumi-test-00000000.app");
    CHECK(!store_card_finish(&ctx, verify, NULL));
    CHECK_EQ(lookup().state, STORE_CARD_FOREIGN);
    CHECK(files[4].name[0]);
    files[4].name[0] = 0;
    stream(&ctx, &old);
    CHECK(store_card_finish(&ctx, verify, NULL));
    CHECK(!store_card_remove(app.id, &old));
    old = lookup();
    CHECK(!strcmp(old.version, "2.0"));
    serial++;
    CHECK(!store_card_remove(app.id, &old));
    serial--;
    bad_remove = true;
    CHECK(!store_card_remove(app.id, &old));
    bad_remove = false;
    CHECK(store_card_remove(app.id, &old));
    CHECK_EQ(lookup().state, STORE_CARD_MISSING);
    old = lookup();
    stream(&ctx, &old);
    CHECK(store_card_finish(&ctx, verify, NULL));
    old = lookup();
    strcpy(app.version, "3.0");
    prepare();
    stream(&ctx, &old);
    bad_remove = true;
    CHECK(store_card_finish(&ctx, verify, NULL));
    bad_remove = false;
    CHECK_EQ(lookup().state, STORE_CARD_FOREIGN);
    CHECK(!store_card_remove(app.id, &old)); /* Both survived a cleanup failure. */
    CHECK(!strcmp(files[0].name, "/apps/test.app"));
    CHECK(!locked);
    TEST_END();
}
