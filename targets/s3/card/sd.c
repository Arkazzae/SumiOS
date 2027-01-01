/* SD version 2 and later in SPI mode. */
#include "sd.h"
#include "spi.h"
#include <stddef.h>

enum { OFF, POWER, IDLE, INTERFACE, ACTIVATE, OCR, LENGTH, CSD, CAPACITY, READY, READ, PROGRAM,
       IDENTITY, RUN, LAST };

static uint8_t crc7(const uint8_t *p, unsigned n)
{
    uint8_t c = 0;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; ++i)
            c = (c << 1) ^ (c & 128 ? 0x12 : 0);
    }
    return c | 1;
}

static bool deselect(void)
{
    card_spi_select(false);
    return card_spi_transfer(NULL, NULL, 1);
}

static int command(unsigned cmd, uint32_t arg)
{
    uint8_t packet[6] = {0x40 | cmd, arg >> 24, arg >> 16, arg >> 8, arg, 0};
    packet[5] = crc7(packet, 5);
    card_spi_select(true);
    if (!card_spi_transfer(NULL, NULL, 1) || !card_spi_transfer(packet, NULL, 6))
        return -1;
    for (unsigned i = 0; i < 9; ++i) {
        uint8_t r;
        if (!card_spi_transfer(NULL, &r, 1))
            break;
        if (!(r & 128))
            return r;
    }
    return -1;
}

void sd_stop(sd_t *card)
{
    if (card->phase != OFF) {
        deselect();
        card_spi_stop();
        *card = (sd_t){0};
    }
}

static enum sd_result error(sd_t *card)
{
    sd_stop(card);
    return SD_ERROR;
}

static enum sd_result data(sd_t *card, uint32_t now, uint8_t *dst, unsigned size)
{
    /* Leave CS asserted between polls. Never wait here for the entire
     * access timeout on a removed or slow card. Read 16 bytes at once.
     * Even the shortest reply (CSD or CID) has 16 bytes, so this poll
     * cannot pass the end of the data. Keep any bytes after the token. */
    uint8_t bytes[16];
    if (!card_spi_transfer(NULL, bytes, sizeof bytes))
        return error(card);
    for (unsigned i = 0; i < sizeof bytes; ++i) {
        if (bytes[i] == 0xff)
            continue;
        if (bytes[i] != 0xfe)
            return error(card);
        unsigned got = sizeof bytes - i - 1;
        for (unsigned j = 0; j < got; ++j)
            dst[j] = bytes[i + 1 + j];
        uint8_t check[2];
        int crc = card_spi_block(dst, got, size);
        if (crc < 0 || !card_spi_transfer(NULL, check, 2) || !deselect())
            return error(card);
        if (crc != (check[0] << 8 | check[1]))
            return error(card);
        card->phase = READY;
        return SD_READY;
    }
    return now - card->since > 100 ? error(card) : SD_WAIT;
}

void sd_start(sd_t *card, uint32_t now)
{
    *card = (sd_t){.phase = POWER, .since = now};
    card_spi_start();
}

static uint64_t capacity(const uint8_t csd[16], bool block)
{
    /* Some cards leave the CRC7 field of the CSD zero. Its block CRC16
     * has already been checked; only the end bit must be set. */
    if (!(csd[15] & 1))
        return 0;
    if (block && (csd[0] >> 6) == 1) {
        unsigned n = (csd[7] & 63) << 16 | csd[8] << 8 | csd[9];
        return (n + 1ULL) << 10;
    }
    if (!block && !(csd[0] >> 6)) {
        unsigned len = csd[5] & 15;
        if (len < 9 || len > 11)
            return 0;
        unsigned n = (csd[6] & 3) << 10 | csd[7] << 2 | csd[8] >> 6;
        unsigned mult = (csd[9] & 3) << 1 | csd[10] >> 7;
        unsigned sectors = (n + 1) << (len - 9 + mult + 2);
        return sectors <= (1u << 23) ? sectors : 0;
    }
    return 0;
}

enum sd_result sd_init(sd_t *card, uint32_t now)
{
    uint8_t reply[4];
    switch (card->phase) {
    case POWER:
        if (now == card->since)
            return SD_WAIT;
        if (!card_spi_transfer(NULL, NULL, 10))
            return error(card);
        card->phase = IDLE;
        break;
    case IDLE:
        if (command(0, 0) != 1 || !deselect())
            return error(card);
        card->phase = INTERFACE;
        break;
    case INTERFACE:
        if (command(8, 0x1aa) != 1 || !card_spi_transfer(NULL, reply, 4) || !deselect() ||
            (reply[2] & 15) != 1 || reply[3] != 0xaa)
            return error(card);
        card->phase = ACTIVATE;
        break;
    case ACTIVATE: {
        if (command(55, 0) != 1 || !deselect())
            return error(card);
        int r = command(41, 1u << 30);
        if ((r != 1 && r != 0) || !deselect())
            return error(card);
        if (!r)
            card->phase = OCR;
        else if (now - card->since > 1500)
            return error(card);
        break;
    }
    case OCR:
        if (command(58, 0) || !card_spi_transfer(NULL, reply, 4) || !deselect() ||
            !(reply[0] & 0x80) || !(reply[1] & 0x30))
            return error(card);
        card->block = (reply[0] & 0x40) != 0;
        card->phase = card->block ? CSD : LENGTH;
        break;
    case LENGTH:
        if (command(16, SD_BYTES) || !deselect())
            return error(card);
        card->phase = CSD;
        break;
    case CSD:
        card_spi_fast();
        if (command(9, 0))
            return error(card);
        card->since = now;
        card->phase = CAPACITY;
        /* fall through */
    case CAPACITY: {
        uint8_t csd[16];
        enum sd_result result = data(card, now, csd, sizeof csd);
        if (result != SD_READY)
            return result;
        card->sectors = capacity(csd, card->block);
        return card->sectors ? SD_READY : error(card);
    }
    case READY: return SD_READY;
    default: return error(card);
    }
    return SD_WAIT;
}

