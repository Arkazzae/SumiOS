/* The card lent to a computer and taken back, with the real file layer, card
 * driver, drive class, USB driver, player, transfer, FTP card files and
 * account files. The computer is msc_host.c, the card card_model.c. */
#define s3_files_lend real_lend
#include "../card/files.c"
#undef s3_files_lend
#include "msc_host.h"
#include "files_disk.h"
#include "silence.h"
#include "test.h"
#include "../drive.h"
#include "../app.h"
#include "../playback.h"
#include "../store.h"
#include "../transfer.h"
#include "../voice.h"
#include "../card/blocks.h"
#include "../card/read.h"
#include "../net/portal.h"
#include "../usb/hid.h"
#include "../usb/otg.h"
#include "../../../components/system/src/files.h"
#include "../../../components/system/src/direct/direct.h"

/* --- What drive.c asks of the rest of the system --- */

static struct {
    bool hid, portal, voice, saving;
    const char *app;
} other = {.app = ""};
static s3_portal_view_t portal_view;
static voice_t memo;

bool s3_hid_pending(void) { return other.hid; }
bool s3_portal_pending(void) { return other.portal; }
const s3_portal_view_t *s3_portal(void) { return &portal_view; }
const voice_t *s3_voice(void)
{
    memo.state = other.voice ? VOICE_READY : VOICE_CLOSED;
    return &memo;
}
size_t s3_app_load(const char *id, const char *name, void *data, size_t size)
{
    (void)id; (void)name; (void)data; (void)size;
    abort();
}
bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    (void)id; (void)name; (void)data; (void)size;
    abort();
}
enum s3_storage s3_storage(void) { return other.saving ? S3_PENDING : S3_FLASH; }
const char *s3_app_id(void) { return other.app; }
void s3_app_deny(void) {}
bool os_time(os_time_t *out)
{
    (void)out;
    return false;
}
bool direct_app(const char *id) { return !strcmp(id, "mail"); }
void s3_update_begin(s3_update_t *u) { (void)u; }
update_error_t s3_update_feed(s3_update_t *u, const void *bytes, size_t size)
{
    (void)u, (void)bytes, (void)size;
    return UPDATE_OK;
}
update_error_t s3_update_end(s3_update_t *u)
{
    (void)u;
    return UPDATE_OK;
}
bool ota_feed(ota_stream_t *s, const void *bytes, size_t size)
{
    (void)s, (void)bytes, (void)size;
    return true;
}
bool ota_finish(ota_stream_t *s)
{
    (void)s;
    return true;
}

/* --- The table of files while it is lent --- */

static unsigned drive_size;
void *s3_files_lend(unsigned size);
static bool pattern; /* The part of the table that the drive did not ask for. */

void *s3_files_lend(unsigned size)
{
    void *p = real_lend(size);
    CHECK(!p || (uintptr_t)p % 8 == 0);
    if (p) {
        drive_size = size;
        pattern = true;
        for (unsigned i = 0; i < sizeof slots; ++i)
            if (((uint8_t *)p)[i])
                CHECK(!"the lent memory is not clear");
        memset((uint8_t *)p + size, 0xa5, sizeof slots - size);
    }
    return p;
}

static bool tail_whole(void)
{
    for (unsigned i = drive_size; i < sizeof slots; ++i)
        if (((uint8_t *)slots)[i] != 0xa5)
            return false;
    return true;
}

static bool clear(void)
{
    for (unsigned i = 0; i < sizeof slots; ++i)
        if (((uint8_t *)slots)[i])
            return false;
    return true;
}

/* --- One pass --- */

static uint32_t now = UINT32_MAX - 5000;
/* The computer has its answer and the drive has not run since. A reset or a
 * suspend right then hides from the drive that it was collected, and it warns
 * once too often. */
static bool answered, unseen;
static unsigned changes, most_bytes;
static bool swapped; /* Another card of the same size is in. */
static unsigned swapped_reads;
static bool (*program_sector)(uint32_t lba, const uint8_t bytes[512]);

static bool pass(void)
{
    link_drive_state_t was = s3_drive()->state;
    bool programming = model.program_busy && model.selected; /* CS stays low meanwhile */
    unsigned bytes = model.bytes;
    answered = false;
    bool changed = s3_drive_step(now++);
    changes += changed;
    if (was >= LINK_DRIVE_WAITING && was <= LINK_DRIVE_QUIET && model.bytes - bytes > most_bytes)
        most_bytes = model.bytes - bytes;
    CHECK(was == s3_drive()->state || changed);
    CHECK(!programming || model.started);
    CHECK(!model.fault);
    CHECK(usb_model_valid());
    if (swapped && blocks_lent())
        CHECK_EQ(model.reads, swapped_reads);
    if (blocks_lent() && pattern)
        CHECK(tail_whole());
    return changed;
}

static bool there(void)
{
    link_drive_state_t s = s3_drive()->state;
    return s == LINK_DRIVE_WAITING || s == LINK_DRIVE_ON || s == LINK_DRIVE_QUIET;
}

