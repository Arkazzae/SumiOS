/* Who has the card, and when. Everything but the few words below lies in the
 * table of open files, which is empty while the card is lent. */
#include "drive.h"
#include "app.h"
#include "card/blocks.h"
#include "card/files.h"
#include "card/volume.h"
#include "boot/loader/sha256.h"
#include "net/portal.h"
#include "playback.h"
#include "store.h"
#include "transfer.h"
#include "usb/hid.h"
#include "usb/msc.h"
#include "usb/otg.h"
#include "voice.h"
#include <string.h>

enum {
    BLOCKS = 2, SERIAL = 16,
    REST_MS = 2000,    /* for whatever still uses the card or the port */
    DETACH_MS = 25,    /* as the Portal and the keyboard */
    CALM_MS = 300, EJECT_MS = 2000, /* after an eject: without a command, and at most */
    QUIET_MS = 3000, SHOW_MS = 500, BUSY_MS = 20,
};
typedef struct {
    msc_t usb;
    sd_t sd;
    uint64_t sectors;
    uint32_t now, commands, command, ejected, wrote, shown;
    uint8_t failures; /* of the block in hand */
    uint8_t cid[16];  /* which card it is */
    bool started, starting, attached, writes, changed;
    uint8_t buffer[BLOCKS * MSC_BLOCK];
} drive_t;

static drive_t *d; /* Lent by card/files.c. */
static link_drive_t view;
static uint32_t since;
static enum __attribute__((packed)) {
    IDLE, ASKED, RESTING, STARTING, DETACHED, LENT, ENDING, PINS
} phase;
static uint8_t before, result; /* The marks of the FAT, and the state at the end. */

const link_drive_t *s3_drive(void)
{
    return &view;
}

bool s3_drive_pending(void)
{
    return phase != IDLE;
}

unsigned s3_drive_wait(void)
{
    return phase == LENT && d->now - d->command < BUSY_MS ? 0 : 1;
}

/* What says that a volume was not closed. FAT entry 1 has "clean" and "no
 * errors" in its two highest bits (Microsoft's FAT specification, "FAT Volume
 * Initialization"). Linux sets FAT_STATE_DIRTY in the boot sector instead
 * (fat_set_state in fs/fat/inode.c, struct fat_boot_sector in
 * msdos_fs.h). Mounts the card if it has to. */
enum { UNCLEAN = 1, ERRORS = 2, STATE = 4 };
static uint8_t marks(void)
{
    if (!volume_ready())
        return 0;
    uint8_t found = 0;
    uint32_t lba = 0;
    uint64_t count = 1ULL << 32;
    fat_volume_t v;
    const uint8_t *b = volume_read(0);
    if (b && fat_mount(&v, &lba, &count, b) == FAT_READ)
        b = volume_read(lba);
    if (b && (b[volume.wide ? 0x41 : 0x25] & 1))
        found |= STATE;
    if (b && (b = volume_read(volume.fat))) {
        uint32_t entry = fat_entry(&volume, b, 1) >> (volume.wide ? 26 : 14);
        found |= (entry & 2 ? 0 : UNCLEAN) | (entry & 1 ? 0 : ERRORS);
    }
    return found;
}

static bool busy(void)
{
    return s3_hid_pending() || s3_portal_pending() || s3_portal()->state != USB_OFF ||
           s3_transfer()->state != LINK_CLOSED || s3_voice()->state != VOICE_CLOSED ||
           blocks_reserved() || s3_storage() == S3_PENDING || *s3_app_id();
}

/* --- One block for the computer --- */

static void begin(uint32_t now)
{
    d->started = false;
    sd_start(&d->sd, now);
}

/* Starts the card in steps and asks which one it is. */
static enum sd_result found(uint8_t cid[16])
{
    if (!d->started) {
        enum sd_result r = sd_init(&d->sd, d->now);
        if (r != SD_READY)
            return r;
        d->started = true;
    }
    return sd_identity(&d->sd, d->now, cid);
}

/* sd_read and sd_write stop the card after an error. It is started again in
 * steps, and the block gets one more try. The card has to be ready for the
 * next block as well, so it starts again after the second error too.
 *
 * Another card must not get one byte: the computer goes on by the tables of
 * the first. A card put in meanwhile takes no block before a new start (SD
 * specification, 7.2.7), so asking after each start is enough. */
