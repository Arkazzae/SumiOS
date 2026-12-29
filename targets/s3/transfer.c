/* See transfer.md. The USB host cannot enable this listener. Every
 * transfer needs an independent physical confirmation on the device. */
#include "transfer.h"
#include "boot/loader/sha256.h"
#include "card/blocks.h"
#include "card/files.h"
#include "card/fat.h"
#include "portal/private.h"
#include <string.h>

enum {
    DATA = 4, PULL, FINISH, ERROR_REPLY = 255,
    HEAD = 11, CRC = 4, PAYLOAD = 1024, OFFER = 16 + 32,
    BAD_FRAME = 1, CANCELLED, TIMED_OUT, INVALID_PATH, CARD_IO, EXISTS, WRONG_HASH, PACKAGE,
    OUTSIDE_OFF, RESERVED_ID, NO_ROOM, NOT_FOR_THIS, NOT_LISTED,
};
static const uint8_t magic[] = {'S','F','T','1'};
static struct {
    s3_transfer_view_t view;
    uint8_t bytes[HEAD + PAYLOAD + CRC], expected[32];
    unsigned used, need, sent, sending;
    uint32_t since, offset, queued;
    bool approved, started;
    os_file_t *file;
    uint8_t *app;
    s3_sha256_t hash;
} t;

const s3_transfer_view_t *s3_transfer(void) { return &t.view; }

static void put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = value >> (8 * i);
}

static uint32_t check(const uint8_t *data, unsigned size)
{
    uint32_t sum = UINT32_MAX;
    for (unsigned i = 0; i < size; ++i) {
        sum ^= data[i];
        for (unsigned j = 0; j < 8; ++j)
            sum = (sum >> 1) ^ ((sum & 1) ? 0xedb88320u : 0);
    }
    return ~sum;
}

static void reply(unsigned op, uint32_t position, unsigned size)
{
    memcpy(t.bytes, magic, 4);
    t.bytes[4] = op | 128;
    put32(t.bytes + 5, position);
    t.bytes[9] = size;
    t.bytes[10] = size >> 8;
    put32(t.bytes + HEAD + size, check(t.bytes, HEAD + size));
    t.used = t.sent = 0;
    t.need = HEAD;
    t.sending = HEAD + size + CRC;
    t.started = false;
}

static void release(void)
{
    if (t.file)
        os_close(t.file); /* A private, unfinished writer discards its chain. */
    t.file = NULL;
    t.app = NULL;
    s3_files_release();
}

void s3_transfer_close(void)
{
    if (t.view.state != LINK_CLOSED)
        release();
    memset(&t, 0, sizeof t);
}

void s3_transfer_open(uint32_t now)
{
    s3_transfer_close();
    if (blocks_lent())
        return;
    t.since = now;
    t.view.state = LINK_LISTEN;
    t.need = HEAD;
}

static void fail(unsigned error)
{
    release();
    t.view.state = LINK_ERROR;
    t.view.error = error;
    /* Never append an error frame to a partial reply. */
    if (!t.sent)
        reply(ERROR_REPLY, error, 0);
    else
        t.sending = 0;
}

static void refuse(s3_apps_open_t why)
{
    fail(why == S3_APPS_OFF ? OUTSIDE_OFF : why == S3_APPS_RESERVED ? RESERVED_ID :
         why == S3_APPS_FULL ? NO_ROOM : why == S3_APPS_UNLISTED ? NOT_LISTED :
         why == S3_APPS_TOO_NEW || why == S3_APPS_TOO_OLD ? NOT_FOR_THIS : PACKAGE);
}

void s3_transfer_cancel(void)
{
    if (t.view.state == LINK_CONFIRM || t.view.state == LINK_BUSY)
        fail(CANCELLED);
}

bool s3_transfer_allow(uint32_t now)
{
    if (t.view.state != LINK_CONFIRM || now - t.since < 400 || now - t.since >= 60000)
        return false;
    t.approved = true;
    return true;
}

static void offer(unsigned op, uint32_t size, unsigned n, uint32_t now,
                  const s3_transfer_link_t *link)
{
    const uint8_t *payload = t.bytes + HEAD;
    if (op < LINK_PUT || op > LINK_APP || n <= OFFER || n - OFFER > PORTAL_PATH_MAX ||
        memchr(payload + OFFER, 0, n - OFFER)) {
        fail(BAD_FRAME);
        return;
    }
    memcpy(t.view.name, payload + OFFER, n - OFFER);
    t.view.name[n - OFFER] = 0;
    memcpy(t.expected, payload + 16, 32);
    if (op == LINK_APP) {
        s3_apps_open_t why = size ? link->says(t.view.name, size, t.expected) : S3_APPS_GONE;
        if (why != S3_APPS_READY && why != S3_APPS_ASKS) {
            refuse(why);
            return;
        }
        t.view.outside = why == S3_APPS_ASKS;
    } else {
        static const uint8_t zero[32] = {0};
        if (!portal_path_ok(t.view.name, n - OFFER) || portal_path_owned(t.view.name, n - OFFER) ||
            chat_path(t.view.name) || (op == LINK_GET && (size || memcmp(t.expected, zero, 32)))) {
            fail(INVALID_PATH);
            return;
        }
    }

    /* Bind the six digits to the exact operation, nonce, path and hash.
     * Both ends compute them. No request on the wire can accept them. */
    uint8_t digest[32];
    s3_sha256_begin(&t.hash);
    s3_sha256_add(&t.hash, t.bytes, HEAD + n);
    s3_sha256_end(&t.hash, digest);
    uint32_t code = fat_le32(digest) % 1000000;
    for (int i = 5; i >= 0; --i) {
        t.view.code[i] = '0' + code % 10;
        code /= 10;
    }
    t.view.size = size;
    t.view.op = op;
    t.since = now;
    t.view.state = LINK_CONFIRM;
}