static bool computer_step(uint32_t unused)
{
    (void)unused;
    pass();
    return there();
}

static void wait_ms(unsigned ms)
{
    while (ms--)
        pass();
}

/* A computer may write the boot sector, the system never does. */
static bool program_any(uint32_t lba, const uint8_t bytes[512])
{
    CHECK(!swapped);
    if (lba == files_disk.start) {
        CHECK(blocks_lent());
        memcpy(files_disk.boot, bytes, 512);
        return true;
    }
    return program_sector(lba, bytes);
}

static void fresh(bool wide)
{
    files_fixture(wide);
    program_sector = model.program;
    model.program = program_any;
    usb_model_init();
    other.app = "";
    swapped = false;
    changes = 0;
}

/* --- What the computer has been told --- */

enum { TOLD = 32 };
static struct {
    uint32_t lba;
    uint8_t bytes[512];
    bool sure;
} told[TOLD];
static unsigned tolds;
static bool writing; /* A WRITE without its answer. */

static bool write_blocks(uint32_t lba, unsigned count, uint8_t *data)
{
    for (unsigned i = 0; i < tolds; ++i)
        if (told[i].lba - lba < count)
            told[i].sure = false;
    writing = true;
    answer_t a = host_blocks(true, lba, count, data);
    if (a.end != HOST_ENDED)
        return false;
    writing = false;
    answered = true;
    if (a.status)
        return false;
    for (unsigned k = 0; k < count; ++k) {
        unsigned i = 0;
        while (i < tolds && told[i].lba != lba + k)
            ++i;
        if (i == tolds && tolds < TOLD)
            ++tolds;
        CHECK(i < TOLD);
        told[i].lba = lba + k;
        told[i].sure = true;
        memcpy(told[i].bytes, data + k * 512, 512);
    }
    return true;
}

static bool run_command(const uint8_t *cdb, unsigned size, unsigned length, void *data)
{
    answer_t a = host_command(cdb, size, length != 0, length, data);
    return a.end == HOST_ENDED && !a.status;
}

static uint32_t table(void)
{
    return files_disk.start + files_disk.reserved + (files_disk.wide ? files_disk.fat_size : 0);
}

static uint8_t *entry_one(void)
{
    return files_disk.wide ? files_disk.fat[1] + 7 : files_disk.fat[0] + 3;
}

static uint8_t unclean(void) { return files_disk.wide ? 8 : 128; }
static uint8_t errors(void) { return files_disk.wide ? 4 : 64; }
static uint8_t *state_byte(void) { return files_disk.boot + (files_disk.wide ? 0x41 : 0x25); }

static bool dirty(void)
{
    return !(*entry_one() & unclean()) || (*state_byte() & 1);
}

static void set_marks(unsigned set)
{
    *entry_one() = set & 1 ? *entry_one() & ~unclean() : *entry_one() | unclean();
    *entry_one() = set & 2 ? *entry_one() & ~errors() : *entry_one() | errors();
    *state_byte() = (*state_byte() & ~1) | set >> 2;
}

static const uint8_t eject[6] = {0x1b, 0, 0, 0, 2}, ready[6];

/* Plugs it in, reads, marks the volume as in use, writes a file, takes the
 * marks away and ejects. False when something ended it before. */
static bool session(void)
{
    uint8_t data[4 * 512], size[8], inquiry[36];
    uint32_t base = files_disk.start, file = base + files_disk.data + 20 - 2;
    host = (host_t){.now = 0, .tag = 1, .cut_at = host.cut_at, .cut = host.cut};
    disk.sectors = files_disk.wide ? 1u << 26 : 16384;
    tolds = 0;
    writing = false;
    host_configure();
    static const uint8_t inquire[6] = {0x12, 0, 0, 0, 36}, capacity[10] = {0x25};
    if (!run_command(inquire, 6, 36, inquiry) || !run_command(ready, 6, 0, NULL) ||
        !run_command(capacity, 10, 8, size))
        return false;
    CHECK_EQ((uint32_t)size[0] << 24 | size[1] << 16 | size[2] << 8 | size[3], disk.sectors - 1);
    answer_t a = host_blocks(false, base, 1, data);
    if (a.end != HOST_ENDED || a.status)
        return false;
    data[files_disk.wide ? 0x41 : 0x25] |= 1;
    if (!write_blocks(base, 1, data))
        return false;
    a = host_blocks(false, table(), 1, data);
    if (a.end != HOST_ENDED || a.status)
        return false;
    data[files_disk.wide ? 7 : 3] &= ~unclean();
    if (!write_blocks(table(), 1, data))
        return false;
    for (unsigned i = 0; i < sizeof data; ++i)
        data[i] = i * 7 + i / 512;
    if (!write_blocks(file, 4, data))
        return false;
    memset(data, 0x3c, 512);
    if (!write_blocks(file + 1, 1, data))
        return false;
    a = host_blocks(false, table(), 1, data);
    if (a.end != HOST_ENDED || a.status)
        return false;
    data[files_disk.wide ? 7 : 3] |= unclean();
    if (!write_blocks(table(), 1, data))
        return false;
    a = host_blocks(false, base, 1, data);
    if (a.end != HOST_ENDED || a.status)
        return false;
    data[files_disk.wide ? 0x41 : 0x25] &= ~1;
    return write_blocks(base, 1, data) && run_command(eject, 6, 0, NULL);
}

