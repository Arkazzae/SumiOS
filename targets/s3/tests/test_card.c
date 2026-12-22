/* An update from the card: SPI, FAT and the signature check end to end, the
 * card pulled out before every read and the reader stopped at every step. */
#include "test.h"
#include "card_model.h"
#include "card_disk.h"
#include "../card/blocks.h"
#include "../card/read.h"
#include "update_vectors.h"
#include <string.h>

static card_reader_t reader;
static s3_update_t update;
static uint8_t file[sizeof sample_update];
static unsigned ticks;

static enum card_status run(unsigned remove_at, unsigned cancel_at)
{
    model = (card_model_t){0};
    card_update_begin(&reader, 0, &update);
    enum card_status status = CARD_BUSY;
    for (ticks = 1; status == CARD_BUSY && ticks < 1000; ++ticks) {
        if (ticks == cancel_at)
            break;
        if (model.reads == remove_at && reader.fat.sectors)
            model.disconnected = true;
        status = card_step(&reader, ticks);
    }
    card_stop(&reader);
    CHECK(!model.selected && !model.started && !model.fault);
    static const s3_update_t none;
    CHECK(!memcmp(&update, &none, sizeof none));
    return status;
}

static bool take(uint32_t lba, const uint8_t in[512])
{
    (void)lba;
    (void)in;
    return true;
}

/* Starts the card with `pause` milliseconds between the steps after its
 * activation, which takes a few tries. */
static enum sd_result start(sd_t *card, uint32_t *now, uint32_t pause)
{
    enum sd_result result = SD_WAIT;
    sd_start(card, *now);
    for (unsigned i = 0; i < 100 && result == SD_WAIT; ++i)
        result = sd_init(card, *now += card->block ? pause : 1);
    return result;
}

/* A limit counts only while the card has nothing to say. */
static void late(void)
{
    static uint8_t sector[512];
    enum { LONG = 60000 };
    sd_t card;
    uint32_t now = 0;
    model = (card_model_t){.program = take};
    CHECK_EQ(start(&card, &now, LONG), SD_READY);
    CHECK_EQ(sd_read(&card, now, 0, sector), SD_WAIT);
    CHECK_EQ(sd_read(&card, now += LONG, 0, sector), SD_READY);
    CHECK_EQ(sd_write(&card, now, 0, sector), SD_WAIT);
    CHECK_EQ(sd_write(&card, now += LONG, 0, sector), SD_READY);

    model.busy = true;
    CHECK_EQ(sd_read(&card, now, 0, sector), SD_WAIT);
    CHECK_EQ(sd_read(&card, now + 100, 0, sector), SD_WAIT);
    CHECK_EQ(sd_read(&card, now + 101, 0, sector), SD_ERROR);
    CHECK(!model.selected && !model.started && !model.fault);

    model = (card_model_t){.program = take, .program_busy = true};
    CHECK_EQ(start(&card, &now, 1), SD_READY);
    CHECK_EQ(sd_write(&card, now, 0, sector), SD_WAIT);
    CHECK_EQ(sd_write(&card, now + 1, 0, sector), SD_WAIT);
    CHECK_EQ(sd_write(&card, now + 1000, 0, sector), SD_WAIT);
    CHECK_EQ(sd_write(&card, now + 1001, 0, sector), SD_ERROR);
    CHECK(!model.selected && !model.started && !model.fault);

    model = (card_model_t){.idle = true};
    sd_start(&card, 0);
    for (now = 1; now <= 1500; ++now)
        CHECK_EQ(sd_init(&card, now), SD_WAIT);
    CHECK_EQ(sd_init(&card, 1501), SD_ERROR);
    CHECK(!model.selected && !model.started && !model.fault);
}

/* Both readers end as without a card while it is lent, off the bus. */
static void lent(void)
{
    static ota_stream_t stream;
    CHECK(blocks_lend(true));
    CHECK_EQ(run(9999, 9999), CARD_UNAVAILABLE);
    CHECK(ticks == 2 && !model.transfers);
    card_native_begin(&reader, 0, &stream);
    CHECK_EQ(card_step(&reader, 1), CARD_UNAVAILABLE);
    card_stop(&reader);
    CHECK(!model.transfers && !model.started && !model.fault);
    CHECK(blocks_lend(false));
    /* And the other way: not lent under a reader, until it has stopped. */
    card_native_begin(&reader, 0, &stream);
    CHECK(blocks_reserved() && !blocks_lend(true) && !blocks_lent());
    card_stop(&reader);
    CHECK(!blocks_reserved() && blocks_lend(true) && blocks_lend(false));
}

int main(void)
{
    late();
    memcpy(file, sample_update, sizeof file);
    disk = (card_disk_t){.bytes = file, .size = sizeof file, .wide = true, .partition = true,
                         .update = true};
    lent();
    CHECK_EQ(run(9999, 9999), CARD_SIGNED);
    unsigned count = model.reads, steps = ticks;
    CHECK(count > sizeof file / SD_BYTES);
    for (unsigned i = 0; i < count; ++i)
        CHECK_EQ(run(i, 9999), CARD_UNAVAILABLE);
    for (unsigned i = 1; i < steps; ++i)
        CHECK_EQ(run(9999, i), CARD_BUSY);
    file[sizeof file - 1] ^= 128;
    CHECK_EQ(run(9999, 9999), CARD_REJECTED);
    file[sizeof file - 1] ^= 128;
    disk.size--;
    CHECK_EQ(run(9999, 9999), CARD_REJECTED);
    disk.size++;
    disk.update = false;
    CHECK_EQ(run(9999, 9999), CARD_NO_UPDATE);
    TEST_END();
}