static enum msc_result step(uint32_t lba, uint8_t *in, const uint8_t *out)
{
    if (d->starting) {
        uint8_t cid[sizeof d->cid];
        enum sd_result r = found(cid);
        if (r == SD_WAIT)
            return MSC_WAIT;
        if (r == SD_ERROR || d->sd.sectors != d->sectors || memcmp(cid, d->cid, sizeof cid)) {
            sd_stop(&d->sd);
            return MSC_GONE;
        }
        d->starting = false;
        if (d->failures == 2) {
            d->failures = 0;
            return MSC_ERROR;
        }
    }
    enum sd_result r = in ? sd_read(&d->sd, d->now, lba, in) : sd_write(&d->sd, d->now, lba, out);
    if (r == SD_ERROR) {
        ++d->failures;
        d->starting = true;
        begin(d->now);
        return MSC_WAIT;
    }
    if (r == SD_READY)
        d->failures = 0;
    return (enum msc_result)r;
}

static enum msc_result drive_read(void *context, uint32_t lba, uint8_t block[MSC_BLOCK])
{
    (void)context;
    return step(lba, block, NULL);
}

static enum msc_result drive_write(void *context, uint32_t lba, const uint8_t block[MSC_BLOCK])
{
    (void)context;
    return step(lba, NULL, block);
}

/* The same for one device every time, and not its number. */
static void number(char out[SERIAL + 1])
{
    static const char label[] = "SumiOS USB drive";
    uint64_t chip = otg_chip();
    uint8_t digest[32];
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, label, sizeof label);
    s3_sha256_add(&hash, &chip, sizeof chip);
    s3_sha256_end(&hash, digest);
    for (unsigned i = 0; i < SERIAL; ++i)
        out[i] = "0123456789ABCDEF"[digest[i / 2] >> (i % 2 ? 0 : 4) & 15];
    out[SERIAL] = 0;
}

/* --- The way back --- */

/* Every way out ends here, whatever was taken so far, and in this order: the
 * port, the bus, the table of files, the gate, a fresh mount. */
static void home(void)
{
    if (d) {
        bool ejected = d->ejected;
        if (d->attached)
            otg_release();
        sd_stop(&d->sd);
        d = NULL;
        s3_files_return();
        blocks_lend(false);
        if (result == LINK_DRIVE_BACK) {
            uint8_t now = marks();
            if (!volume_live() && file_error == OS_NO_CARD && !ejected)
                view.why = LINK_DRIVE_LOST;
            else if (view.why == LINK_DRIVE_EJECTED && (now & ~before))
                view.why = LINK_DRIVE_TORN;
            s3_files_release();
        }
    }
    view.state = result;
    view.writing = view.used = false;
    phase = IDLE;
}

static void end(link_drive_state_t state, link_drive_why_t why)
{
    result = state;
    view.why = why;
    if (state == LINK_DRIVE_BACK)
        view.state = LINK_DRIVE_RETURNING;
    if (d && d->attached)
        phase = ENDING;
    else
        home();
}

