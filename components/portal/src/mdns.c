#include "portal/mdns.h"

#include <string.h>

enum {
    HEADER = 12,
    TYPE_A = 1,
    TYPE_NSEC = 47,
    TYPE_ANY = 255,
    CLASS_IN = 1,
    CLASS_ANY = 255,
    TOP_BIT = 0x8000, /* Of a question's class it asks for a unicast reply, of a record's class it
                       * says the record replaces what caches hold. */
    RESPONSE = 0x8000,
    AUTHORITATIVE = 0x0400,
    NAME_MAX = 255, /* Bytes of a name as it travels, with the closing zero. */
    POINTERS_MAX = 32,
    NAME_HERE = 0xc000 | HEADER, /* The first name of every packet built here is at byte 12. */
};

enum { ANSWERS, AUTHORITIES, ADDITIONALS };

typedef struct {
    uint16_t type, klass;
    bool ours;
} question_t;

typedef struct {
    uint16_t type, klass, size;
    uint32_t ttl;
    size_t at; /* Of the record's data in the packet. */
    uint8_t section;
    bool ours;
} record_t;

typedef struct {
    uint16_t id, flags;
    int questions, records;
    question_t question[PORTAL_MDNS_QUESTIONS];
    record_t record[PORTAL_MDNS_RECORDS];
} message_t;

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint8_t lower(uint8_t c)
{
    return c >= 'A' && c <= 'Z' ? (uint8_t)(c + 32) : c;
}

/* Reads the name at *at into `out` with its letters lowered, and moves *at past it. Every pointer
 * has to go to a place before the run of labels it ends, so each jump lands lower than the last and
 * no chain of pointers can turn in a circle; the count of jumps and the length of the name are
 * capped as well. */
static bool read_name(const uint8_t *data, size_t size, size_t *at, uint8_t out[NAME_MAX],
                      size_t *out_size)
{
    size_t pos = *at, run = *at, n = 0;
    int jumps = 0;
    for (;;) {
        if (pos >= size)
            return false;
        uint8_t len = data[pos];
        if ((len & 0xc0) == 0xc0) {
            if (pos + 1 >= size || ++jumps > POINTERS_MAX)
                return false;
            size_t target = (size_t)(len & 0x3f) << 8 | data[pos + 1];
            if (target >= run)
                return false;
            if (jumps == 1)
                *at = pos + 2;
            pos = run = target;
            continue;
        }
        if (len & 0xc0) /* 64 and more, or the label types nobody uses. */
            return false;
        if (n + 1 + len > NAME_MAX)
            return false;
        out[n++] = len;
        if (!len)
            break;
        if (pos + 1 + len > size)
            return false;
        for (size_t i = 0; i < len; i++)
            out[n++] = lower(data[pos + 1 + i]);
        pos += 1 + len;
    }
    if (!jumps)
        *at = pos + 1;
    *out_size = n;
    return true;
}

static bool parse(const portal_mdns_t *m, const uint8_t *data, size_t size, message_t *msg)
{
    if (!data || size < HEADER)
        return false;
    msg->id = get16(data);
    msg->flags = get16(data + 2);
    unsigned counts[4] = {get16(data + 4), get16(data + 6), get16(data + 8), get16(data + 10)};
    msg->questions = msg->records = 0;
    size_t at = HEADER;
    uint8_t name[NAME_MAX];
    size_t name_size;
    /* What is past the caps is left unread; a packet that ends before its counts do is refused. */
    for (unsigned i = 0; i < counts[0]; i++) {
        if (msg->questions == PORTAL_MDNS_QUESTIONS)
            return true;
        if (!read_name(data, size, &at, name, &name_size) || at + 4 > size)
            return false;
        question_t *q = &msg->question[msg->questions++];
        q->type = get16(data + at);
        q->klass = get16(data + at + 2);
        q->ours = name_size == m->wire_size && !memcmp(name, m->wire, name_size);
        at += 4;
    }
    for (int section = ANSWERS; section <= ADDITIONALS; section++)
        for (unsigned i = 0; i < counts[1 + section]; i++) {
            if (msg->records == PORTAL_MDNS_RECORDS)
                return true;
            if (!read_name(data, size, &at, name, &name_size) || at + 10 > size)
                return false;
            record_t *r = &msg->record[msg->records++];
            r->type = get16(data + at);
            r->klass = get16(data + at + 2);
            r->ttl = get32(data + at + 4);
            r->size = get16(data + at + 8);
            r->at = at + 10;
            r->section = (uint8_t)section;
            r->ours = name_size == m->wire_size && !memcmp(name, m->wire, name_size);
            if (r->at + r->size > size)
                return false;
            at = r->at + r->size;
        }
    return true;
}

