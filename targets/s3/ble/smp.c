/* The Security Manager as a responder (Core Vol 3 Part H 2 and 3).
 *
 * The Cardputer only displays: it states IO capability DisplayOnly, so a
 * central with a keyboard gets Passkey Entry and types the six digits the
 * Cardputer shows. Any pairing that would end in Just Works is refused,
 * because only an authenticated bond may type. LE Secure Connections is
 * preferred; LE legacy pairing is accepted for older hosts.
 *
 * Legacy Passkey Entry is weak: the TK is the 20-bit passkey, so anyone
 * who records the pairing can try all million values offline against
 * the confirm values and recover the STK and the distributed LTK. Secure
 * Connections does not have that weakness. */
#include "private.h"
#include "crypto.h"
#include "p256.h"
#include <string.h>

enum {
    PAIRING_REQ = 0x01, PAIRING_RSP, CONFIRM, RANDOM, PAIRING_FAILED, ENCRYPTION_INFO,
    CENTRAL_ID, IDENTITY_INFO, IDENTITY_ADDRESS, SIGNING_INFO, SECURITY_REQ, PUBLIC_KEY,
    DHKEY_CHECK, KEYPRESS,
};

enum {
    PASSKEY_FAILED = 0x01, AUTH_REQUIREMENTS = 0x03, CONFIRM_FAILED = 0x04,
    NOT_SUPPORTED = 0x05, KEY_SIZE = 0x06, COMMAND_UNSUPPORTED = 0x07, UNSPECIFIED = 0x08,
    REPEATED = 0x09, INVALID = 0x0A, DHKEY_FAILED = 0x0B,
};

enum { BOND = 0x01, MITM = 0x04, SC = 0x08 };
enum { KEY_ENC = 1, KEY_ID = 2, KEY_SIGN = 4 };
enum { IO_DISPLAY_ONLY = 0, IO_KEYBOARD_ONLY = 2, IO_KEYBOARD_DISPLAY = 4 };

enum {
    S_IDLE, S_PUBLIC_KEY, S_KEY_WORK, S_CONFIRM, S_RANDOM, S_CHECK, S_ENCRYPT, S_KEYS, S_DONE,
};

enum { TIMEOUT = 30000 };

/* The P-256 work of Secure Connections, one stage per s->work value. */
enum { W_NONE, W_START, W_PUBLIC, W_SHARED };

static void reverse(uint8_t *out, const uint8_t *in, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        out[i] = in[size - 1 - i];
}

static void send(ble_host_t *host, const uint8_t *pdu, uint16_t size)
{
    ble_l2cap_send(host, CID_SMP, pdu, size);
    host->smp.deadline = ble_now(host) + TIMEOUT;
}

static void send_value(ble_host_t *host, uint8_t code, const uint8_t *value, unsigned size)
{
    uint8_t pdu[65];
    pdu[0] = code;
    memcpy(pdu + 1, value, size);
    send(host, pdu, (uint16_t)(1 + size));
}

void ble_smp_reset(ble_host_t *host)
{
    ble_wipe(&host->smp, sizeof host->smp);
}

bool ble_smp_busy(const ble_host_t *host)
{
    return host->smp.state != S_IDLE && host->smp.state != S_DONE;
}

/* For a report. */
static void note(ble_host_t *host, uint8_t reason, bool theirs)
{
    host->refusal = reason;
    host->theirs = theirs;
    ++host->refusals;
}

/* Refuses a request without starting anything. */
static void refuse(ble_host_t *host, uint8_t reason)
{
    uint8_t pdu[2] = {PAIRING_FAILED, reason};
    ble_l2cap_send(host, CID_SMP, pdu, 2);
    note(host, reason, false);
}

/* Fails the procedure: tells the peer unless reason is 0. Failures after
 * the procedure started count towards the repeated attempts wait. */
static void fail(ble_host_t *host, uint8_t reason)
{
    bool started = ble_smp_busy(host);
    if (reason)
        refuse(host, reason);
    ble_smp_reset(host);
    if (started)
        ble_pairing_failed(host);
}

