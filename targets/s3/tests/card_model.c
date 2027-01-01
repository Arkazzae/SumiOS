/* SPI device for host and QEMU. The test owns the virtual sectors. */
#include "card_model.h"
#include "../card/spi.h"
#include <string.h>

card_model_t model;
static uint8_t response[540];
static unsigned cursor, end;
static unsigned writing;
static bool run; /* CMD25: blocks follow until the stop token. */
static uint8_t payload[512];

/* Bit serial reference remainders for CRC7 and CRC16. */
static unsigned crc(const uint8_t *p, unsigned n, unsigned bits, unsigned polynomial)
{
    unsigned v = 0;
    for (unsigned i = 0; i < n; ++i)
        for (int j = 7; j >= 0; --j) {
            unsigned top = (v >> (bits - 1)) ^ (p[i] >> j);
            v = (v << 1) & ((1u << bits) - 1);
            if (top & 1)
                v ^= polynomial;
        }
    return v;
}

static void block(const uint8_t *p, unsigned n)
{
    /* The default delay forces a scheduler yield before the token. */
    unsigned delay = model.token_early < 18 ? 18 - model.token_early : 0;
    memset(response + end, 0xff, delay);
    end += delay;
    response[end++] = model.bad_token ? 0x0b : 0xfe;
    memcpy(response + end, p, n);
    end += n;
    unsigned v = crc(p, n, 16, 0x1021);
    response[end++] = v >> 8;
    response[end++] = v ^ model.damaged;
}

static bool program(const uint8_t *p, unsigned n)
{
    switch (writing++) {
    case 1:
        if (run && cursor < end)
            return false; /* still busy with the last one */
        if (run && n == 2 && p[0] == 0xfd) {
            run = false;
            writing = 0;
            ++model.runs;
            cursor = 0;
            end = 20 + model.slow;
            memset(response, 0, end);
            return p[1] == 0xff;
        }
        return n == 2 && p[0] == 0xff && p[1] == (run ? 0xfc : 0xfe);
    case 2:
        if (n != 512)
            return false;
        memcpy(payload, p, 512);
        return true;
    case 3: {
        writing = 0;
        if (n != 2 || (unsigned)(p[0] << 8 | p[1]) != crc(payload, 512, 16, 0x1021))
            return false;
        ++model.writes;
        bool ok = !model.reject_write && model.writes != model.fail_write &&
                  !(model.last_write && model.writes >= model.last_write) && model.program &&
                  model.program(model.standard ? model.last / 512 : model.last, payload);
        cursor = 0;
        end = 20 + model.slow;
        response[0] = 0xff;
        response[1] = ok ? 0xe5 : 0xed;
        memset(response + 2, 0, end - 2);
        if (run) {
            writing = 1;
            model.last += model.standard ? 512 : 1;
        }
        return true;
    }
    default: return false;
    }
}

