/* USB Mass Storage Class, Bulk-Only Transport 1.0, with the commands of SPC
 * and SBC that computers send to a removable disk. Bulk OUT 02 and IN 82.
 * The sources and the choices are in README.md. */
#include "msc.h"
#include "otg.h"
#include <string.h>

static msc_t *m;

/* OFF: no configuration. WEDGE: stall both ways, WEDGED: until the reset. */
enum { OFF, COMMAND, CHECK, SEND, TAKE, HALT, STATUS, SENT, WEDGE, WEDGED };
enum { GOOD, FAILED, PHASE_ERROR }; /* bCSWStatus */
enum { NOT_READY = 2, MEDIUM_ERROR = 3, ILLEGAL_REQUEST = 5 };
enum { PACKET = 64, CBW = 31, CSW = 13 };

static const uint8_t device[] = {
    18, 1, 0, 2, 0, 0, 0, 64, 0x3a, 0x30, 2, 0x40, 0, 1, 1, 2, 3, 1,
};
static const uint8_t config[] = {
    9, 2, 32, 0, 1, 1, 0, 0x80, 50,
    9, 4, 0, 0, 2, 8, 6, 0x50, 0, /* transparent SCSI, bulk only */
    7, 5, 2, 2, PACKET, 0, 0,
    7, 5, 0x82, 2, PACKET, 0, 0,
};
_Static_assert(sizeof config == 32, "MSC descriptor sizes");

static unsigned word(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}

static uint32_t little(const uint8_t *p)
{
    return word(p) | (uint32_t)word(p + 2) << 16;
}

static void put_little(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = value >> 8 * i;
}

static unsigned big16(const uint8_t *p)
{
    return p[0] << 8 | p[1];
}

static uint32_t big(const uint8_t *p)
{
    return (uint32_t)big16(p) << 16 | big16(p + 2);
}

static void put_big(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = value >> (24 - 8 * i);
}

static int descriptor(unsigned v, unsigned lang, uint8_t *out)
{
    if (v == 0x100 && !lang) {
        memcpy(out, device, sizeof device);
        return sizeof device;
    }
    if (v == 0x200 && !lang) {
        memcpy(out, config, sizeof config);
        return sizeof config;
    }
    if (v == 0x300 && !lang) {
        memcpy(out, "\4\3\11\4", 4);
        return 4;
    }
    if ((lang && lang != 0x409) || v < 0x301 || v > 0x303)
        return USB_STALL;
    const char *s = v == 0x301 ? "SumiOS" : v == 0x302 ? "SumiOS SD card" : m->serial;
    unsigned len = 2;
    while (*s) {
        out[len++] = *s++;
        out[len++] = 0;
    }
    out[0] = len;
    out[1] = 3;
    return len;
}

/* Forget the command. A block in hand still ends: see card(). */
static void drop(unsigned phase)
{
    m->phase = phase;
    m->orphan = m->busy;
    m->blocks = m->done = m->at = m->limit = m->expected = 0;
    m->ejecting = false;
}

static void reset(void)
{
    drop(OFF);
    m->addressed = m->view.configured = m->view.prevented = m->view.suspended = false;
    m->stalled[0] = m->stalled[1] = false;
}

static void suspend(bool asleep)
{
    if (asleep && !m->view.suspended)
        m->view.since = m->now;
    m->view.suspended = asleep;
}

static bool configure(bool on)
{
    if (!otg_bulk(on))
        return false;
    drop(on ? COMMAND : OFF);
    m->stalled[0] = m->stalled[1] = false;
    return true;
}

/* A packet waits in the controller for the computer. */
static bool waiting(void)
{
    return !m->stalled[1] && !otg_bulk_ready();
}

/* SET_FEATURE and CLEAR_FEATURE of ENDPOINT_HALT. */
static bool halt(bool in, bool on)
{
    if (m->phase == WEDGED)
        return true; /* Only the reset recovery ends this. */
    /* In the middle of data nobody can tell afterwards what arrived. A lost
     * CSW goes out once more. */
    bool data = in && !m->stalled[1] &&
                (m->phase == SEND || m->phase == HALT || m->phase == STATUS);
    bool lost = in && m->phase == SENT && waiting();
    if (!otg_bulk_halt(in, on))
        return false;
    m->stalled[in] = on;
    if (data)
        m->phase = WEDGE;
    else if (lost)
        m->phase = STATUS;
    return true;
}

