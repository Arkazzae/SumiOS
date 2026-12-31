#include "storage.h"
#include "blocks.h"
#include "files.h"
#include "format.h"
#include "ram_plan.h"
#include "volume.h"
#include <string.h>

static uint8_t expected[16]; /* The CID seen on entry to the page. */
static struct job {
    sd_t sd;
    card_plan_t plan;
    uint32_t step, lba, serial;
    enum { INIT, IDENTITY, PREPARE, WRITE, VERIFY } phase;
    uint8_t data[SD_BYTES], check[SD_BYTES];
} *job;

void storage_init(link_memory_t *m)
{
#define DATA_BYTES(begin, end) +((end) - (begin))
    m->ram = (0 RAM_DATA_RANGES(DATA_BYTES)) / 1024;
#undef DATA_BYTES
    m->page = RAM_PAGE_SIZE / 1024;
    m->stack = RAM_STACK_SIZE / 1024;
    m->arena = RAM_ARENA_SIZE / 1024;
}

static void count(link_memory_t *m)
{
    bool checking = m->state == LINK_SD_FORMATTING;
    if (volume_space(&m->free, &m->total)) {
        uint8_t cid[16];
        m->fat = volume.wide ? 32 : 16;
        m->state = checking ? LINK_SD_DONE : LINK_SD_READY;
        if (m->target && (!blocks_identity(cid) || memcmp(cid, expected, sizeof cid)))
            m->state = LINK_SD_CHANGED;
        else if (checking && (m->fat != m->target || !m->free || m->free > m->total))
            m->state = LINK_SD_FAILED;
    } else if (os_error() == OS_OK) {
        return; /* Up to four more sectors of the FAT next turn. */
    } else {
        m->state = !checking && s3_card_foreign() ? LINK_SD_OTHER : LINK_SD_FAILED;
    }
    s3_files_release();
}

void storage_cancel_count(link_memory_t *m)
{
    if (m->state == LINK_SD_COUNTING) {
        s3_files_release();
        m->state = LINK_SD_ABSENT;
    }
}

void storage_look(link_memory_t *m)
{
    if (job)
        return;
    m->state = LINK_SD_BUSY;
    m->capacity = m->total = m->free = m->fat = m->target = m->progress = 0;
    if (blocks_lent() || blocks_reserved() || volume_live())
        return;
    uint64_t sectors = blocks_start();
    bool identified = sectors && blocks_identity(expected);
    blocks_stop();
    if (!sectors) {
        m->state = LINK_SD_ABSENT;
        return;
    }
    m->capacity = (uint32_t)(sectors / 2);
    card_plan_t plan;
    if (identified && card_plan(&plan, sectors))
        m->target = plan.wide ? 32 : 16;
    m->state = LINK_SD_COUNTING;
    count(m);
}

void storage_format(link_memory_t *m, uint32_t now)
{
    if (job || !m->target ||
        (m->state != LINK_SD_READY && m->state != LINK_SD_OTHER && m->state != LINK_SD_DONE))
        return;
    m->state = LINK_SD_BUSY;
    if (blocks_lent() || !blocks_lend(true))
        return;
    job = s3_files_lend(sizeof *job);
    if (!job) {
        blocks_lend(false);
        return;
    }
    m->state = LINK_SD_FORMATTING;
    m->progress = 0;
    job->serial = now ^ fat_le32(expected + 9);
    sd_start(&job->sd, now);
}

static bool finish(link_memory_t *m, uint8_t state)
{
    sd_stop(&job->sd);
    job = NULL;
    s3_files_return();
    blocks_lend(false);
    m->state = state;
    m->total = m->free = m->fat = 0;
    if (state == LINK_SD_DONE) {
        /* A FAT16 volume needs several turns to count, even when empty. */
        m->state = LINK_SD_FORMATTING;
        m->progress = 100;
        count(m);
    }
    return true;
}

/* The card can hold a write for a second. Yield while waiting and never
 * retry on a new mount. Compare every sector, including the final MBR. */
bool storage_step(link_memory_t *m, uint32_t now)
{
    if (m->state == LINK_SD_COUNTING || (!job && m->state == LINK_SD_FORMATTING)) {
        count(m);
        return m->state != LINK_SD_COUNTING && m->state != LINK_SD_FORMATTING;
    }
    if (!job || m->state != LINK_SD_FORMATTING)
        return false;
    struct job *j = job;
    for (unsigned i = 0; i < 8; ++i) {
        enum sd_result result;
        switch (j->phase) {
        case INIT:
            result = sd_init(&j->sd, now);
            if (result == SD_READY)
                j->phase = IDENTITY;
            break;
        case IDENTITY:
            result = sd_identity(&j->sd, now, j->check);
            if (result == SD_READY) {
                if (memcmp(j->check, expected, sizeof expected) ||
                    j->sd.sectors / 2 != m->capacity || !card_plan(&j->plan, j->sd.sectors) ||
                    (j->plan.wide ? 32 : 16) != m->target)
                    return finish(m, LINK_SD_CHANGED);
                j->phase = PREPARE;
            }
            break;
        case PREPARE:
            j->lba = card_metadata(&j->plan, j->step, j->serial, j->data);
            j->phase = WRITE;
            continue;
        case WRITE:
            result = sd_write(&j->sd, now, j->lba, j->data);
            if (result == SD_READY)
                j->phase = VERIFY;
            break;
        case VERIFY:
            result = sd_read(&j->sd, now, j->lba, j->check);
            if (result == SD_READY) {
                if (memcmp(j->data, j->check, SD_BYTES))
                    return finish(m, LINK_SD_FAILED);
                if (++j->step == j->plan.steps)
                    return finish(m, LINK_SD_DONE);
                j->phase = PREPARE;
                uint8_t progress = (uint8_t)(100 * j->step / j->plan.steps);
                if (m->progress != progress) {
                    m->progress = progress;
                    return true;
                }
            }
            break;
        default:
            return finish(m, LINK_SD_FAILED);
        }
        if (result == SD_ERROR)
            return finish(m, LINK_SD_FAILED);
        if (result == SD_WAIT)
            return false;
    }
    return false;
}