/* --- After every way out --- */

static void after(void)
{
    CHECK(!s3_drive_pending());
    CHECK(s3_drive()->state != LINK_DRIVE_STARTING && !there());
    CHECK(!s3_drive()->writing && !s3_drive()->used);
    CHECK(usb_model_valid() && usb_model_restored());
    CHECK(!blocks_lent() && !lent && !used && clear());
    CHECK(!model.started && !model.fault && !volume_live());
    uint8_t bytes[512];
    for (unsigned i = 0; i < tolds; ++i)
        CHECK(!told[i].sure ||
              (model_sector(told[i].lba, bytes) && !memcmp(bytes, told[i].bytes, 512)));
    /* The card goes in again, or the fault is over. */
    model.disconnected = model.reject_write = model.program_busy = false;
    model.fail_at = 0;
    uint32_t generation_before = volume_generation;
    os_file_t *f = os_open("/info.txt", OS_READ);
    char text[16];
    CHECK(f && os_read(f, text, 15) == 15 && !memcmp(text, "Witaj, SumiOS!\n", 15) && os_close(f));
    CHECK_EQ(volume_generation, generation_before + 1);
    s3_files_release();
    /* The port is free for the next one. */
    static const otg_function_t next = {.setup = NULL};
    CHECK(otg_start(&next));
    otg_release();
    uint32_t calm = model.transfers;
    CHECK(!s3_drive_step(now) && !s3_drive_step(now + 100000) && model.transfers == calm);
    s3_drive_close();
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_OFF);
}

static bool over(unsigned ms)
{
    while (s3_drive_pending() && ms--)
        pass();
    return !s3_drive_pending();
}

static void end_with(link_drive_state_t state, link_drive_why_t why)
{
    CHECK(over(5000));
    CHECK_EQ(s3_drive()->state, state);
    CHECK_EQ(s3_drive()->why, why);
    after();
}

static void give(void)
{
    tolds = 0;
    s3_drive_give();
    CHECK(s3_drive_pending());
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_STARTING);
}

static bool given(void)
{
    give();
    for (unsigned i = 0; i < 3000 && s3_drive()->state == LINK_DRIVE_STARTING; ++i)
        pass();
    return there();
}

/* --- The tests --- */

static void whole(bool wide)
{
    fresh(wide);
    CHECK(given());
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_WAITING);
    CHECK(usb_model_connected() && blocks_lent());
    host.cut_at = 0;
    uint32_t begun = now;
    CHECK(session());
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_ON);
    CHECK(now - begun < 5000);
    CHECK_EQ(s3_drive()->written, 9 / 2);
    end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);

    /* Nobody came. */
    for (unsigned i = 0; i < 20; ++i) {
        CHECK(given());
        wait_ms(i * 7);
        CHECK(!s3_drive()->used);
        s3_drive_take();
        CHECK_EQ(s3_drive()->state, LINK_DRIVE_RETURNING);
        s3_drive_take();
        s3_drive_give();
        s3_drive_close();
        end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
    }
}

/* How long after the eject the port goes, with a computer that asks or not. */
static void ejected(void)
{
    for (unsigned asks = 0; asks < 2; ++asks) {
        fresh(false);
        host.cut_at = 0;
        CHECK(given() && session());
        uint32_t from = now;
        while (there() && now - from < 4000) {
            if (asks) {
                answer_t a = host_command(ready, 6, false, 0, NULL);
                CHECK(a.end != HOST_ENDED || a.status == 1);
                for (unsigned i = 0; i < 100 && there(); ++i)
                    pass();
            } else {
                pass();
            }
        }
        CHECK(now - from >= (asks ? 1900 : 290) && now - from <= (asks ? 2010 : 310));
        CHECK(!s3_drive()->used);
        end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
    }
}

static void bus_event(uint32_t bits)
{
    usb_model_event(bits);
    pass();
}

static void quiet(void)
{
    enum { SLEEP = 1 << 11 };
    fresh(false);
    CHECK(given());
    bus_event(SLEEP); /* No cable. */
    wait_ms(2999);
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_WAITING);
    pass();
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_QUIET);
    wait_ms(60000);
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_QUIET);
    bus_event(1u << 31);
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_WAITING);
    host = (host_t){.tag = 1};
    disk.sectors = 16384;
    host_configure();
    uint8_t block[512];
    CHECK(!host_blocks(false, 0, 1, block).status);
    CHECK(s3_drive()->state == LINK_DRIVE_ON && s3_drive()->used);
    bus_event(SLEEP);
    wait_ms(1000);
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_ON);
    bus_event(1u << 31);
    bus_event(SLEEP);
    wait_ms(2500);
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_ON);
    wait_ms(600);
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_QUIET);
    bus_event(1u << 31);
    CHECK_EQ(s3_drive()->state, LINK_DRIVE_ON);
    bus_event(SLEEP);
    wait_ms(3100);
    CHECK(s3_drive()->used);
    s3_drive_take();
    end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
}

