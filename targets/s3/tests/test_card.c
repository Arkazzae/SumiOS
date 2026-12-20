/* End-to-end SPI/FAT test. The flash installer is not involved until the
 * last byte and the package digest have been validated. */
#include "test.h"
#include "card_model.h"
#include "card_disk.h"
#include "../card/read.h"
#include <string.h>

static const image_t pin = {1200, {
     0x41ffd387, 0x8c142ea8, 0x988354fa, 0xc6de0b43,
     0xd72e9c56, 0x20016763, 0xa24da34b, 0x253c7e19,
}};
static card_reader_t reader;
static s3_update_t update;
static uint8_t bytes[1200], out[1200];
static unsigned ticks;

static enum card_status run(unsigned remove_at, unsigned cancel_at)
{
    model = (card_model_t){0};
    card_begin(&reader, 0, &pin, out);
    enum card_status status = CARD_BUSY;
    for (ticks = 1; status == CARD_BUSY && ticks < 300; ++ticks) {
        if (ticks == cancel_at)
            break;
        if (model.reads == remove_at && reader.fat.sectors)
            model.disconnected = true;
        status = card_step(&reader, ticks);
    }
    if (status == CARD_VERIFIED)
        CHECK(!memcmp(out, bytes, sizeof out));
    card_stop(&reader);
    CHECK(!model.selected && !model.started && !model.fault);
    CHECK(!memcmp(out, (uint8_t[sizeof out]){0}, sizeof out));
    return status;
}

int main(void)
{
    for (unsigned i = 0; i < sizeof bytes; ++i)
        bytes[i] = i;
    disk = (card_disk_t){.bytes = bytes, .size = sizeof bytes, .wide = true, .partition = true};
    CHECK_EQ(run(999, 999), CARD_VERIFIED);
    unsigned count = model.reads, steps = ticks;
    CHECK_EQ(count, 12);
    for (unsigned i = 0; i < count; ++i)
        CHECK_EQ(run(i, 999), CARD_UNAVAILABLE);
    for (unsigned i = 1; i < steps; ++i)
        CHECK_EQ(run(999, i), CARD_BUSY);
    bytes[1199] ^= 128;
    CHECK_EQ(run(999, 999), CARD_CHANGED);
    bytes[1199] ^= 128;
    disk.size--;
    CHECK_EQ(run(999, 999), CARD_MISSING);
    for (unsigned i = 0; i < 3; ++i) {
        disk.update = i != 0;
        model = (card_model_t){0};
        card_update_begin(&reader, 0, &update);
        enum card_status status = CARD_BUSY;
        for (ticks = 1; ticks < 300 && status == CARD_BUSY; ++ticks) {
            if (i == 2 && model.reads == 3)
                model.disconnected = true;
            status = card_step(&reader, ticks);
        }
        CHECK_EQ(status, i == 0 ? CARD_NO_UPDATE : i == 1 ? CARD_REJECTED : CARD_UNAVAILABLE);
        card_stop(&reader);
        CHECK(!model.selected && !model.started && !model.fault);
    }
    TEST_END();
}