static void begin(uint32_t now, const s3_transfer_link_t *link)
{
    os_entry_t e;
    if (t.view.op == LINK_APP) {
        t.app = link->buffer(t.view.size);
        if (!t.app) {
            fail(PACKAGE);
            return;
        }
    } else if (t.view.op == LINK_GET) {
        if (!os_look(t.view.name, &e) || e.folder || !(t.file = os_open(t.view.name, OS_READ))) {
            fail(CARD_IO);
            return;
        }
        t.view.size = e.size;
    } else {
        if (os_look(t.view.name, &e)) {
            fail(EXISTS);
            return;
        }
        if (os_error() != OS_NOT_FOUND || !(t.file = s3_temp_open())) {
            fail(CARD_IO);
            return;
        }
    }
    s3_sha256_begin(&t.hash);
    t.view.state = LINK_BUSY;
    t.since = now;
    reply(t.view.op, t.view.size, 0);
}

static void finish(const s3_transfer_link_t *link)
{
    uint8_t *digest = t.bytes + HEAD;
    s3_sha256_end(&t.hash, digest);
    if (t.view.op != LINK_GET && memcmp(digest, t.expected, 32)) {
        fail(WRONG_HASH);
        return;
    }
    if (t.app) {
        /* Only now, with all of its bytes here, is Enter also the permit. */
        s3_apps_open_t why = link->install(t.view.name, t.app, t.view.size, t.view.outside ? t.expected : NULL);
        if (why != S3_APPS_READY) {
            refuse(why);
            return;
        }
    } else {
        bool ok = t.view.op == LINK_GET ? os_close(t.file) : s3_temp_finish(t.file, t.view.name);
        t.file = NULL;
        if (!ok) {
            fail(CARD_IO);
            return;
        }
    }
    release();
    reply(FINISH, t.offset, 32);
    t.view.percent = 100;
    t.view.state = LINK_DONE;
}

static void frame(uint32_t now, const s3_transfer_link_t *link)
{
    unsigned n = fat_le16(t.bytes + 9), op = t.bytes[4];
    uint32_t offset = fat_le32(t.bytes + 5);
    if (check(t.bytes, HEAD + n) != fat_le32(t.bytes + HEAD + n)) {
        fail(BAD_FRAME);
        return;
    }
    if (t.view.state == LINK_LISTEN) {
        offer(op, offset, n, now, link);
        return;
    }
    if (offset != t.offset) {
        fail(BAD_FRAME);
        return;
    }
    uint8_t *payload = t.bytes + HEAD;
    uint32_t left = t.view.size - t.offset;
    if (op == FINISH && !n && !left) {
        finish(link);
        return;
    }
    bool read = t.view.op == LINK_GET;
    if (read && op == PULL && !n && left) {
        n = left < PAYLOAD ? left : PAYLOAD;
        if (os_read(t.file, payload, n) != n) {
            fail(CARD_IO);
            return;
        }
    } else if (!read && op == DATA && n && n <= left) {
        if (t.app)
            memcpy(t.app + offset, payload, n);
        else if (!os_write(t.file, payload, n)) {
            fail(CARD_IO);
            return;
        }
    } else {
        fail(BAD_FRAME);
        return;
    }
    s3_sha256_add(&t.hash, payload, n);
    t.offset += n;
    t.view.percent = (uint64_t)t.offset * 100 / t.view.size;
    t.since = now;
    reply(op, t.offset, read ? n : 0);
}

int s3_transfer_step(uint32_t now, const s3_transfer_link_t *link)
{
    if (t.view.state == LINK_CLOSED)
        return -1;
    if (t.sending) {
        if (!t.started) {
            t.queued = now;
            t.started = true;
        }
        if (now - t.queued >= 10000) {
            if (t.view.state == LINK_BUSY)
                fail(TIMED_OUT);
            t.sending = 0;
            return -1;
        }
        unsigned wrote = link->send(t.bytes + t.sent, t.sending - t.sent);
        t.sent += wrote;
        if (t.sent == t.sending)
            t.sending = t.sent = 0;
        return wrote ? 0 : 1;
    }
    if (t.view.state == LINK_ERROR || t.view.state == LINK_DONE)
        return -1;
    if (now - t.since >= (t.view.state == LINK_BUSY ? 10000u : 60000u)) {
        fail(TIMED_OUT);
        t.since = now;
        return 0;
    }
    if (t.view.state == LINK_CONFIRM) {
        if (t.approved)
            begin(now, link);
        return t.approved ? 0 : 4;
    }
    unsigned n = link->receive(t.bytes + t.used, t.need - t.used);
    t.used += n;
    if (t.used == t.need) {
        if (t.need == HEAD) {
            unsigned size = fat_le16(t.bytes + 9);
            if (memcmp(t.bytes, magic, 4) || size > PAYLOAD)
                fail(BAD_FRAME);
            else
                t.need += size + CRC;
        } else {
            frame(now, link);
        }
    }
    return n ? 0 : 1;
}
