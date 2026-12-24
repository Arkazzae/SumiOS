#include "hci_model.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Vol 1 Part F */
enum {
    OK = 0, UNKNOWN_COMMAND = 0x01, NO_CONNECTION = 0x02, MEMORY = 0x07, DISALLOWED = 0x0c,
    INVALID = 0x12, LOCAL_HOST = 0x16,
};

static void wrong(hci_model_t *m, const char *format, ...)
{
    if (m->wrongs++)
        return;
    va_list args;
    va_start(args, format);
    vsnprintf(m->wrong, sizeof m->wrong, format, args);
    va_end(args);
}

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static void put16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static uint64_t get64(const uint8_t *p)
{
    uint64_t v = 0;
    for (unsigned i = 8; i--;)
        v = v << 8 | p[i];
    return v;
}

/* 6.27, by octet and bit. */
static const uint8_t KNOWN[][2] = {
    {0, 5}, {5, 6}, {5, 7}, {10, 5}, {10, 6}, {10, 7}, {14, 3}, {14, 5}, {15, 1},
    {25, 0}, {25, 1}, {25, 2}, {25, 4}, {25, 5}, {25, 6}, {25, 7}, {26, 0}, {26, 1}, {27, 2}, {28, 1}, {28, 2},
    {33, 6}, {34, 3}, {34, 5}, {35, 1},
};

static void reset(hci_model_t *m)
{
    m->advertising = m->resolving = m->random = false;
    m->list = 0;
    m->up = m->ending = m->encrypted = m->key_asked = m->update_asked = false;
    m->outstanding = 0;
    m->paced = false;
    m->host_size = m->host_count = m->host_used = 0;
    m->mask = 0x00001fffffffffff;       /* 7.3.1 */
    m->le_mask = 0x1f;                  /* 7.8.1 */
}

void model_init(hci_model_t *m, vh_ring_t *to, vh_ring_t *from)
{
    memset(m, 0, sizeof *m);
    m->to = to;
    m->from = from;
    m->credits = 1;
    m->allowed = 1;                     /* 4.4: one after power-on */
    m->acl_size = 251;
    m->acl_count = 4;
    m->power = 6;
    for (unsigned i = 0; i < sizeof KNOWN / sizeof KNOWN[0]; ++i)
        m->commands[KNOWN[i][0]] |= (uint8_t)(1u << KNOWN[i][1]);
    reset(m);
}

void model_raw(hci_model_t *m, const void *packet, unsigned size)
{
    if (!m->mute)
        vh_push(m->from, packet, size, NULL, 0);
}

void model_event(hci_model_t *m, uint8_t code, const uint8_t *p, unsigned n)
{
    /* Command Complete, Command Status and Number Of Completed Packets have
     * no bit of their own. */
    bool always = code == 0x0e || code == 0x0f || code == 0x13;
    if (!always && !(m->mask >> (code < 0x3e ? code - 1 : 61) & 1))
        return;
    uint8_t packet[VH_PACKET] = {4, code, (uint8_t)n};
    if (n)
        memcpy(packet + 3, p, n);
    model_raw(m, packet, 3 + n);
}

void model_le_event(hci_model_t *m, uint8_t subevent, const uint8_t *p, unsigned n)
{
    uint8_t body[64] = {subevent};
    if (!(m->le_mask >> (subevent - 1) & 1))
        return;
    memcpy(body + 1, p, n);
    model_event(m, 0x3e, body, 1 + n);
}

static void complete(hci_model_t *m, uint16_t opcode, const uint8_t *p, unsigned n)
{
    uint8_t body[70] = {m->credits};
    put16(body + 1, opcode);
    memcpy(body + 3, p, n);
    m->allowed = m->credits;
    model_event(m, 0x0e, body, 3 + n);
}

static void status(hci_model_t *m, uint16_t opcode, uint8_t what)
{
    uint8_t body[4] = {what, m->credits};
    put16(body + 2, opcode);
    m->allowed = m->credits;
    model_event(m, 0x0f, body, sizeof body);
}

static void end(hci_model_t *m, uint8_t reason)
{
    uint8_t body[4] = {OK, 0, 0, reason};
    put16(body + 1, m->handle);
    m->up = m->ending = m->encrypted = m->key_asked = m->update_asked = false;
    m->outstanding = 0;
    m->host_used = 0;                   /* 4.1.2: taken as completed */
    model_event(m, 0x05, body, sizeof body);
}