void s3_drive_take(void)
{
    if (phase == IDLE || phase == ENDING || phase == PINS)
        return;
    if (d) {
        end(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
        return;
    }
    /* Not lent yet, and somebody else may still have the card. */
    view = (link_drive_t){0};
    phase = IDLE;
}

void s3_drive_close(void)
{
    if (phase == IDLE)
        view = (link_drive_t){0};
}

/* --- Giving it away --- */

void s3_drive_give(void)
{
    if (phase != IDLE || view.state != LINK_DRIVE_OFF)
        return;
    s3_play_stop();
    view = (link_drive_t){.state = LINK_DRIVE_STARTING};
    phase = ASKED;
}

static void lend(uint32_t now)
{
    /* Something may have begun to play since. */
    if (s3_play->count || s3_play_scanning())
        s3_play_stop();
    s3_files_release();
    before = marks();
    if (file_error == OS_NO_CARD)
        before = UINT8_MAX; /* Not known, so nothing found later is news. */
    s3_files_release();
    if (!blocks_lend(true)) {
        end(LINK_DRIVE_FAILED, LINK_DRIVE_BUSY);
        return;
    }
    d = s3_files_lend(sizeof *d);
    if (!d) {
        blocks_lend(false);
        end(LINK_DRIVE_FAILED, LINK_DRIVE_BUSY);
        return;
    }
    begin(now);
    phase = STARTING;
}

static void attach(uint32_t now)
{
    enum sd_result r = found(d->cid);
    if (r == SD_WAIT)
        return;
    if (r == SD_ERROR) {
        end(LINK_DRIVE_FAILED, LINK_DRIVE_NO_CARD);
        return;
    }
    d->sectors = d->sd.sectors;
    char serial[SERIAL + 1];
    number(serial);
    d->attached = msc_open(&d->usb, &(msc_disk_t){NULL, drive_read, drive_write, d->sectors,
                                                  serial, d->buffer, BLOCKS});
    if (!d->attached) {
        end(LINK_DRIVE_FAILED, LINK_DRIVE_NO_USB);
        return;
    }
    since = now;
    phase = DETACHED;
}

static void lent(uint32_t now)
{
    bool works = msc_step(now);
    msc_view_t v = msc_view();
    bool used = v.read || v.written;
    if (v.commands != d->commands || v.reading || v.writing)
        d->command = now;
    d->commands = v.commands;
    if (v.writing) {
        d->writes = true;
        d->wrote = now;
    } else if (now - d->wrote >= SHOW_MS) {
        d->writes = false;
    }
    view.written = v.written / 2;
    view.writing = d->writes;
    view.used = used && !v.ejected;
    if (v.gone) {
        end(LINK_DRIVE_BACK, LINK_DRIVE_LOST);
    } else if (!works) {
        if (v.written || v.open)
            end(LINK_DRIVE_BACK, LINK_DRIVE_TORN);
        else
            end(LINK_DRIVE_FAILED, LINK_DRIVE_NO_USB);
    } else if (v.ejected) {
        /* Some computers go on asking whether there is a disk. */
        if (!d->ejected)
            d->ejected = now | 1;
        if (now - d->command >= CALM_MS || now - d->ejected + 1 >= EJECT_MS)
            end(LINK_DRIVE_BACK, LINK_DRIVE_EJECTED);
    } else if (v.suspended && now - v.since >= QUIET_MS) {
        view.state = LINK_DRIVE_QUIET;
    } else if (!v.suspended) {
        view.state = used ? LINK_DRIVE_ON : LINK_DRIVE_WAITING;
    }
}

/* What is worth a picture. */
static bool shows(const link_drive_t *old, uint32_t now)
{
    if (view.state != old->state || view.why != old->why || view.used != old->used) {
        if (d) {
            d->shown = now;
            d->changed = false;
        }
        return true;
    }
    if (!d)
        return false;
    d->changed |= view.writing != old->writing || view.written != old->written;
    if (!d->changed || now - d->shown < SHOW_MS)
        return false;
    d->shown = now;
    d->changed = false;
    return true;
}

bool s3_drive_step(uint32_t now)
{
    link_drive_t old = view;
    if (d)
        d->now = now;
    switch (phase) {
    case IDLE:
        return false;
    case ASKED:
        since = now;
        phase = RESTING;
        /* fall through */
    case RESTING:
        if (!busy())
            lend(now);
        else if (now - since >= REST_MS)
            end(LINK_DRIVE_FAILED, LINK_DRIVE_BUSY);
        break;
    case STARTING:
        attach(now);
        break;
    case DETACHED:
        if (now - since < DETACH_MS)
            break;
        otg_connect(true);
        d->command = d->wrote = d->shown = now;
        view.state = LINK_DRIVE_WAITING;
        phase = LENT;
        break;
    case LENT:
        lent(now);
        break;
    case ENDING:
        /* The block in hand first: a card stopped while it programs can lose
         * more than that block. The computer may just have its last answer. */
        msc_finish();
        msc_step(now);
        if (msc_rested()) {
            if (view.why == LINK_DRIVE_EJECTED && msc_view().open)
                view.why = LINK_DRIVE_TORN;
            msc_close();
            since = now;
            phase = PINS;
        }
        break;
    case PINS:
        if (now - since >= DETACH_MS)
            home();
        break;
    }
    return shows(&old, now);
}
