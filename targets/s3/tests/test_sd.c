#include "test.h"
#include "card_model.h"
#include "../card/sd.h"
#include "../card/spi.h"
#include <string.h>

static sd_t card;
static uint32_t now;
static uint8_t out[SD_BYTES];
static unsigned programmed;

static bool program(uint32_t lba, const uint8_t bytes[512])
{
    CHECK(lba == 7);
    ++programmed;
    for (unsigned i = 0; i < 512; ++i)
        CHECK_EQ(bytes[i], (uint8_t)(i + 1));
    return true;
}

static bool write_block(uint32_t lba)
{
    for (unsigned i = 0; i < 1100; ++i) {
        enum sd_result result = sd_write(&card, now++, lba, out);
        if (result != SD_WAIT)
            return result == SD_READY;
    }
    CHECK(0);
    return false;
}

bool model_sector(uint32_t lba, uint8_t data[512])
{
    for (unsigned i = 0; i < 512; ++i)
        data[i] = i + lba;
    return true;
}

static bool start(card_model_t config)
{
    model = config;
    now = UINT32_MAX - 5;
    sd_start(&card, now);
    for (unsigned i = 0; i < 1600; ++i) {
        enum sd_result result = sd_init(&card, now++);
        if (result != SD_WAIT)
            return result == SD_READY;
    }
    CHECK(0);
    return false;
}

static bool identity(uint8_t cid[16])
{
    for (unsigned i = 0; i < 110; ++i) {
        enum sd_result result = sd_identity(&card, now++, cid);
        if (result != SD_WAIT)
            return result == SD_READY;
    }
    CHECK(0);
    return false;
}

static bool read_block(uint32_t lba)
{
    for (unsigned i = 0; i < 110; ++i) {
        enum sd_result result = sd_read(&card, now++, lba, out);
        if (result != SD_WAIT)
            return result == SD_READY;
    }
    CHECK(0);
    return false;
}

static void stopped(void);
static void identities(void)
{
    uint8_t cid[16], other[16];
    for (unsigned n = 0; n < 2; ++n) {
        CHECK(start((card_model_t){.standard = n, .zero_csd_crc = true, .zero_cid_crc = true}));
        CHECK_EQ(card.sectors, n ? 16384 : 67108864);
        CHECK(identity(cid) && (cid[15] & 1));
        sd_stop(&card);
        stopped();
    }
    for (unsigned n = 0; n < 2; ++n) {
        CHECK(start((card_model_t){.standard = n, .serial = 0x12345678}));
        now = UINT32_MAX;
        CHECK(identity(cid));
        CHECK(cid[0] == 3 && cid[9] == 0x12 && cid[12] == 0x78 && (cid[15] & 1));
        CHECK(identity(other) && !memcmp(cid, other, 16));
        CHECK(read_block(1));
        card_model_insert(0x12345679);
        CHECK(!read_block(1));
        stopped();
        CHECK(start(model));
        CHECK(identity(other) && memcmp(cid, other, 16) && read_block(1));
        sd_stop(&card);
    }
    for (unsigned i = 0; i < 6; ++i) {
        CHECK(start((card_model_t){0}));
        model.bad_cid = i == 0;
        model.no_cid = i == 1;
        model.damaged = i == 2;
        model.bad_token = i == 3;
        model.disconnected = i == 4;
        if (i == 5) {
            CHECK_EQ(sd_identity(&card, now, cid), SD_WAIT);
            CHECK(sd_read(&card, now, 3, out) == SD_ERROR);
        } else {
            CHECK(!identity(cid));
        }
        stopped();
    }
    /* Not before the card has started. */
    model = (card_model_t){0};
    sd_start(&card, now);
    CHECK_EQ(sd_identity(&card, now, cid), SD_ERROR);
    stopped();
    CHECK(start((card_model_t){0}));
    unsigned before = model.transfers;
    CHECK(identity(cid));
    unsigned total = model.transfers;
    sd_stop(&card);
    for (unsigned i = before + 1; i <= total; ++i) {
        CHECK(start((card_model_t){.fail_at = i}) && !identity(cid));
        stopped();
    }
}

static void stopped(void)
{
    CHECK(!model.fault && !model.selected && !model.started);
    CHECK(!card.sectors);
    sd_stop(&card);
}