static bool linked(const hci_model_t *m, const uint8_t *p)
{
    return m->played || (m->up && get16(p) == m->handle);
}

/* One command whose length is right. The answer's parameters go to `out`,
 * their number comes back. */
static unsigned carry_out(hci_model_t *m, uint16_t opcode, const uint8_t *p, uint8_t *out)
{
    unsigned a = 0, b = 0;
    switch (opcode) {
    case 0x0c01:                        /* Set Event Mask */
        m->mask = get64(p);
        break;
    case 0x0c03:                        /* Reset */
        reset(m);
        ++m->resets;
        break;
    case 0x0c31:                        /* Set Controller To Host Flow Control, 7.3.38 */
        if (p[0] > 3)
            out[0] = INVALID;
        else if (m->up)
            out[0] = DISALLOWED;
        else
            m->paced = p[0] & 1;
        break;
    case 0x0c33:                        /* Host Buffer Size, 7.3.39 */
        m->host_size = get16(p);
        m->host_count = get16(p + 3);
        if (m->host_size < 27 || !m->host_count)
            out[0] = INVALID;
        break;
    case 0x1001:                        /* Read Local Version Information */
        memcpy(out + 1, "\x0a\x34\x12\x0a\xff\xff\x78\x56", 8);
        return 9;
    case 0x1002:                        /* Read Local Supported Commands */
        memcpy(out + 1, m->commands, 64);
        return 65;
    case 0x2001:                        /* LE Set Event Mask */
        m->le_mask = get64(p);
        break;
    case 0x2002:                        /* LE Read Buffer Size */
        put16(out + 1, m->acl_size);
        out[3] = m->acl_count;
        return 4;
    case 0x2007:                        /* LE Read Advertising Physical Channel Tx Power, 7.8.6 */
        out[1] = (uint8_t)m->power;
        return 2;
    case 0x2005:                        /* LE Set Random Address */
        if (m->advertising && !m->played)
            out[0] = DISALLOWED;
        else
            m->random = true;
        break;
    case 0x2006:                        /* LE Set Advertising Parameters, 7.8.5 */
        a = get16(p);
        b = get16(p + 2);
        if (a < 0x20 || b > 0x4000 || a > b || p[4] > 4 || p[5] > 3 || !p[13] || p[13] > 7 || p[14] > 3)
            out[0] = INVALID;
        else if (m->advertising && !m->played)
            out[0] = DISALLOWED;
        else
            memcpy(m->parameters, p, sizeof m->parameters);
        break;
    case 0x2008:                        /* LE Set Advertising Data */
    case 0x2009:                        /* LE Set Scan Response Data */
        if (p[0] > 31)
            out[0] = INVALID;
        else
            memcpy(opcode == 0x2008 ? m->data : m->response, p, 32);
        break;
    case 0x200a:                        /* LE Set Advertising Enable */
        if (p[0] > 1 || (p[0] && m->parameters[5] & 1 && !m->random)) {
            out[0] = INVALID;
        } else {
            if (p[0] && m->up)
                wrong(m, "advertises beside its link");
            m->advertisements = (uint8_t)(m->advertisements + p[0]);
            m->advertising = p[0];
        }
        break;
    case 0x201a:                        /* LE Long Term Key Request Reply */
    case 0x201b:                        /* and Negative Reply */
        memcpy(out + 1, p, 2);
        if (!linked(m, p)) {
            out[0] = NO_CONNECTION;
        } else if (!m->key_asked && !m->played) {
            out[0] = DISALLOWED;
        } else {
            m->key_asked = false;
            m->key_given = opcode == 0x201a;
            if (m->key_given)
                memcpy(m->key, p + 2, 16);
        }
        return 3;
    case 0x2022:                        /* LE Set Data Length, 7.8.33 */
        memcpy(out + 1, p, 2);
        a = get16(p + 2);
        b = get16(p + 4);
        out[0] = !linked(m, p) ? NO_CONNECTION : a < 27 || a > 251 || b < 328 || b > 17040 ? INVALID : OK;
        return 3;
    case 0x2027:                        /* LE Add Device To Resolving List, 7.8.38 */
        if (m->resolving && (m->advertising || m->up) && !m->played)
            out[0] = DISALLOWED;
        else if (p[0] > 1)
            out[0] = INVALID;
        else if (m->list == MODEL_LIST)
            out[0] = MEMORY;
        else
            ++m->list;
        memcpy(m->peer_irk, p + 7, 16);
        memcpy(m->local_irk, p + 23, 16);
        break;
    case 0x2029:                        /* LE Clear Resolving List */
        if (m->resolving && m->advertising && !m->played)
            out[0] = DISALLOWED;
        else
            m->list = 0;
        break;
    case 0x202d:                        /* LE Set Address Resolution Enable */
        if (m->advertising && !m->played)
            out[0] = DISALLOWED;
        else
            m->resolving = p[0];
        break;
    }
    return 1;
}