/* Everything that has to be at rest, one after the other: too long, and
 * just in time. */
static void waits(void)
{
    static card_reader_t reader;
    static s3_update_t update;
    for (unsigned what = 0; what < 8; ++what)
        for (unsigned in_time = 0; in_time < 2; ++in_time) {
            fresh(false);
            for (unsigned on = 1; on < 2; --on) {
                other.hid = on && what == 0;
                other.portal = on && what == 1;
                portal_view.state = on && what == 2 ? USB_FAILED : USB_OFF;
                other.voice = on && what == 3;
                other.saving = on && what == 4;
                other.app = on && what == 5 ? "mail" : "";
                if (what == 6)
                    on ? s3_transfer_open(0) : s3_transfer_close();
                if (what == 7)
                    on ? card_update_begin(&reader, 0, &update) : card_stop(&reader);
                if (!on)
                    break;
                give();
                unsigned moved = model.transfers;
                wait_ms(in_time ? 1999 : 2000);
                CHECK(!blocks_lent() && model.transfers == moved);
                CHECK_EQ(s3_drive()->state, LINK_DRIVE_STARTING);
                if (!in_time) {
                    pass();
                    CHECK_EQ(s3_drive()->state, LINK_DRIVE_FAILED);
                    CHECK_EQ(s3_drive()->why, LINK_DRIVE_BUSY);
                }
            }
            if (!in_time) {
                after();
                continue;
            }
            wait_ms(200);
            CHECK_EQ(s3_drive()->state, LINK_DRIVE_WAITING);
            s3_drive_take();
            end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
        }

    /* Someone holds the card who does not let go. */
    fresh(false);
    uint32_t size;
    CHECK(s3_stream_open("/info.txt", &size));
    give();
    CHECK(over(100));
    CHECK(s3_drive()->state == LINK_DRIVE_FAILED && s3_drive()->why == LINK_DRIVE_BUSY);
    CHECK(!blocks_lent() && usb_model_restored() && s3_stream_read(0, &size, 4));
    s3_stream_close();
    after();

    /* The controller belongs to someone else, or does not start. */
    fresh(false);
    static const otg_function_t function = {.setup = NULL};
    CHECK(otg_start(&function));
    give();
    CHECK(over(3000));
    CHECK(s3_drive()->state == LINK_DRIVE_FAILED && s3_drive()->why == LINK_DRIVE_NO_USB);
    CHECK(!usb_model_restored() && !otg_start(&function));
    otg_release();
    after();
    fresh(false);
    usb_model_stuck(true, false);
    give();
    CHECK(over(3000));
    usb_model_stuck(false, false);
    end_with(LINK_DRIVE_FAILED, LINK_DRIVE_NO_USB);
    fresh(false);
    model.disconnected = true;
    give();
    end_with(LINK_DRIVE_FAILED, LINK_DRIVE_NO_CARD);
}

/* Taken back before the card was lent, while an update reader has it, also
 * after a run that found the volume marked. */
static void changed_mind(void)
{
    static card_reader_t reader;
    static s3_update_t update;
    fresh(false);
    for (unsigned passes = 0; passes < 40; passes += 13) {
        set_marks(0);
        CHECK(given());
        set_marks(1);
        s3_drive_take();
        end_with(LINK_DRIVE_BACK, LINK_DRIVE_TORN);
        card_update_begin(&reader, 0, &update);
        unsigned moved = model.transfers;
        uint32_t mounted = volume_generation;
        give();
        wait_ms(passes);
        CHECK_EQ(s3_drive()->state, LINK_DRIVE_STARTING);
        s3_drive_take();
        CHECK(!s3_drive_pending() && s3_drive()->state == LINK_DRIVE_OFF && !s3_drive()->why);
        CHECK(!s3_drive_step(now) && !blocks_lent() && !lent && clear());
        CHECK(blocks_reserved() && model.started && model.transfers == moved);
        CHECK_EQ(volume_generation, mounted);
        card_stop(&reader);
    }
}

/* The controller fails after the computer has only read, after it has
 * written, and in the middle of a write. */