/* --- Building packets --- */

typedef struct {
    uint8_t *data;
    size_t n;
} writer_t;

static void put16(writer_t *w, uint16_t v)
{
    w->data[w->n++] = (uint8_t)(v >> 8);
    w->data[w->n++] = (uint8_t)v;
}

static void put32(writer_t *w, uint32_t v)
{
    put16(w, (uint16_t)(v >> 16));
    put16(w, (uint16_t)v);
}

/* The name in full the first time, and after that as a pointer to it. */
static void put_name(writer_t *w, const portal_mdns_t *m)
{
    if (w->n == HEADER) {
        memcpy(w->data + w->n, m->wire, m->wire_size);
        w->n += m->wire_size;
    } else {
        put16(w, NAME_HERE);
    }
}

static writer_t start(portal_mdns_packet_t *out, uint16_t id, uint16_t flags, uint16_t questions,
                      uint16_t answers, uint16_t authorities, uint16_t additionals)
{
    writer_t w = {out->data, 0};
    put16(&w, id);
    put16(&w, flags);
    put16(&w, questions);
    put16(&w, answers);
    put16(&w, authorities);
    put16(&w, additionals);
    out->address = PORTAL_MDNS_GROUP;
    out->port = PORTAL_MDNS_PORT;
    out->unicast = false;
    return w;
}

static void put_a(writer_t *w, const portal_mdns_t *m, uint16_t klass, uint32_t ttl)
{
    put_name(w, m);
    put16(w, TYPE_A);
    put16(w, klass);
    put32(w, ttl);
    put16(w, 4);
    put32(w, m->address);
}

/* That the name has an address record and nothing else. The next name is written in full, as
 * plain DNS wants it, since legacy resolvers read these too. */
static void put_nsec(writer_t *w, const portal_mdns_t *m, uint16_t klass, uint32_t ttl)
{
    put_name(w, m);
    put16(w, TYPE_NSEC);
    put16(w, klass);
    put32(w, ttl);
    put16(w, (uint16_t)(m->wire_size + 3));
    memcpy(w->data + w->n, m->wire, m->wire_size);
    w->n += m->wire_size;
    /* Window 0, one byte of bits, the bit of type 1. */
    w->data[w->n++] = 0;
    w->data[w->n++] = 1;
    w->data[w->n++] = 0x40;
}

/* --- The name --- */

static void name_for(portal_mdns_t *m)
{
    size_t len = strlen(m->base);
    memcpy(m->name, m->base, len);
    if (m->number > 1) {
        m->name[len++] = '-';
        m->name[len++] = (char)('0' + m->number);
    }
    memcpy(m->name + len, ".local", 7);
    m->wire[0] = (uint8_t)len;
    memcpy(m->wire + 1, m->name, len);
    memcpy(m->wire + 1 + len, "\5local", 7);
    m->wire_size = len + 8;
}

static void probe_from_start(portal_mdns_t *m, uint32_t wait)
{
    m->state = PORTAL_MDNS_PROBING;
    m->step = 0;
    m->wait = wait;
}

/* Someone else has the name: the next number, from the first probe. */
static void conflict(portal_mdns_t *m)
{
    if (m->number >= PORTAL_MDNS_LAST) {
        m->state = PORTAL_MDNS_FAILED;
        m->wait = PORTAL_MDNS_NEVER;
        m->name[0] = 0;
        return;
    }
    m->number++;
    name_for(m);
    probe_from_start(m, 0);
}

bool portal_mdns_begin(portal_mdns_t *m, const char *base, uint32_t address)
{
    memset(m, 0, sizeof *m);
    m->state = PORTAL_MDNS_OFF;
    m->wait = PORTAL_MDNS_NEVER;
    size_t len = base ? strlen(base) : 0;
    if (!len || len > PORTAL_MDNS_BASE_MAX || base[0] == '-' || base[len - 1] == '-')
        return false;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = lower((uint8_t)base[i]);
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-')
            return false;
        m->base[i] = (char)c;
    }
    m->address = address;
    m->number = 1;
    name_for(m);
    probe_from_start(m, 0);
    return true;
}

/* --- Packets that arrive --- */

/* Records in the order the tie-break of RFC 6762 section 8.2 uses: class without its top bit,
 * then type, then the data byte by byte, where a longer run that starts the same comes later. */
