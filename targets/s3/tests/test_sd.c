#include "test.h"
#include "card_model.h"
#include "../card/sd.h"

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

static void stopped(void)
{
    CHECK(!model.fault && !model.selected && !model.started);
    CHECK(!card.sectors);
    sd_stop(&card);
}

int main(void)
{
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
    TEST_END();
}