static bool request(const uint8_t *p, unsigned n)
{
    if (writing)
        return program(p, n);
    if (!model.selected || n != 6 || (p[0] & 0xc0) != 0x40 ||
        p[5] != 2 * crc(p, 5, 7, 9) + 1)
        return false;
    unsigned cmd = p[0] & 63;
    if (model.disconnected || (model.powered && cmd))
        return true;
    model.powered = false;
    uint32_t arg = (uint32_t)p[1] << 24 | p[2] << 16 | p[3] << 8 | p[4];
    response[0] = 0xff;
    response[1] = cmd == 0 || cmd == 8 || cmd == 55;
    end = 2;
    switch (cmd) {
    case 0: return !arg && p[5] == 0x95 && model.idle_bytes >= 10 && !model.fast;
    case 8:
        response[end++] = 0;
        response[end++] = 0;
        response[end++] = 1;
        response[end++] = model.bad_echo ? 0 : 0xaa;
        return arg == 0x1aa && p[5] == 0x87;
    case 55: return !arg;
    case 13:
        response[end++] = model.bad_status ? 0x20 : 0;
        return !arg && model.fast;
    case 24:
    case 25:
        model.last = arg;
        writing = 1;
        run = cmd == 25;
        return model.fast && (!model.standard || (arg % 512 == 0 && model.length == 512));
    case 41:
        response[1] = ++model.activate < 3 || model.idle;
        return arg == 0x40000000;
    case 58:
        response[end++] = model.standard ? 0x80 : 0xc0;
        response[end++] = model.bad_voltage ? 0 : 0xff;
        response[end++] = 0x80;
        response[end++] = 0;
        return !arg;
    case 16:
        model.length = arg;
        return arg == 512 && model.standard;
    case 9: {
        /* 8 MiB SDSC or 32 GiB SDHC. */
        uint8_t csd[16] = {0};
        csd[5] = 9;
        if (model.standard) {
            csd[6] = 3;
            csd[7] = 255;
            csd[8] = 192;
        } else {
            csd[0] = 0x40;
            csd[8] = csd[9] = 255;
        }
        csd[15] = model.zero_csd_crc ? 1 : 2 * crc(csd, 15, 7, 9) + 1 + model.bad_csd;
        block(csd, sizeof csd);
        return !arg && model.fast;
    }
    case 10: {
        uint8_t cid[16] = {3, 'S', 'D', 'M', 'O', 'D', 'E', 'L', 0x10, model.serial >> 24,
                           model.serial >> 16, model.serial >> 8, model.serial, 1, 0x4c};
        cid[15] = model.zero_cid_crc ? 1 : (2 * crc(cid, 15, 7, 9) + 1) ^ model.bad_cid; /* The CRC16 stays good. */
        if (model.no_cid)
            end = 0;
        else
            block(cid, sizeof cid);
        return !arg && model.fast;
    }
    case 17: {
        model.last = arg;
        ++model.reads;
        uint8_t sector[512];
        if (model.standard && (arg % 512 || model.length != 512))
            return false;
        if (model.busy)
            return true;
        if (!model_sector(model.standard ? arg / 512 : arg, sector))
            response[1] = 0x20;
        else
            block(sector, sizeof sector);
        return model.fast;
    }
    default: return false;
    }
}

bool card_model_busy(void)
{
    return model.selected && model.writes && response[1] == 0xe5 && cursor > 2 && cursor < end;
}

void card_model_insert(unsigned serial)
{
    model.serial = serial;
    model.powered = true;
    writing = cursor = end = 0;
}

void card_spi_start(void)
{
    model.fault |= model.started;
    model.started = true;
    model.selected = model.fast = false;
    model.idle_bytes = model.activate = 0;
    cursor = end = 0;
}

void card_spi_fast(void)
{
    model.fast = true;
}

void card_spi_select(bool active)
{
    model.fault |= !model.started || (active && model.selected);
    model.selected = active;
    writing = 0;
    run = false;
    cursor = end = 0;
}

bool card_spi_transfer(const uint8_t *tx, uint8_t *rx, unsigned count)
{
    model.bytes += count;
    if (++model.transfers == model.fail_at)
        return false;
    if (!model.started || (tx && !request(tx, count)))
        model.fault = true;
    if (!model.selected)
        model.idle_bytes += count;
    if (rx)
        for (unsigned i = 0; i < count; ++i) {
            bool busy = cursor >= end && model.program_busy && model.writes;
            rx[i] = cursor < end ? response[cursor++] : busy ? 0 : 0xff;
            if (busy && model.busy_byte)
                model.busy_byte();
        }
    return !model.fault;
}

void card_spi_stop(void)
{
    model.fault |= !model.started || model.selected;
    model.started = false;
}

int card_spi_block(uint8_t *dst, unsigned got, unsigned size)
{
    if (!card_spi_transfer(NULL, dst + got, size - got))
        return -1;
    return card_crc16(0, dst, size);
}