void ble_smp_security_request(ble_host_t *host)
{
    uint8_t pdu[2] = {SECURITY_REQ, BOND | MITM | SC};
    ble_l2cap_send(host, CID_SMP, pdu, 2);
}

/* A passkey from 0 to 999999 without modulo bias. */
static bool passkey(ble_host_t *host, uint32_t *out)
{
    for (unsigned tries = 0; tries < 64; ++tries) {
        uint8_t r[3];
        if (!ble_random(host, r, 3))
            return false;
        uint32_t v = ((uint32_t)r[0] | (uint32_t)r[1] << 8 | (uint32_t)r[2] << 16) & 0xFFFFF;
        if (v < 1000000) {
            *out = v;
            return true;
        }
    }
    return false;
}

static void pairing_request(ble_host_t *host, const uint8_t *p, uint16_t size)
{
    ble_smp_t *s = &host->smp;
    if (size != 7) {
        refuse(host, INVALID);
        return;
    }
    if (ble_smp_busy(host)) {
        fail(host, UNSPECIFIED);
        return;
    }
    uint8_t io = p[1], oob = p[2], auth = p[3], key = p[4];
    if (io > IO_KEYBOARD_DISPLAY || oob > 1 || key < 7 || key > 16) {
        refuse(host, INVALID);
        return;
    }
    if (!host->pairing) {
        /* Outside the pairing window no one pairs, bonded or not. */
        refuse(host, NOT_SUPPORTED);
        return;
    }
    if (host->failures && (int32_t)(ble_now(host) - host->retry_at) < 0) {
        refuse(host, REPEATED);
        return;
    }
    bool secure = (auth & SC) != 0;
    if (key < 16) {
        refuse(host, KEY_SIZE);
        return;
    }
    /* A bond is needed, and only Passkey Entry authenticates with our IO. */
    if (!(auth & BOND) || (io != IO_KEYBOARD_ONLY && io != IO_KEYBOARD_DISPLAY) ||
        (!secure && !(p[6] & KEY_ENC))) {
        refuse(host, AUTH_REQUIREMENTS);
        return;
    }
    ble_smp_reset(host);
    if (!passkey(host, &s->passkey)) {
        refuse(host, UNSPECIFIED);
        return;
    }
    s->secure = secure;
    memcpy(s->preq, p, 7);
    s->initiator_keys = p[5] & (KEY_ID | KEY_SIGN);
    s->responder_keys = p[6] & (uint8_t)(secure ? KEY_ID : KEY_ENC | KEY_ID);
    s->pres[0] = PAIRING_RSP;
    s->pres[1] = IO_DISPLAY_ONLY;
    s->pres[2] = 0;
    s->pres[3] = BOND | MITM | SC;
    s->pres[4] = 16;
    s->pres[5] = s->initiator_keys;
    s->pres[6] = s->responder_keys;
    memcpy(s->a, host->link.peer, 6);
    s->a[6] = host->link.peer_type;
    memcpy(s->b, host->identity.address, 6);
    s->b[6] = host->identity.type;
    s->state = secure ? S_PUBLIC_KEY : S_CONFIRM;
    send(host, s->pres, 7);
    host->code = (int32_t)s->passkey;
    ble_changed(host);
}

static void public_key(ble_host_t *host, const uint8_t *p)
{
    ble_smp_t *s = &host->smp;
    reverse(s->theirs, p + 1, 32);
    reverse(s->theirs + 32, p + 33, 32);
    s->state = S_KEY_WORK;
    s->work = W_START;
}

/* The P-256 part of Secure Connections, run from ble_poll a budget at a
 * time: a scalar multiplication is far longer than any other step of
 * the host, and the system is cooperative. */