static int order(uint16_t class_a, uint16_t type_a, const uint8_t *a, size_t size_a,
                 uint16_t class_b, uint16_t type_b, const uint8_t *b, size_t size_b)
{
    class_a &= 0x7fff;
    class_b &= 0x7fff;
    if (class_a != class_b)
        return class_a < class_b ? -1 : 1;
    if (type_a != type_b)
        return type_a < type_b ? -1 : 1;
    size_t n = size_a < size_b ? size_a : size_b;
    int c = memcmp(a, b, n);
    if (c)
        return c < 0 ? -1 : 1;
    return size_a == size_b ? 0 : size_a < size_b ? -1 : 1;
}

/* Another host probes for our name at the same time. Its records for the name and ours are
 * compared in order; whoever's come later keeps probing. Only one record is ours, so it is
 * enough to set it against the first of theirs. */
static bool lose_tie(const portal_mdns_t *m, const uint8_t *data, const message_t *msg)
{
    const record_t *first = NULL;
    int theirs = 0;
    for (int i = 0; i < msg->records; i++) {
        const record_t *r = &msg->record[i];
        if (r->section != AUTHORITIES || !r->ours)
            continue;
        theirs++;
        if (!first || order(r->klass, r->type, data + r->at, r->size, first->klass, first->type,
                            data + first->at, first->size) < 0)
            first = r;
    }
    if (!first)
        return false;
    uint8_t mine[4] = {(uint8_t)(m->address >> 24), (uint8_t)(m->address >> 16),
                       (uint8_t)(m->address >> 8), (uint8_t)m->address};
    int c = order(CLASS_IN, TYPE_A, mine, 4, first->klass, first->type, data + first->at,
                  first->size);
    return c < 0 || (c == 0 && theirs > 1);
}

static bool is_our_address(const portal_mdns_t *m, const uint8_t *data, const record_t *r)
{
    return r->type == TYPE_A && (r->klass & 0x7fff) == CLASS_IN && r->size == 4 &&
           get32(data + r->at) == m->address;
}

static void hear_response(portal_mdns_t *m, const uint8_t *data, const message_t *msg)
{
    for (int i = 0; i < msg->records; i++) {
        const record_t *r = &msg->record[i];
        if (!r->ours)
            continue;
        /* A goodbye says the name is being given up, never that it is taken. While probing,
         * any other record of the name is someone else's; after that only an address record
         * that says another address is. */
        if (!r->ttl)
            continue;
        bool taken = m->state == PORTAL_MDNS_PROBING ||
                     (r->type == TYPE_A && (r->klass & 0x7fff) == CLASS_IN &&
                      !is_our_address(m, data, r));
        if (taken) {
            conflict(m);
            return;
        }
    }
}

static bool answer(portal_mdns_t *m, const uint8_t *data, const message_t *msg, uint32_t address,
                   uint16_t port, portal_mdns_packet_t *out)
{
    bool legacy = port != PORTAL_MDNS_PORT;
    bool known = false;
    for (int i = 0; i < msg->records; i++) {
        const record_t *r = &msg->record[i];
        if (r->section == ANSWERS && r->ours && is_our_address(m, data, r) &&
            r->ttl >= PORTAL_MDNS_TTL / 2)
            known = true;
    }
    bool want_a = false, want_nsec = false, unicast = true;
    int echo[PORTAL_MDNS_QUESTIONS], echoes = 0;
    for (int i = 0; i < msg->questions; i++) {
        const question_t *q = &msg->question[i];
        uint16_t klass = q->klass & 0x7fff;
        if (!q->ours || (klass != CLASS_IN && klass != CLASS_ANY))
            continue;
        echo[echoes++] = i;
        if (!(q->klass & TOP_BIT))
            unicast = false;
        if (q->type == TYPE_A || q->type == TYPE_ANY)
            want_a |= !known;
        else
            want_nsec = true; /* AAAA above all: there is none. */
    }
    if (!want_a && !want_nsec)
        return false;

    uint16_t flush = legacy ? 0 : TOP_BIT;
    uint32_t ttl = legacy ? PORTAL_MDNS_LEGACY_TTL : PORTAL_MDNS_TTL;
    uint16_t answers = (uint16_t)(want_a + want_nsec);
    uint16_t additionals = want_a && !want_nsec;
    writer_t w = start(out, legacy ? msg->id : 0, RESPONSE | AUTHORITATIVE,
                       legacy ? (uint16_t)echoes : 0, answers, 0, additionals);
    if (legacy)
        for (int i = 0; i < echoes; i++) {
            put_name(&w, m);
            put16(&w, msg->question[echo[i]].type);
            put16(&w, CLASS_IN);
        }
    if (want_a)
        put_a(&w, m, CLASS_IN | flush, ttl);
    put_nsec(&w, m, CLASS_IN | flush, ttl);
    out->size = w.n;
    if (legacy || unicast) {
        out->unicast = true;
        out->address = address;
        out->port = port;
    }
    return true;
}