/* Opcode, length of its parameters, whether Command Status answers it. */
static const struct {
    uint16_t opcode;
    uint8_t size;
    bool later;
} COMMANDS[] = {
    {0x0406, 3, true}, {0x0c01, 8, false}, {0x0c03, 0, false}, {0x0c31, 1, false}, {0x0c33, 7, false},
    {0x1001, 0, false}, {0x1002, 0, false}, {0x2001, 8, false}, {0x2002, 0, false}, {0x2005, 6, false},
    {0x2006, 15, false}, {0x2007, 0, false}, {0x2008, 32, false}, {0x2009, 32, false}, {0x200a, 1, false}, {0x2013, 14, true},
    {0x201a, 18, false}, {0x201b, 2, false}, {0x2022, 6, false}, {0x2027, 39, false}, {0x2029, 0, false},
    {0x202d, 1, false},
};

static void later(hci_model_t *m, uint16_t opcode, const uint8_t *p)
{
    if (!linked(m, p)) {
        status(m, opcode, NO_CONNECTION);
    } else if (opcode == 0x0406) {      /* Disconnect, 7.1.6 */
        bool fine = p[2] == 0x05 || (p[2] >= 0x13 && p[2] <= 0x15) || p[2] == 0x1a || p[2] == 0x29 || p[2] == 0x3b;
        status(m, opcode, !fine ? INVALID : m->ending ? DISALLOWED : OK);
        m->ending = fine;               /* until model_disconnect() */
    } else {                            /* LE Connection Update, 7.8.18 */
        unsigned least = get16(p + 2), most = get16(p + 4), latency = get16(p + 6), time = get16(p + 8);
        bool fine = least >= 6 && most <= 3200 && least <= most && latency <= 499 && time >= 10 &&
                    time <= 3200 && time * 4 > (1 + latency) * most;
        status(m, opcode, fine ? OK : INVALID);
        m->update_asked = fine;
    }
}

static void command(hci_model_t *m, const uint8_t *packet, unsigned size)
{
    uint16_t opcode = size >= 4 ? get16(packet + 1) : 0;
    const uint8_t *p = packet + 4;
    if (size < 4 || size != 4u + packet[3]) {
        wrong(m, "command of %u bytes says %u", size, packet[3]);
        return;
    }
    if (m->seen)
        m->seen(packet, size);
    m->last = opcode;
    ++m->taken;
    if (opcode == 0x0c35) {             /* Host Number Of Completed Packets, 7.3.40 */
        if (packet[3] != 1 + 4 * p[0])
            wrong(m, "completed packets: %u bytes for %u handles", packet[3], p[0]);
        else if (m->up && get16(p + 1) == m->handle) {
            if (get16(p + 3) > m->host_used)
                wrong(m, "%u packets returned, %u were out", get16(p + 3), m->host_used);
            else
                m->host_used = (uint16_t)(m->host_used - get16(p + 3));
        }
        return;                         /* no credit taken, no answer */
    }
    if (!m->allowed)
        wrong(m, "command 0x%04x without a credit", opcode);
    else
        --m->allowed;
    if (opcode == m->refuse) {
        m->refuse = 0;
        uint8_t out[65] = {m->status};
        if (opcode == 0x0406 || opcode == 0x2013)
            status(m, opcode, m->status);
        else
            complete(m, opcode, out, 1);
        return;
    }
    for (unsigned i = 0; i < sizeof COMMANDS / sizeof COMMANDS[0]; ++i) {
        if (COMMANDS[i].opcode != opcode)
            continue;
        uint8_t out[65] = {OK};
        if (COMMANDS[i].size != packet[3]) {
            wrong(m, "command 0x%04x with %u bytes", opcode, packet[3]);
            status(m, opcode, INVALID);
        } else if (COMMANDS[i].later) {
            later(m, opcode, p);
        } else {
            unsigned n = carry_out(m, opcode, p, out);
            if (out[0] == INVALID)
                wrong(m, "command 0x%04x with parameters out of range", opcode);
            complete(m, opcode, out, n);
        }
        return;
    }
    wrong(m, "command 0x%04x is not known", opcode);
    status(m, opcode, UNKNOWN_COMMAND);
}