static bool recover(void)
{
    /* The stalls stay, says the standard. What still waits to be collected
     * must not pass for the answer to the next command. */
    if (waiting()) {
        if (!otg_bulk_halt(true, true))
            return false;
        m->stalled[1] = true;
    }
    drop(COMMAND);
    return true;
}

static int setup(const uint8_t b[8], uint8_t out[USB_CONTROL])
{
    unsigned v = word(b + 2), i = word(b + 4), len = word(b + 6);
    bool on = m->view.configured, bulk = on && (i == 2 || i == 0x82);
    switch (b[0] << 8 | b[1]) {
    case 0x8006: return descriptor(v, i, out);
    case 0x0005:
        if (!i && !len && v < 128 && !on) {
            otg_address(v);
            m->addressed = v != 0;
            return 0;
        }
        break;
    case 0x0009:
        if (m->addressed && v <= 1 && !len && !i && configure(v)) {
            m->view.configured = v;
            return 0;
        }
        break;
    case 0x8008:
        if (!v && !i && len == 1 && m->addressed) {
            out[0] = on;
            return 1;
        }
        break;
    case 0x8000: case 0x8100: case 0x8200:
        if (!v && len == 2 && ((b[0] == 0x80 && !i) || (b[0] == 0x81 && on && !i) ||
                               (b[0] == 0x82 && (!i || i == 0x80 || bulk)))) {
            out[0] = b[0] == 0x82 && bulk && m->stalled[i == 0x82];
            out[1] = 0;
            return 2;
        }
        break;
    case 0x0201: case 0x0203:
        if (!v && !len && bulk && halt(i == 0x82, b[1] == 3))
            return 0;
        break;
    case 0x810a:
        if (on && !v && !i && len == 1) {
            out[0] = 0;
            return 1;
        }
        break;
    case 0x010b:
        if (on && !v && !i && !len && configure(true))
            return 0;
        break;
    case 0x21ff: /* Bulk-Only Mass Storage Reset */
        if (on && !v && !i && !len && recover())
            return 0;
        break;
    case 0xa1fe: /* Get Max LUN */
        if (on && !v && !i && len == 1) {
            out[0] = 0;
            return 1;
        }
        break;
    }
    return USB_STALL;
}

static bool output(const uint8_t *data, unsigned size)
{
    (void)data;
    (void)size;
    return false;
}

static void fail(unsigned key, unsigned code, unsigned qualifier)
{
    m->status = FAILED;
    m->sense[0] = key;
    m->sense[1] = code;
    m->sense[2] = qualifier;
    m->sense_valid = false;
}

static void bad_field(void)
{
    fail(ILLEGAL_REQUEST, 0x24, 0);
}

static bool present(void)
{
    if (!m->view.gone && !m->view.ejected)
        return true;
    fail(NOT_READY, 0x3a, 0);
    return false;
}

static bool within(const uint8_t *b, uint32_t count)
{
    if (!present())
        return false;
    if ((uint64_t)big(b + 2) + count <= m->disk.sectors)
        return true;
    fail(ILLEGAL_REQUEST, 0x21, 0);
    return false;
}

/* Data for the computer, at most what the command leaves room for. */
static void answer(uint32_t size, uint32_t room)
{
    m->limit = size < room ? size : room;
}

static void inquiry(const uint8_t *b)
{
    uint8_t *r = m->reply;
    unsigned serial = strlen(m->serial), size;
    if ((b[1] & 2) || (!(b[1] & 1) && b[2])) {
        bad_field();
        return;
    }
    r[1] = b[2];
    if (!(b[1] & 1)) {
        r[1] = 0x80; /* removable */
        r[2] = 4;    /* SPC-2 */
        r[3] = 2;
        memcpy(r + 8, "SumiOS  SD card         1.0 ", 28);
        size = 36;
    } else if (b[2] == 0) {
        memcpy(r + 4, "\x00\x80\x83", 3);
        size = 7;
    } else if (b[2] == 0x80) {
        memcpy(r + 4, m->serial, serial);
        size = 4 + serial;
    } else if (b[2] == 0x83) {
        r[4] = 2; /* ASCII */
        r[5] = 1; /* vendor and a number of its own, for this unit */
        r[7] = 8 + serial;
        memcpy(r + 8, "SumiOS  ", 8);
        memcpy(r + 16, m->serial, serial);
        size = 16 + serial;
    } else {
        bad_field();
        return;
    }
    if (b[1] & 1)
        r[3] = size - 4;
    else
        r[4] = size - 5;
    answer(size, big16(b + 3));
}