/* SD Physical Layer Simplified Specification 3.01: in SPI mode CMD10 is
 * answered like a block read of 16 bytes (7.2.6). The last byte is a CRC7
 * over the others and a 1 (table 5-2). */
enum sd_result sd_identity(sd_t *card, uint32_t now, uint8_t cid[16])
{
    if (card->phase == READY) {
        if (command(10, 0))
            return error(card);
        card->since = now;
        card->phase = IDENTITY;
    } else if (card->phase != IDENTITY) {
        return error(card);
    }
    enum sd_result result = data(card, now, cid, 16);
    return result == SD_READY && !(cid[15] & 1) ? error(card) : result;
}

enum sd_result sd_read(sd_t *card, uint32_t now, uint32_t lba, uint8_t out[SD_BYTES])
{
    if (!out || lba >= card->sectors)
        return error(card);
    if (card->phase == READY) {
        if (command(17, card->block ? lba : lba * SD_BYTES))
            return error(card);
        card->sector = lba;
        card->since = now;
        card->phase = READ;
    } else if (card->phase != READ || card->sector != lba) {
        return error(card);
    }
    return data(card, now, out, SD_BYTES);
}

/* One block behind its token. The card has to be ready for it. */
static bool send(uint8_t start, const uint8_t in[SD_BYTES])
{
    uint16_t crc = card_crc16(0, in, SD_BYTES);
    const uint8_t token[] = {0xff, start}, check[] = {crc >> 8, crc};
    uint8_t reply = 0xff;
    if (!card_spi_transfer(token, NULL, 2) || !card_spi_transfer(in, NULL, SD_BYTES) ||
        !card_spi_transfer(check, NULL, 2))
        return false;
    for (unsigned i = 0; i < 9 && reply == 0xff; ++i)
        if (!card_spi_transfer(NULL, &reply, 1))
            return false;
    /* Eight post-response clocks start programming. */
    return card_spi_transfer(NULL, NULL, 1) && (reply & 31) == 5;
}

/* SD_READY once the card has programmed what it got. Keep CS asserted until
 * then. */
static enum sd_result programmed(sd_t *card, uint32_t now, uint32_t limit)
{
    for (unsigned i = 0; i < 16; ++i) {
        uint8_t status;
        if (!card_spi_transfer(NULL, &status, 1))
            return error(card);
        if (status == 0xff)
            return SD_READY;
    }
    return now - card->since > limit ? error(card) : SD_WAIT;
}

/* Both bytes of the card status. */
static enum sd_result written(sd_t *card)
{
    uint8_t status;
    if (!deselect() || command(13, 0) || !card_spi_transfer(NULL, &status, 1) || status ||
        !deselect())
        return error(card);
    card->phase = READY;
    return SD_READY;
}

enum sd_result sd_write(sd_t *card, uint32_t now, uint32_t lba, const uint8_t in[SD_BYTES])
{
    if (!in || lba >= card->sectors)
        return error(card);
    if (card->phase == READY) {
        if (command(24, card->block ? lba : lba * SD_BYTES) || !send(0xfe, in))
            return error(card);
        card->phase = PROGRAM;
        card->since = now;
        card->sector = lba;
    } else if (card->phase != PROGRAM || card->sector != lba) {
        return error(card);
    }
    enum sd_result result = programmed(card, now, 1000);
    return result == SD_READY ? written(card) : result;
}

/* CMD25 with the tokens of 7.3.3.2: every block has its own and its own answer,
 * and one more ends the run. */
enum sd_result sd_write_run(sd_t *card, uint32_t now, uint32_t lba, const uint8_t *in, unsigned count)
{
    static const uint8_t stop[] = {0xfd, 0xff};
    if (!in || !count || count > SD_RUN || lba >= card->sectors || count > card->sectors - lba)
        return error(card);
    if (card->phase == READY) {
        if (command(25, card->block ? lba : lba * SD_BYTES))
            return error(card);
        card->phase = RUN;
        card->sent = 0;
        card->since = now;
        card->sector = lba;
    } else if ((card->phase != RUN && card->phase != LAST) || card->sector != lba) {
        return error(card);
    } else {
        enum sd_result result = programmed(card, now, 1000 + 250 * card->sent);
        if (result != SD_READY)
            return result;
        if (card->phase == LAST)
            return written(card);
    }
    if (card->sent < count) {
        if (!send(0xfc, in + card->sent * SD_BYTES))
            return error(card);
        ++card->sent;
    } else {
        /* It is busy only from the second byte on. */
        if (!card_spi_transfer(stop, NULL, sizeof stop))
            return error(card);
        card->phase = LAST;
    }
    return SD_WAIT;
}