static void usb_fails(void)
{
    for (unsigned did = 0; did < 3; ++did) {
        fresh(false);
        CHECK(given());
        host = (host_t){.tag = 1};
        disk.sectors = 16384;
        host_configure();
        uint8_t block[512], cbw[31] = "USBC";
        uint32_t lba = files_disk.data + 30 - 2;
        CHECK(!host_blocks(false, lba, 1, block).status);
        if (did == 1)
            CHECK(write_blocks(lba, 1, block));
        if (did == 2) {
            cbw[9] = 2;
            cbw[14] = 10;
            cbw[15] = 0x2a;
            cbw[19] = lba >> 8;
            cbw[20] = lba;
            cbw[23] = 1;
            CHECK_EQ(host_out(cbw, 31), USB_WIRE_TAKEN);
        }
        wait_ms(3); /* It sees that the answer was collected. */
        CHECK(s3_drive()->state == LINK_DRIVE_ON && s3_drive()->used);
        usb_model_stuck(true, true);
        usb_model_event(1u << 12);
        CHECK(over(5000));
        usb_model_stuck(false, false);
        if (did)
            end_with(LINK_DRIVE_BACK, LINK_DRIVE_TORN);
        else
            end_with(LINK_DRIVE_FAILED, LINK_DRIVE_NO_USB);
    }
}

/* Giving with a card that fails once at each transfer, then one that is gone
 * from there on, and taking back at each pass. */
static unsigned giving(bool wide)
{
    unsigned cases = 0;
    bool done = false;
    for (unsigned at = 1; !done; ++at) {
        fresh(wide);
        model.fail_at = at;
        bool good = given();
        done = model.transfers < at;
        ++cases;
        if (good) {
            s3_drive_take();
            end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
        } else {
            end_with(LINK_DRIVE_FAILED, LINK_DRIVE_NO_CARD);
        }
    }
    for (unsigned way = 0; way < 4; ++way)
        for (unsigned at = 0; at < 120; ++at) {
            fresh(wide);
            give();
            wait_ms(at);
            bool lend = blocks_lent(), up = there();
            if (way == 1)
                model.disconnected = true;
            if (way == 2)
                usb_model_stuck(true, true);
            if (way == 3 && up)
                usb_model_event(3u << 12);
            if (way == 1 || way == 2)
                wait_ms(200);
            if (way == 2 && there())
                bus_event(1u << 12);
            bool failed = s3_drive()->state == LINK_DRIVE_FAILED;
            if (!failed)
                s3_drive_take();
            CHECK(over(5000));
            usb_model_stuck(false, false);
            failed = s3_drive()->state == LINK_DRIVE_FAILED;
            CHECK(way || !failed);
            if (way == 1)
                CHECK(failed ? s3_drive()->why == LINK_DRIVE_NO_CARD
                             : s3_drive()->why == LINK_DRIVE_LOST);
            else if (way == 2)
                CHECK(failed && s3_drive()->why == LINK_DRIVE_NO_USB);
            else
                CHECK(s3_drive()->why == LINK_DRIVE_EJECTED);
            CHECK(lend || !up);
            CHECK(way == 1 || way == 2 || lend == (s3_drive()->state == LINK_DRIVE_BACK));
            after();
            ++cases;
        }
    return cases;
}

enum { TAKE, RESET, SLEEP, BROKEN, PULLED, PULLED_ASLEEP, ONCE, REFUSES, SLOW, OTHER_CARD,
       SWAPPED, PUT_BACK, EVENTS };
static unsigned what;
static bool in_hand; /* The card was programming then. */

static bool happens(void)
{
    unseen = answered;
    in_hand = card_model_busy();
    switch (what) {
    case TAKE:
        s3_drive_take();
        return true;
    case RESET:
        usb_model_event(1u << 12);
        return true;
    case SLEEP:
        usb_model_event(1u << 11);
        return true;
    case BROKEN:
        usb_model_stuck(true, true);
        usb_model_event(1u << 12);
        return true;
    case PULLED:
        model.disconnected = true;
        return false;
    case PULLED_ASLEEP:
        model.disconnected = true;
        usb_model_event(1u << 11);
        return true;
    case ONCE:
        model.fail_at = model.transfers + 1;
        return false;
    case REFUSES:
        model.reject_write = true;
        return false;
    case SLOW: /* Taken back while a block is being programmed. */
        model.program_busy = true;
        s3_drive_take();
        for (unsigned i = 0; i < 40; ++i)
            pass();
        model.program_busy = false;
        return true;
    case OTHER_CARD:
        model.standard = !model.standard;
        model.fail_at = model.transfers + 1;
        return false;
    case SWAPPED: /* The same size and the same content, and no error by itself. */
        swapped = true;
        swapped_reads = model.reads;
        card_model_insert(2);
        return false;
    case PUT_BACK:
        card_model_insert(0);
        return false;
    }
    return true;
}