/* Not write protected, no write cache, no block descriptor. */
static void mode_sense(const uint8_t *b, bool ten)
{
    unsigned page = b[2] & 63, head = ten ? 8 : 4;
    unsigned size = head + (page ? 20 : 0);
    if ((page && page != 8 && page != 63) || (b[3] && (page != 63 || b[3] != 255))) {
        bad_field();
        return;
    }
    if (b[2] >> 6 == 3) {
        fail(ILLEGAL_REQUEST, 0x39, 0);
        return;
    }
    if (page) {
        m->reply[head] = 8;
        m->reply[head + 1] = 18;
    }
    m->reply[ten] = size - (ten ? 2 : 1);
    answer(size, ten ? big16(b + 7) : b[4]);
}

static void request_sense(const uint8_t *b)
{
    if (b[1] & 1) {
        bad_field();
        return;
    }
    if (!m->sense[0] && !present())
        m->status = GOOD;
    uint8_t *r = m->reply;
    r[0] = 0x70 | m->sense_valid << 7;
    r[2] = m->sense[0];
    if (m->sense_valid)
        put_big(r + 3, m->sense_lba);
    r[7] = 10;
    r[12] = m->sense[1];
    r[13] = m->sense[2];
    answer(18, b[4]);
    memset(m->sense, 0, sizeof m->sense);
    m->sense_valid = false;
}

static void start_stop(const uint8_t *b)
{
    bool eject = (b[4] & 3) == 2;
    if (b[4] >> 4) {
        bad_field(); /* no power conditions */
    } else if (eject && m->view.prevented) {
        fail(ILLEGAL_REQUEST, 0x53, 2);
    } else if (eject) {
        m->ejecting = true;
        m->phase = CHECK;
    } else if (b[4] & 1) {
        present();
    }
}

/* Sets the status, and what the device would send (limit) or move to or from
 * the card (first, blocks). Runs inside otg_poll(), so nothing starts here. */
static void execute(const uint8_t *b, unsigned length, bool lun)
{
    static const uint8_t sizes[] = {6, 10, 10, 0, 16, 12, 0, 0};
    unsigned op = b[0];
    uint8_t *r = m->reply;
    if (op != 3) {
        memset(m->sense, 0, sizeof m->sense);
        m->sense_valid = false;
    }
    if (lun) {
        fail(ILLEGAL_REQUEST, 0x25, 0);
        return;
    }
    if (length < sizes[op >> 5]) {
        bad_field();
        return;
    }
    memset(r, 0, sizeof m->reply);
    uint32_t last = m->disk.sectors - 1;
    unsigned count = big16(b + 7);
    switch (op) {
    case 0x00: present(); return;                /* TEST UNIT READY */
    case 0x03: request_sense(b); return;
    case 0x12: inquiry(b); return;
    case 0x1a: mode_sense(b, false); return;
    case 0x5a: mode_sense(b, true); return;
    case 0x1b: start_stop(b); return;
    case 0x1e: /* PREVENT ALLOW MEDIUM REMOVAL */
        if (b[4] & 2)
            bad_field();
        else if (present())
            m->view.prevented = b[4] & 1;
        return;
    case 0x23: /* READ FORMAT CAPACITIES */
        if (!present())
            return;
        r[3] = 8;
        put_big(r + 4, last == UINT32_MAX ? last : last + 1);
        put_big(r + 8, 2u << 24 | MSC_BLOCK); /* formatted */
        answer(12, count);
        return;
    case 0x25: /* READ CAPACITY(10) */
        if (!present())
            return;
        if (!(b[8] & 1) && big(b + 2)) {
            bad_field();
            return;
        }
        put_big(r, last);
        put_big(r + 4, MSC_BLOCK);
        answer(8, 8);
        return;
    case 0x9e: /* READ CAPACITY(16) */
        if ((b[1] & 31) != 0x10) {
            bad_field();
            return;
        }
        if (!present())
            return;
        put_big(r + 4, last);
        put_big(r + 8, MSC_BLOCK);
        answer(32, big(b + 10));
        return;
    case 0xa0: /* REPORT LUNS */
        if (b[2] > 2) {
            bad_field();
            return;
        }
        r[3] = b[2] == 1 ? 0 : 8; /* 1 asks for the well known ones only */
        answer(8 + r[3], big(b + 6));
        return;
    case 0x28: case 0x2a: /* READ(10), WRITE(10) */
        if (!within(b, count))
            return;
        m->first = big(b + 2);
        m->blocks = count;
        m->limit = count * MSC_BLOCK;
        return;
    case 0x2f: /* VERIFY(10) */
        if (b[1] & 6) {
            bad_field();
            return;
        }
        if (within(b, count)) {
            m->first = big(b + 2);
            m->blocks = count;
            m->phase = CHECK;
        }
        return;
    case 0x35: /* SYNCHRONIZE CACHE(10): only a block in hand can be open. */
        if (within(b, count))
            m->phase = CHECK;
        return;
    }
    fail(ILLEGAL_REQUEST, 0x20, 0);
}