static void data(hci_model_t *m, const uint8_t *packet, unsigned size)
{
    unsigned n = size - 5, flags = packet[2] >> 4;
    if (size < 5 || n != get16(packet + 3)) {
        wrong(m, "data of %u bytes says %u", size, get16(packet + 3));
        return;
    }
    if (m->seen)
        m->seen(packet, size);
    if (m->played)
        return;
    if (flags > 1)                      /* 5.4.2: 00 or 01 for LE */
        wrong(m, "data with the flags %u", flags);
    if (n > m->acl_size || !n)
        wrong(m, "data of %u bytes, buffers have %u", n, m->acl_size);
    if (!m->up || (get16(packet + 1) & 0xfff) != m->handle)
        return;                         /* for a link that has gone */
    if (m->outstanding == m->acl_count) {
        wrong(m, "more data than buffers");
        model_event(m, 0x1a, (const uint8_t *)"\1", 1);
        return;
    }
    ++m->outstanding;
    m->flags = (uint8_t)flags;
    if (m->sent_size + n <= sizeof m->sent) {
        memcpy(m->sent + m->sent_size, packet + 5, n);
        m->sent_size += n;
    }
}

void model_run(hci_model_t *m)
{
    uint8_t packet[VH_PACKET];
    unsigned size;
    while (!m->stopped && (size = vh_pop(m->to, packet))) {
        if (packet[0] == 1)
            command(m, packet, size);
        else if (packet[0] == 2)
            data(m, packet, size);
        else
            wrong(m, "a packet of type %u", packet[0]);
    }
}

/* ---- The radio */

void model_connect(hci_model_t *m, const uint8_t peer[6], uint16_t timeout)
{
    uint8_t body[30] = {OK, MODEL_HANDLE, 0, 1, 1};     /* peripheral, a random address */
    m->up = true;
    m->ending = false;
    m->handle = MODEL_HANDLE;
    m->advertising = false;             /* 7.8.9 */
    memcpy(body + 5, peer, 6);
    /* 7.7.65.10 takes the place of 7.7.65.1 once it is let through. */
    bool enhanced = m->le_mask >> 9 & 1;
    uint8_t *q = body + (enhanced ? 23 : 11);
    put16(q, 24);
    put16(q + 2, 0);
    put16(q + 4, timeout);
    model_le_event(m, enhanced ? 0x0a : 0x01, body, enhanced ? 30 : 18);
}

void model_disconnect(hci_model_t *m, uint8_t reason) { end(m, m->ending ? LOCAL_HOST : reason); }

bool model_data(hci_model_t *m, uint8_t boundary, const void *bytes, unsigned size)
{
    uint8_t packet[VH_PACKET] = {2};
    if (m->paced && m->host_used == m->host_count)
        return false;                   /* 4.2: it waits in the controller */
    put16(packet + 1, m->handle | (unsigned)boundary << 12);
    put16(packet + 3, size);
    memcpy(packet + 5, bytes, size);
    ++m->host_used;
    model_raw(m, packet, 5 + size);
    return true;
}

void model_completed(hci_model_t *m, uint16_t count)
{
    uint8_t body[5] = {1};
    put16(body + 1, m->handle);
    put16(body + 3, count);
    m->outstanding = (uint8_t)(count > m->outstanding ? 0 : m->outstanding - count);
    model_event(m, 0x13, body, sizeof body);
}

void model_ask_key(hci_model_t *m, const uint8_t rand[8], uint16_t ediv)
{
    uint8_t body[12];
    put16(body, m->handle);
    memcpy(body + 2, rand, 8);
    put16(body + 10, ediv);
    m->key_asked = true;
    model_le_event(m, 0x05, body, sizeof body);
}

void model_encrypted(hci_model_t *m, uint8_t what)
{
    uint8_t body[4] = {what, 0, 0, !what};
    put16(body + 1, m->handle);
    m->encrypted = !what;
    model_event(m, 0x08, body, sizeof body);
}