bool portal_mdns_receive(portal_mdns_t *m, const uint8_t *data, size_t size, uint32_t address,
                         uint16_t port, portal_mdns_packet_t *out)
{
    if (m->state == PORTAL_MDNS_OFF || m->state == PORTAL_MDNS_FAILED)
        return false;
    /* Our own packets, when the network hands them back. */
    if (address == m->address)
        return false;
    message_t msg;
    if (!parse(m, data, size, &msg))
        return false;
    /* Other kinds of message, and answers that carry an error, are not for us to read. */
    if ((msg.flags >> 11 & 15) || (msg.flags & 15))
        return false;
    if (msg.flags & RESPONSE) {
        if (port == PORTAL_MDNS_PORT)
            hear_response(m, data, &msg);
        return false;
    }
    if (m->state == PORTAL_MDNS_PROBING) {
        /* The loser waits a second and probes again; by then the winner holds the name and
         * answers, which is a conflict like any other. */
        if (port == PORTAL_MDNS_PORT && lose_tie(m, data, &msg))
            probe_from_start(m, PORTAL_MDNS_DEFER_MS);
        return false;
    }
    return answer(m, data, &msg, address, port, out);
}

/* --- Time --- */

static void probe(portal_mdns_t *m, portal_mdns_packet_t *out)
{
    writer_t w = start(out, 0, 0, 1, 0, 1, 0);
    put_name(&w, m);
    put16(&w, TYPE_ANY);
    /* The first probe asks for a unicast reply, as section 8.1 suggests. */
    put16(&w, m->step == 0 ? CLASS_IN | TOP_BIT : CLASS_IN);
    put_a(&w, m, CLASS_IN, PORTAL_MDNS_TTL);
    out->size = w.n;
}

static void announce(portal_mdns_t *m, portal_mdns_packet_t *out)
{
    writer_t w = start(out, 0, RESPONSE | AUTHORITATIVE, 0, 1, 0, 1);
    put_a(&w, m, CLASS_IN | TOP_BIT, PORTAL_MDNS_TTL);
    put_nsec(&w, m, CLASS_IN | TOP_BIT, PORTAL_MDNS_TTL);
    out->size = w.n;
}

bool portal_mdns_time(portal_mdns_t *m, uint32_t ms, portal_mdns_packet_t *out)
{
    if (m->state != PORTAL_MDNS_PROBING && m->state != PORTAL_MDNS_ANNOUNCING)
        return false;
    /* Time past what is due is not carried over: late packets keep their spacing. */
    if (ms < m->wait) {
        m->wait -= ms;
        return false;
    }
    if (m->state == PORTAL_MDNS_PROBING) {
        if (m->step < PORTAL_MDNS_PROBES) {
            probe(m, out);
            m->step++;
            m->wait = PORTAL_MDNS_PROBE_MS;
            return true;
        }
        m->state = PORTAL_MDNS_ANNOUNCING;
        m->step = 0;
    }
    announce(m, out);
    if (++m->step < PORTAL_MDNS_ANNOUNCES) {
        m->wait = PORTAL_MDNS_ANNOUNCE_MS;
    } else {
        m->state = PORTAL_MDNS_READY;
        m->wait = PORTAL_MDNS_NEVER;
    }
    return true;
}

uint32_t portal_mdns_wait(const portal_mdns_t *m)
{
    return m->state == PORTAL_MDNS_PROBING || m->state == PORTAL_MDNS_ANNOUNCING
               ? m->wait
               : PORTAL_MDNS_NEVER;
}

void portal_mdns_moved(portal_mdns_t *m, uint32_t address)
{
    if (address == m->address)
        return;
    m->address = address;
    if (m->state == PORTAL_MDNS_ANNOUNCING || m->state == PORTAL_MDNS_READY) {
        m->state = PORTAL_MDNS_ANNOUNCING;
        m->step = 0;
        m->wait = 0;
    }
}

bool portal_mdns_goodbye(portal_mdns_t *m, portal_mdns_packet_t *out)
{
    bool held = m->state == PORTAL_MDNS_ANNOUNCING || m->state == PORTAL_MDNS_READY;
    if (held) {
        writer_t w = start(out, 0, RESPONSE | AUTHORITATIVE, 0, 1, 0, 0);
        put_a(&w, m, CLASS_IN, 0);
        out->size = w.n;
    }
    m->state = PORTAL_MDNS_OFF;
    m->wait = PORTAL_MDNS_NEVER;
    return held;
}

const char *portal_mdns_held(const portal_mdns_t *m)
{
    return m->state == PORTAL_MDNS_ANNOUNCING || m->state == PORTAL_MDNS_READY ? m->name : NULL;
}