static void key_work(ble_host_t *host)
{
    ble_smp_t *s = &host->smp;
    switch (s->work) {
    case W_START: {
        /* An invalid key fails at once, before any long work. */
        if (!ble_p256_valid(s->theirs)) {
            fail(host, DHKEY_FAILED);
            return;
        }
        bool started = false;
        for (unsigned tries = 0; tries < 8 && !started; ++tries) {
            if (!ble_random(host, s->secret, 32)) {
                fail(host, UNSPECIFIED);
                return;
            }
            started = ble_p256_public_start(&s->job, s->secret);
        }
        if (!started) {
            fail(host, UNSPECIFIED);
            return;
        }
        s->work = W_PUBLIC;
        return;
    }
    case W_PUBLIC:
        if (!ble_p256_step(&s->job, BLE_P256_BUDGET))
            return;
        if (!ble_p256_result(&s->job, s->ours)) {
            fail(host, UNSPECIFIED);
            return;
        }
        /* A peer that reflects our own key back learns the passkey bit by
         * bit (the passkey impersonation attack): refuse it. */
        if (ble_equal(s->theirs, s->ours, 32) ||
            !ble_p256_shared_start(&s->job, s->secret, s->theirs)) {
            fail(host, DHKEY_FAILED);
            return;
        }
        s->work = W_SHARED;
        return;
    case W_SHARED:
        if (!ble_p256_step(&s->job, BLE_P256_BUDGET))
            return;
        if (!ble_p256_result(&s->job, s->dhkey)) {
            fail(host, DHKEY_FAILED);
            return;
        }
        break;
    default:
        fail(host, UNSPECIFIED);
        return;
    }
    s->work = W_NONE;
    uint8_t pdu[64];
    reverse(pdu, s->ours, 32);
    reverse(pdu + 32, s->ours + 32, 32);
    send_value(host, PUBLIC_KEY, pdu, 64);
    s->round = 0;
    s->state = S_CONFIRM;
}

/* rai and rbi of Passkey Entry: 0x80 with the passkey bit of the round. */
static uint8_t bit(const ble_smp_t *s)
{
    return (uint8_t)(0x80 | ((s->passkey >> s->round) & 1));
}

static void x_coordinates(const ble_smp_t *s, uint8_t pka[32], uint8_t pkb[32])
{
    reverse(pka, s->theirs, 32);
    reverse(pkb, s->ours, 32);
}

static void tk(const ble_smp_t *s, uint8_t out[16])
{
    memset(out, 0, 16);
    out[0] = (uint8_t)s->passkey;
    out[1] = (uint8_t)(s->passkey >> 8);
    out[2] = (uint8_t)(s->passkey >> 16);
}

static void legacy_confirm(const ble_smp_t *s, const uint8_t r[16], uint8_t out[16])
{
    uint8_t k[16];
    tk(s, k);
    ble_c1(k, r, s->preq, s->pres, s->a[6], s->a, s->b[6], s->b, out);
    ble_wipe(k, sizeof k);
}

static void confirm(ble_host_t *host, const uint8_t *p)
{
    ble_smp_t *s = &host->smp;
    memcpy(s->confirm, p + 1, 16);
    if (!ble_random(host, s->ours_random, 16)) {
        fail(host, UNSPECIFIED);
        return;
    }
    uint8_t value[16];
    if (s->secure) {
        uint8_t pka[32], pkb[32];
        x_coordinates(s, pka, pkb);
        ble_f4(pkb, pka, s->ours_random, bit(s), value);
    } else {
        legacy_confirm(s, s->ours_random, value);
    }
    send_value(host, CONFIRM, value, 16);
    s->state = S_RANDOM;
}

static void random_value(ble_host_t *host, const uint8_t *p)
{
    ble_smp_t *s = &host->smp;
    memcpy(s->theirs_random, p + 1, 16);
    uint8_t expected[16];
    if (s->secure) {
        uint8_t pka[32], pkb[32];
        x_coordinates(s, pka, pkb);
        ble_f4(pka, pkb, s->theirs_random, bit(s), expected);
    } else {
        legacy_confirm(s, s->theirs_random, expected);
    }
    if (!ble_equal(expected, s->confirm, 16)) {
        fail(host, CONFIRM_FAILED);
        return;
    }
    send_value(host, RANDOM, s->ours_random, 16);
    if (!s->secure) {
        uint8_t k[16];
        tk(s, k);
        ble_s1(k, s->ours_random, s->theirs_random, s->key);
        ble_wipe(k, sizeof k);
        s->state = S_ENCRYPT;
        return;
    }
    if (++s->round < 20) {
        s->state = S_CONFIRM;
        return;
    }
    uint8_t w[32];
    reverse(w, s->dhkey, 32);
    ble_f5(w, s->theirs_random, s->ours_random, s->a, s->b, s->mackey, s->key);
    ble_wipe(w, sizeof w);
    s->state = S_CHECK;
}