static unsigned cuts(bool wide)
{
    unsigned at = 0, in_hands = 0;
    for (what = 0; what < EVENTS; ++what)
        for (at = 1;; ++at) {
            fresh(wide);
            CHECK(given());
            if (what == SWAPPED || what == PUT_BACK)
                model.slow = 80; /* So it also happens with a block in hand. */
            in_hand = false;
            host.cut = happens;
            host.cut_at = at;
            bool finished = session(), fired = !host.cut_at;
            host.cut_at = 0;
            if (finished && !fired) {
                end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
                break;
            }
            if (what == SLEEP && !finished) {
                wait_ms(3100);
                CHECK_EQ(s3_drive()->state, LINK_DRIVE_QUIET);
            }
            if (what == RESET && !finished) {
                wait_ms(50);
                CHECK(there());
            }
            if (what == OTHER_CARD && finished) /* It never needed the card again. */
                CHECK(model.transfers < model.fail_at);
            if (what == ONCE || what == PUT_BACK)
                CHECK(finished);
            in_hands |= in_hand << what;
            if (what == SWAPPED && finished) /* The same. */
                CHECK(model.powered);
            if (what == REFUSES && !finished)
                CHECK(there() && s3_drive()->state == LINK_DRIVE_ON);
            if (!finished && there())
                s3_drive_take();
            CHECK(over(5000));
            usb_model_stuck(false, false);
            if (what == OTHER_CARD)
                model.standard = !wide;
            link_drive_why_t why = s3_drive()->why;
            if (what == BROKEN && s3_drive()->state == LINK_DRIVE_FAILED)
                CHECK(why == LINK_DRIVE_NO_USB && !tolds);
            else if (finished)
                CHECK(why == LINK_DRIVE_EJECTED && s3_drive()->state == LINK_DRIVE_BACK);
            else if (why == LINK_DRIVE_LOST)
                CHECK(what == PULLED || what == PULLED_ASLEEP || what == OTHER_CARD ||
                      what == SWAPPED);
            else if (dirty())
                CHECK(why == LINK_DRIVE_TORN);
            else if (why == LINK_DRIVE_TORN)
                CHECK(writing || (what == BROKEN && tolds) ||
                      (unseen && (what == RESET || what == SLEEP)));
            else
                CHECK(!writing || !model.writes || what == TAKE || what == RESET || what == SLEEP);
            if (what == PULLED || what == PULLED_ASLEEP || what == SWAPPED)
                CHECK(finished || why == LINK_DRIVE_LOST);
            after();
        }
    CHECK(in_hands >> SWAPPED & 1 && in_hands >> PUT_BACK & 1);
    return at;
}

/* A card that does not say who it is, or wrongly, at the start and later. */
static void nameless(void)
{
    for (unsigned way = 0; way < 4; ++way) {
        fresh(false);
        if (way < 2) {
            *(way ? &model.no_cid : &model.bad_cid) = true;
            give();
            while (s3_drive_pending()) {
                pass();
                CHECK(usb_model_restored());
            }
            end_with(LINK_DRIVE_FAILED, LINK_DRIVE_NO_CARD);
            continue;
        }
        CHECK(given());
        host = (host_t){.tag = 1};
        disk.sectors = 16384;
        host_configure();
        uint8_t block[512];
        CHECK(!host_blocks(false, 0, 1, block).status);
        *(way == 3 ? &model.no_cid : &model.bad_cid) = true;
        model.fail_at = model.transfers + 1;
        unsigned reads = model.reads;
        host_blocks(false, 0, 1, block);
        CHECK(over(5000));
        CHECK(model.reads <= reads + 2); /* The mount afterwards. */
        end_with(LINK_DRIVE_BACK, LINK_DRIVE_LOST);
    }
}

/* A block that the card refuses twice. The computer hears of it, and the
 * drive goes on. */
static void refused_block(void)
{
    fresh(false);
    CHECK(given());
    host = (host_t){.tag = 1};
    disk.sectors = 16384;
    host_configure();
    uint8_t block[512] = {1}, sense[18];
    uint32_t lba = files_disk.data + 30 - 2;
    model.reject_write = true;
    CHECK_EQ(host_blocks(true, lba, 1, block).status, 1);
    CHECK_EQ(model.writes, 2);
    CHECK(run_command((const uint8_t[6]){3, 0, 0, 0, 18}, 6, 18, sense));
    CHECK(sense[2] == 3 && sense[12] == 0x0c && sense[6] == (uint8_t)lba);
    model.reject_write = false;
    CHECK(write_blocks(lba, 1, block));
    CHECK(there() && s3_drive()->used);
    s3_drive_take();
    end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
}

static void marked(bool wide)
{
    for (unsigned first = 0; first < 8; ++first)
        for (unsigned last = 0; last < 8; ++last) {
            fresh(wide);
            set_marks(first);
            CHECK(given());
            set_marks(last);
            s3_drive_take();
            end_with(LINK_DRIVE_BACK, last & ~first ? LINK_DRIVE_TORN : LINK_DRIVE_EJECTED);
        }
    /* Another file system is lent as well. The computer may format it. */
    fresh(wide);
    uint8_t boot[512];
    memcpy(boot, files_disk.boot, 512);
    memset(files_disk.boot, 0, 512);
    CHECK(!volume_ready() && s3_card_foreign());
    CHECK(given());
    memcpy(files_disk.boot, boot, 512);
    s3_drive_take();
    end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
    CHECK(given());
    memset(files_disk.boot, 0, 512);
    s3_drive_take();
    CHECK(over(100) && s3_drive()->why == LINK_DRIVE_EJECTED && s3_card_foreign());
    memcpy(files_disk.boot, boot, 512);
    after();
}