static void command(const uint8_t *p, unsigned size)
{
    if (size != CBW || memcmp(p, "USBC", 4) || (p[12] & 127) || p[13] > 15 ||
        !p[14] || p[14] > 16) {
        m->phase = WEDGE;
        return;
    }
    ++m->view.commands;
    m->tag = little(p + 4);
    m->expected = little(p + 8);
    m->in = p[12] >> 7 || !m->expected;
    m->status = GOOD;
    m->ended = false;
    m->at = m->limit = m->blocks = m->done = 0;
    m->phase = m->in ? SEND : TAKE;
    execute(p + 15, p[14], p[13]);
    /* The wrapper and the command disagree: hands off the card. */
    if (m->limit && (m->limit > m->expected || m->in != (p[15] != 0x2a)))
        m->status = PHASE_ERROR;
    if (m->status)
        m->limit = m->blocks = 0;
    m->view.open = m->phase == TAKE && m->blocks;
}

static uint8_t *slot(uint32_t block)
{
    return m->disk.buffer + block % m->disk.blocks * MSC_BLOCK;
}

static void take(const uint8_t *packet, unsigned size)
{
    unsigned want = m->expected - m->at < PACKET ? m->expected - m->at : PACKET;
    bool wanted = m->at < m->limit;
    if (size != want) {
        m->ended = true;
        if (!m->status && (size > want || wanted))
            m->status = PHASE_ERROR;
        return;
    }
    if (!m->status && wanted)
        memcpy(slot(m->at / MSC_BLOCK) + m->at % MSC_BLOCK, packet, size);
    m->at += size;
}

static void receive(const uint8_t *packet, unsigned size)
{
    if (m->finishing)
        return;
    if (m->phase == COMMAND)
        command(packet, size);
    else if (m->phase == TAKE)
        take(packet, size);
}

static void send(void)
{
    if (m->at == m->limit) {
        m->phase = m->at < m->expected ? HALT : STATUS;
        return;
    }
    if (!otg_bulk_ready() || (m->blocks && m->at / MSC_BLOCK == m->done))
        return;
    unsigned size = m->limit - m->at < PACKET ? m->limit - m->at : PACKET;
    otg_bulk_send(m->blocks ? slot(m->at / MSC_BLOCK) + m->at % MSC_BLOCK : m->reply + m->at, size);
    m->at += size;
    if (m->blocks && m->at % MSC_BLOCK == 0)
        ++m->view.read;
}

static void listen(void)
{
    bool all = m->ended || m->at == m->expected;
    if (all && !m->busy && (m->status || m->done == m->blocks))
        m->phase = STATUS;
    else if (!all && (m->status || m->at >= m->limit ||
                      (!m->orphan && m->at / MSC_BLOCK - m->done < m->disk.blocks)))
        otg_bulk_listen();
}

static void status(void)
{
    uint8_t csw[CSW] = "USBS";
    uint32_t moved = m->in ? m->at : m->done * MSC_BLOCK;
    put_little(csw + 4, m->tag);
    put_little(csw + 8, m->expected - moved);
    csw[12] = m->status;
    otg_bulk_send(csw, sizeof csw);
    m->phase = SENT;
}