static void dhkey_check(ble_host_t *host, const uint8_t *p)
{
    ble_smp_t *s = &host->smp;
    uint8_t r[16], io_a[3] = {s->preq[1], s->preq[2], s->preq[3]};
    uint8_t io_b[3] = {s->pres[1], s->pres[2], s->pres[3]}, expected[16], ours[16];
    tk(s, r);
    ble_f6(s->mackey, s->theirs_random, s->ours_random, r, io_a, s->a, s->b, expected);
    if (!ble_equal(expected, p + 1, 16)) {
        fail(host, DHKEY_FAILED);
        return;
    }
    ble_f6(s->mackey, s->ours_random, s->theirs_random, r, io_b, s->b, s->a, ours);
    send_value(host, DHKEY_CHECK, ours, 16);
    s->state = S_ENCRYPT;
}

const uint8_t *ble_smp_ltk(ble_host_t *host, const uint8_t rand[8], uint16_t ediv, bool *pairing)
{
    static const uint8_t zero[8];
    *pairing = false;
    if (host->smp.state != S_ENCRYPT || ediv || memcmp(rand, zero, 8))
        return NULL;
    *pairing = true;
    return host->smp.key;
}

static void finish(ble_host_t *host)
{
    ble_smp_t *s = &host->smp;
    ble_bond_t *b = &s->bond;
    if (!(b->flags & BLE_BOND_IRK) || !(s->initiator_keys & KEY_ID)) {
        b->peer.type = host->link.peer_type;
        memcpy(b->peer.address, host->link.peer, 6);
    }
    b->flags |= BLE_BOND_AUTHENTICATED | (s->secure ? BLE_BOND_SECURE : 0);
    b->key_size = 16;
    if (s->secure) {
        memcpy(b->ltk, s->key, 16);
        b->ediv = 0;
        memset(b->rand, 0, 8);
    }
    s->state = S_DONE;
    ble_pairing_done(host);
}

void ble_smp_encrypted(ble_host_t *host, bool ok)
{
    ble_smp_t *s = &host->smp;
    if (s->state != S_ENCRYPT)
        return;
    if (!ok) {
        fail(host, 0);
        return;
    }
    /* Part H 3.6.1: the responder distributes its keys first. */
    if (s->responder_keys & KEY_ENC) {
        uint8_t central[10];
        if (!ble_random(host, s->bond.ltk, 16) || !ble_random(host, central, 10)) {
            fail(host, UNSPECIFIED);
            return;
        }
        s->bond.ediv = (uint16_t)(central[0] | central[1] << 8);
        memcpy(s->bond.rand, central + 2, 8);
        send_value(host, ENCRYPTION_INFO, s->bond.ltk, 16);
        send_value(host, CENTRAL_ID, central, 10);
    }
    if (s->responder_keys & KEY_ID) {
        uint8_t address[7] = {host->identity.type};
        memcpy(address + 1, host->identity.address, 6);
        send_value(host, IDENTITY_INFO, host->irk, 16);
        send_value(host, IDENTITY_ADDRESS, address, 7);
    }
    s->expected = s->initiator_keys;
    s->state = S_KEYS;
    if (!s->expected)
        finish(host);
}