/* No code of the system reaches the bus or the lent table. */
static void alone(bool wide)
{
    static card_reader_t reader;
    static s3_update_t update;
    static ota_stream_t native;
    static uint8_t table_then[sizeof slots];
    static files_disk_t disk_then;
    fresh(wide);
    CHECK(os_make_folder("/music") && silent_file("/music/a.mp3", false, 16, 0) &&
          os_make_folder("/ftp") && silent_file("/ftp/up.bin", false, 4, 0));
    s3_files_release();

    /* A list that is being read, a paused song, and one that plays. */
    for (unsigned song = 0; song < 3; ++song) {
        s3_play_scan();
        CHECK(s3_play_scanning());
        for (unsigned i = 0; song && s3_play_scanning() && i < 100; ++i)
            s3_play_step();
        if (song == 2)
            s3_play_pause(false);
        for (unsigned i = 0; song == 2 && i < 10; ++i)
            s3_play_step();
        CHECK(song != 2 || live_stream());
        CHECK(song ? s3_play->count == 1 : !s3_play->count);
        give();
        CHECK(!s3_play_scanning() && !s3_play->count && !live_stream() && clear());
        /* It comes back before the card is lent. */
        if (song)
            s3_play_scan();
        for (unsigned i = 0; i < 100 && !there(); ++i)
            pass();
        CHECK(there() && !s3_play_scanning() && !s3_play->count && !streaming);
        s3_drive_take();
        end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
    }

    os_entry_t e;
    uint32_t free_kb, total, size;
    char text[64] = {0};
    os_file_t *f = os_open("/info.txt", OS_READ), *w = s3_temp_open();
    os_folder_t *folder = os_folder_open("/");
    transfer_t *job = file_start("up.bin", true, 4 * 104); /* svc/card.c for FTP */
    CHECK(f && w && folder && job && os_write(w, "abc", 3) && os_folder_next(folder, &e));
    CHECK(given());
    CHECK(blocks_lent() && lent && !used);

    for (unsigned round = 0; round < 3; ++round) {
        /* Before a computer came, with one, and with a block in hand. */
        if (round == 1) {
            host = (host_t){.tag = 1};
            disk.sectors = wide ? 1u << 26 : 16384;
            host_configure();
        }
        if (round == 2) {
            uint8_t cbw[31] = "USBC", block[64] = {0};
            uint32_t lba = files_disk.start + files_disk.data + 30 - 2;
            cbw[9] = 2;
            cbw[14] = 10;
            cbw[15] = 0x2a;
            for (unsigned i = 0; i < 4; ++i)
                cbw[17 + i] = lba >> (24 - 8 * i);
            cbw[23] = 1;
            CHECK_EQ(host_out(cbw, 31), USB_WIRE_TAKEN);
            model.program_busy = true;
            for (unsigned i = 0; i < 8; ++i)
                CHECK_EQ(host_out(block, 64), USB_WIRE_TAKEN);
            wait_ms(20);
            CHECK(s3_drive()->writing);
        }
        memcpy(table_then, slots, sizeof slots);
        disk_then = files_disk;
        unsigned moved = model.transfers;
        uint32_t mounted = volume_generation;
#define REFUSED(call) CHECK(!(call) && os_error() == OS_NO_CARD)
        REFUSED(os_look("/info.txt", &e));
        REFUSED(os_open("/info.txt", OS_READ));
        REFUSED(os_open("/new.txt", OS_WRITE));
        REFUSED(os_open("/info.txt", OS_APPEND));
        REFUSED(os_folder_open("/apps")); /* the library's look, card/apps.c */
        REFUSED(os_make_folder("/x"));
        REFUSED(os_rename("/info.txt", "/x"));
        REFUSED(os_remove("/info.txt"));
        REFUSED(os_space(&free_kb, &total));
        REFUSED(volume_space(&free_kb, &total)); /* the Portal */
        REFUSED(file_held("/info.txt"));
        REFUSED(s3_temp_open());
#undef REFUSED
        /* Handles from before, and their owners closing them. */
        CHECK(!os_read(f, text, 1) && !os_seek(f, 3) && !os_close(f));
        CHECK(!os_write(w, "d", 1) && !s3_temp_finish(w, "/new.txt") &&
              !s3_temp_replace(w, "/info.txt") && !os_close(w));
        file_resume(folder, 7);
        CHECK(!file_place(folder) && !os_folder_next(folder, &e));
        os_folder_close(folder);
        CHECK(!file_piece(job, text, 4));
        if (round == 2)
            CHECK(!file_end(job, true));
        CHECK(!file_start("up.bin", true, 4 * 104) && !file_start("new.bin", false, 4));
        /* The player: a list, its own file, a scan. */
        const os_track_t track = {.source = "/music/a.mp3", .title = "a"};
        s3_play_scan();
        CHECK(!s3_play_scanning() && !os_play(&track, 1, 0));
        CHECK(!s3_play_list(&track, 1, 0, false, "nami"));
        CHECK(!s3_stream_open("/music/a.mp3", &size) && !s3_stream_read(0, text, 1));
        s3_play_step();
        s3_stream_close();
        s3_play_cancel_scan();
        s3_play_stop();
        /* Accounts and chat, both update readers, the serial transfer. */
        CHECK(profile_load("/accounts/mail.ini", text, sizeof text) <= 0);
        CHECK(!profile_store("mail", "user=ann\n") && !files_chat(text, sizeof text));
        for (unsigned i = 0; i < 2; ++i) {
            i ? card_native_begin(&reader, 0, &native) : card_update_begin(&reader, 0, &update);
            CHECK(!blocks_reserved() && card_step(&reader, 1) == CARD_UNAVAILABLE);
            card_stop(&reader);
        }
        s3_transfer_open(0);
        CHECK_EQ(s3_transfer()->state, LINK_CLOSED);
        /* What an app's exit, the Portal's and a tool's end with. */
        s3_files_release();
        volume_release();
        CHECK(!s3_files_lend(16));
        CHECK(take(false) < 0 && take(true) < 0);
        CHECK(!blocks_start());
        blocks_stop();
        CHECK(blocks_lent() && lent && !used && volume_generation == mounted);
        CHECK_EQ(model.transfers, moved);
        CHECK(model.started && !memcmp(table_then, slots, sizeof slots));
        CHECK(!memcmp(&disk_then, &files_disk, sizeof files_disk));
        wait_ms(5);
    }
    model.program_busy = false;
    s3_drive_take();
    end_with(LINK_DRIVE_BACK, LINK_DRIVE_TORN);
    /* Not with an open file, not without the gate, not too much. */
    CHECK(!real_lend(16));
    f = os_open("/info.txt", OS_READ);
    CHECK(f && !real_lend(16) && os_close(f));
    s3_files_release();
    CHECK(blocks_lend(true) && !real_lend(sizeof slots + 1));
    void *p = real_lend(sizeof slots);
    CHECK(p == slots);
    memset(p, 0x77, sizeof slots);
    s3_files_release();
    CHECK(((uint8_t *)slots)[0] == 0x77 && ((uint8_t *)slots)[sizeof slots - 1] == 0x77);
    s3_files_return();
    CHECK(clear() && blocks_lend(false));
}