static void split_crc(void)
{
    static const uint8_t digits[] = "123456789";
    CHECK_EQ(card_crc16(0, digits, 9), 0x31c3);
    for (unsigned i = 0; i < SD_BYTES; ++i)
        out[i] = (uint8_t)(i * 43 + (i >> 4));
    /* The token poll may have collected any prefix of zero to 15 bytes.
     * Each subsequent FIFO transfer supplies up to 64 bytes. */
    for (unsigned size = 16; size <= SD_BYTES; size += SD_BYTES - 16) {
        uint16_t all = card_crc16(0, out, size);
        for (unsigned prefix = 0; prefix < 16; ++prefix) {
            uint16_t crc = card_crc16(0, out, prefix);
            for (unsigned i = prefix; i < size; i += 64)
                crc = card_crc16(crc, out + i, size - i < 64 ? size - i : 64);
            CHECK_EQ(crc, all);
        }
    }
}

int main(void)
{
    split_crc();
    for (unsigned n = 0; n < 2; ++n) {
        CHECK(start((card_model_t){.standard = n, .program = program}));
        CHECK_EQ(card.sectors, n ? 16384 : 67108864);
        CHECK_EQ(model.length, n ? 512 : 0);
        CHECK(read_block(1));
        CHECK_EQ(model.last, n ? 512 : 1);
        for (unsigned i = 0; i < SD_BYTES; ++i)
            CHECK_EQ(out[i], (uint8_t)(i + 1));
        now = UINT32_MAX;
        CHECK(write_block(7));
        CHECK_EQ(model.last, n ? 7 * 512 : 7);
        CHECK_EQ(programmed, n + 1);
        CHECK(read_block(card.sectors - 1));
        CHECK(!read_block(card.sectors));
        CHECK_EQ(model.reads, 2);
        stopped();
    }
    CHECK(start((card_model_t){.program = program}));
    CHECK(!write_block(card.sectors) && !model.writes);
    stopped();
    CHECK(start((card_model_t){.program = program, .reject_write = true}));
    CHECK(!write_block(7));
    stopped();
    CHECK_EQ(programmed, 2);
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(start((card_model_t){.program = program, .program_busy = !i, .bad_status = i}));
        CHECK(read_block(1));
        CHECK(!write_block(7));
        stopped();
    }
    CHECK(!start((card_model_t){.idle = true}));
    stopped();
    CHECK(!start((card_model_t){.disconnected = true}));
    stopped();
    CHECK(!start((card_model_t){.bad_echo = true}));
    stopped();
    CHECK(!start((card_model_t){.bad_voltage = true}));
    stopped();
    CHECK(!start((card_model_t){.bad_csd = true}));
    stopped();
    for (unsigned i = 0; i < 5; ++i) {
        CHECK(start((card_model_t){0}));
        model.damaged = i == 0;
        model.bad_token = i == 1;
        model.disconnected = i == 2;
        model.busy = i == 3;
        if (i == 4) {
            CHECK_EQ(sd_read(&card, now, 3, out), SD_WAIT);
            CHECK(model.selected);
        }
        CHECK(!read_block(5));
        stopped();
    }
    CHECK(start((card_model_t){0}));
    CHECK(read_block(9));
    sd_stop(&card);
    unsigned total = model.transfers;
    /* Break each individual bus transfer, including trailing clocks. */
    for (unsigned i = 1; i < total; ++i) {
        CHECK(!start((card_model_t){.fail_at = i}) || !read_block(9));
        stopped();
    }
    identities();
    for (unsigned early = 0; early <= 18; ++early) {
        uint8_t cid[16];
        CHECK(start((card_model_t){.token_early = early, .serial = 0x12345678}));
        CHECK(identity(cid) && cid[9] == 0x12 && cid[12] == 0x78);
        unsigned before = model.transfers;
        CHECK(read_block(254));
        /* Four command transfers, one or two token polls, data, CRC
         * and the final clocks after deselecting the card. */
        CHECK_EQ(model.transfers - before, 8 + (early <= 2));
        for (unsigned i = 0; i < SD_BYTES; ++i)
            CHECK_EQ(out[i], (uint8_t)(i + 254));
        model.damaged = true;
        CHECK(!read_block(5));
        stopped();
    }
    TEST_END();
}