static void key(ble_host_t *host, const uint8_t *p)
{
    ble_smp_t *s = &host->smp;
    ble_bond_t *b = &s->bond;
    switch (p[0]) {
    case IDENTITY_INFO:
        if (!(s->expected & KEY_ID) || b->flags & BLE_BOND_IRK) {
            fail(host, UNSPECIFIED);
            return;
        }
        memcpy(b->irk, p + 1, 16);
        b->flags |= BLE_BOND_IRK;
        break;
    case IDENTITY_ADDRESS:
        /* The identity is public or static random (Vol 6 Part B 1.3). */
        if (!(b->flags & BLE_BOND_IRK) || !(s->expected & KEY_ID) || p[1] > 1 ||
            (p[1] == 1 && (p[7] & 0xC0) != 0xC0)) {
            fail(host, p[1] > 1 || (p[1] == 1 && (p[7] & 0xC0) != 0xC0) ? INVALID : UNSPECIFIED);
            return;
        }
        b->peer.type = p[1];
        memcpy(b->peer.address, p + 2, 6);
        s->expected &= (uint8_t)~KEY_ID;
        break;
    case SIGNING_INFO:
        if (!(s->expected & KEY_SIGN) || s->expected & KEY_ID) {
            fail(host, UNSPECIFIED);
            return;
        }
        memcpy(b->csrk, p + 1, 16);
        b->flags |= BLE_BOND_CSRK;
        s->expected &= (uint8_t)~KEY_SIGN;
        break;
    default:
        fail(host, UNSPECIFIED);
        return;
    }
    host->smp.deadline = ble_now(host) + TIMEOUT;
    if (!s->expected)
        finish(host);
}

void ble_smp_receive(ble_host_t *host, const uint8_t *p, uint16_t size)
{
    static const uint8_t LENGTH[] = {
        [PAIRING_REQ] = 7, [PAIRING_RSP] = 7, [CONFIRM] = 17, [RANDOM] = 17,
        [PAIRING_FAILED] = 2, [ENCRYPTION_INFO] = 17, [CENTRAL_ID] = 11, [IDENTITY_INFO] = 17,
        [IDENTITY_ADDRESS] = 8, [SIGNING_INFO] = 17, [SECURITY_REQ] = 2, [PUBLIC_KEY] = 65,
        [DHKEY_CHECK] = 17, [KEYPRESS] = 2,
    };
    ble_smp_t *s = &host->smp;
    if (!size || host->link.closing)
        return;
    uint8_t code = p[0];
    if (code == 0 || code > KEYPRESS) {
        refuse(host, COMMAND_UNSUPPORTED);
        return;
    }
    if (code == PAIRING_REQ) {
        pairing_request(host, p, size);
        return;
    }
    if (size != LENGTH[code]) {
        if (ble_smp_busy(host))
            fail(host, INVALID);
        return;
    }
    if (code == PAIRING_FAILED) {
        note(host, p[1], true);
        if (ble_smp_busy(host))
            fail(host, 0);
        return;
    }
    if (code == KEYPRESS || code == SECURITY_REQ)
        return; /* We asked for no keypresses; a central sends no security request. */
    if (ble_smp_busy(host))
        s->deadline = ble_now(host) + TIMEOUT;
    switch (s->state) {
    case S_PUBLIC_KEY:
        if (code == PUBLIC_KEY) {
            public_key(host, p);
            return;
        }
        break;
    case S_CONFIRM:
        if (code == CONFIRM) {
            confirm(host, p);
            return;
        }
        break;
    case S_RANDOM:
        if (code == RANDOM) {
            random_value(host, p);
            return;
        }
        break;
    case S_CHECK:
        if (code == DHKEY_CHECK) {
            dhkey_check(host, p);
            return;
        }
        break;
    case S_KEYS:
        key(host, p);
        return;
    case S_IDLE:
    case S_DONE:
        /* Nothing is running: a stray command is refused, not counted. */
        refuse(host, UNSPECIFIED);
        return;
    default:
        break;
    }
    fail(host, UNSPECIFIED);
}

uint32_t ble_smp_poll(ble_host_t *host)
{
    ble_smp_t *s = &host->smp;
    if (!ble_smp_busy(host))
        return UINT32_MAX;
    int32_t left = (int32_t)(s->deadline - ble_now(host));
    if (left <= 0) {
        /* Part H 3.4: after a timeout no SMP command is sent on this
         * link. The reset also clears any P-256 work. */
        note(host, 0, false);
        ble_smp_reset(host);
        ble_pairing_failed(host);
        ble_disconnect(host, 0x13);
        return UINT32_MAX;
    }
    /* A link that is closing needs no key: the work waits for the
     * disconnection, which clears it. */
    if (s->work && !host->link.closing) {
        key_work(host);
        return 0;
    }
    return (uint32_t)left;
}