static void usb(void)
{
    bool collected = m->phase == SENT && otg_bulk_ready();
    if (collected)
        m->view.open = false;
    if (m->finishing || m->broken || m->view.suspended)
        return;
    if (m->phase == WEDGE) {
        if (otg_bulk_halt(true, true) && otg_bulk_halt(false, true)) {
            m->stalled[0] = m->stalled[1] = true;
            m->phase = WEDGED;
        }
        return;
    }
    if (collected) {
        m->view.ejected |= m->ejecting;
        drop(COMMAND);
    }
    if (m->phase == COMMAND)
        otg_bulk_listen();
    if (m->phase == CHECK && !m->busy && (m->status || m->done == m->blocks)) {
        m->blocks = m->done = 0;
        m->phase = m->in ? SEND : TAKE;
    }
    if (m->phase == SEND)
        send();
    if (m->phase == TAKE)
        listen();
    if (m->phase == HALT && otg_bulk_ready() && otg_bulk_halt(true, true)) {
        m->stalled[1] = true;
        m->phase = STATUS;
    }
    if (m->phase == STATUS && otg_bulk_ready())
        status();
}

/* The next block of the command, if the buffer has it or has room for it. */
static bool next(void)
{
    if (m->finishing || m->broken || m->status || m->done == m->blocks)
        return false;
    uint32_t at = m->at / MSC_BLOCK;
    if (m->phase == SEND ? m->done - at >= m->disk.blocks : m->phase == TAKE && at <= m->done)
        return false;
    m->writes = m->phase == TAKE;
    m->card = m->first + m->done;
    m->slot = m->done;
    m->busy = true;
    return true;
}

/* One step of the card. A block once begun always ends here, whatever became
 * of its command. True when it has ended. */
static bool card(void)
{
    if (!m->busy && !next())
        return false;
    uint8_t *block = slot(m->slot);
    enum msc_result result = m->writes ? m->disk.write(m->disk.context, m->card, block)
                                       : m->disk.read(m->disk.context, m->card, block);
    if (result == MSC_WAIT)
        return false;
    bool ours = !m->orphan;
    m->busy = m->orphan = false;
    if (result == MSC_READY) {
        m->view.written += m->writes;
        m->done += ours;
        return true;
    }
    if (result == MSC_GONE)
        m->view.gone = true;
    if (m->done < m->blocks && !m->status && (ours || m->view.gone)) {
        if (present()) {
            fail(MEDIUM_ERROR, m->writes ? 0x0c : 0x11, 0);
            m->sense_valid = true;
            m->sense_lba = m->card;
        }
        /* What was read before still goes out. */
        if (m->phase == SEND)
            m->limit = m->done * MSC_BLOCK;
    }
    return true;
}

static bool hexadecimal(const char *s)
{
    while ((*s >= '0' && *s <= '9') || (*s >= 'A' && *s <= 'F'))
        ++s;
    return !*s;
}

bool msc_open(msc_t *memory, const msc_disk_t *disk)
{
    static const otg_function_t storage = {setup, output, reset, suspend, receive};
    unsigned serial = disk->serial ? strlen(disk->serial) : 0;
    if (m || !memory || !disk->read || !disk->write || !disk->buffer || !disk->blocks ||
        !disk->sectors || disk->sectors > 1ULL << 32 || serial < 12 || serial > MSC_SERIAL ||
        !hexadecimal(disk->serial) || !otg_start(&storage))
        return false;
    m = memory;
    memset(m, 0, sizeof *m);
    m->disk = *disk;
    memcpy(m->serial, disk->serial, serial);
    return true;
}

bool msc_step(uint32_t now)
{
    if (!m)
        return false;
    m->now = now;
    if (!m->broken && !otg_poll()) {
        m->broken = true;
        drop(OFF);
    }
    usb();
    if (card())
        usb();
    return !m->broken;
}

msc_view_t msc_view(void)
{
    if (!m)
        return (msc_view_t){0};
    msc_view_t view = m->view;
    view.reading = m->blocks && m->phase == SEND;
    view.writing = (m->busy && m->writes) || (m->blocks && m->phase == TAKE);
    return view;
}

void msc_finish(void)
{
    if (m)
        m->finishing = true;
}

bool msc_rested(void)
{
    return m && m->finishing && !m->busy;
}

bool msc_close(void)
{
    if (!m || m->busy)
        return false;
    otg_connect(false);
    memset(m, 0, sizeof *m);
    m = NULL;
    return true;
}