/* A picture stops the port, so the screen hears little while much is written. */
static void screen(void)
{
    fresh(false);
    CHECK(given());
    host = (host_t){.tag = 1};
    disk.sectors = 16384;
    host_configure();
    static uint8_t data[16 * 512];
    uint32_t from = now;
    changes = 0;
    unsigned kb = 0;
    while (now - from < 10000) {
        CHECK(!host_blocks(true, files_disk.data + 30 - 2, 16, data).status);
        kb += 8;
        CHECK(s3_drive()->writing && s3_drive_wait() == 0);
    }
    CHECK(changes >= 15 && changes <= 22);
    CHECK_EQ(s3_drive()->written, kb);
    changes = 0;
    wait_ms(1200);
    CHECK(!s3_drive()->writing && changes >= 1 && changes <= 2);
    CHECK_EQ(s3_drive_wait(), 1);
    changes = 0;
    wait_ms(2000);
    CHECK_EQ(changes, 0);
    s3_drive_take();
    end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
}

static void serial(void)
{
    uint8_t first[80], again[80];
    fresh(false);
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(given());
        host = (host_t){.tag = 1};
        host_configure();
        CHECK_EQ(host_control(0x80, 6, 0x303, 0x409, 80, i ? again : first), 2 + 2 * 16);
        s3_drive_take();
        end_with(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
    }
    CHECK(!memcmp(first, again, 34));
    char text[17] = {0};
    for (unsigned i = 0; i < 16; ++i)
        text[i] = first[2 + 2 * i];
    CHECK_EQ(strspn(text, "0123456789ABCDEF"), 16);
    CHECK(!strstr(text, "123456789ABC") && !strstr(text, "BC9A78563412"));
}

int main(void)
{
    host_step = computer_step;
    host_card = model_sector;
    disk.delay = 30; /* only for the computer's patience */
    whole(false);
    whole(true);
    ejected();
    quiet();
    waits();
    refused_block();
    nameless();
    marked(false);
    marked(true);
    alone(false);
    alone(true);
    changed_mind();
    usb_fails();
    screen();
    serial();
    unsigned given_up = giving(false) + giving(true), cut = cuts(false) + cuts(true);
    printf("%u ways to end the giving, %u events at up to %u half passes, "
           "%u of %u bytes lent, at most %u bytes on the card's bus in a pass\n",
           given_up, EVENTS, cut, drive_size, (unsigned)sizeof slots, most_bytes);
    TEST_END();
}
