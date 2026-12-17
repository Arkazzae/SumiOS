#include "machine.h"

#include <stddef.h>
#include <string.h>

/* Work that keeps the radio on until it is done. */
enum { JOB_SEARCH = 1, JOB_JOIN = 2, JOB_SYNC = 4 };

static bool same_name(const radio_name_t *a, const radio_name_t *b)
{
    return a->length == b->length && !memcmp(a->bytes, b->bytes, a->length);
}

static bool connecting(const wifi_machine_t *m)
{
    return m->phase == PHASE_FAST || m->phase == PHASE_JOIN || m->phase == PHASE_ADDRESS;
}

static bool wants_connection(const wifi_machine_t *m)
{
    return (m->holders && !m->failed) || m->jobs & (JOB_JOIN | JOB_SYNC);
}

static bool has_work(const wifi_machine_t *m)
{
    return wants_connection(m) || m->jobs & JOB_SEARCH;
}

static bool wants_radio(const wifi_machine_t *m, int64_t now)
{
    return has_work(m) || m->searching || m->syncing || now < m->linger_end;
}

static uint8_t state(const wifi_machine_t *m)
{
    static const uint8_t states[] = {
        [PHASE_OFF] = RADIO_OFF,         [PHASE_IDLE] = RADIO_OFF,
        [PHASE_FAST] = RADIO_CONNECTING, [PHASE_SEARCH] = RADIO_SEARCHING,
        [PHASE_JOIN] = RADIO_CONNECTING, [PHASE_ADDRESS] = RADIO_CONNECTING,
        [PHASE_ONLINE] = RADIO_ONLINE,
    };
    if (m->failed)
        return RADIO_FAILED;
    return m->starting ? RADIO_SEARCHING : states[m->phase];
}

static void linger(wifi_machine_t *m, int64_t now)
{
    m->linger_end = now + WIFI_LINGER_US;
}

/* Gives up until somebody asks again. A search for the screens goes on while the radio is on. */
static unsigned fail(wifi_machine_t *m, radio_reason_t reason)
{
    unsigned bits = connecting(m) || m->phase == PHASE_ONLINE ? WIFI_DO_DISCONNECT : 0;
    m->failed = true;
    m->reason = (uint8_t)reason;
    m->linger_end = 0;
    m->jobs &= m->phase == PHASE_OFF ? 0 : JOB_SEARCH;
    memset(&m->joining, 0, sizeof m->joining);
    memset(&m->target, 0, sizeof m->target);
    m->syncing = false;
    if (m->phase != PHASE_OFF && m->phase != PHASE_SEARCH)
        m->phase = PHASE_IDLE;
    return bits;
}

static unsigned connect(wifi_machine_t *m, const wifi_network_t *n, wifi_phase_t phase, int64_t now)
{
    m->target = *n;
    m->phase = (uint8_t)phase;
    m->deadline = now + WIFI_STEP_US;
    return WIFI_DO_CONNECT;
}

static unsigned search(wifi_machine_t *m, int64_t now)
{
    m->searching = m->fresh_search = true;
    m->deadline = now + WIFI_STEP_US;
    return WIFI_DO_SEARCH;
}

/* Moves `n` to the front of the known networks, dropping the oldest if there is no room. */
static bool remember(wifi_known_t *k, const wifi_network_t *n)
{
    int i = 0;
    while (i < k->count && !same_name(&k->list[i].name, &n->name))
        i++;
    if (i == 0 && k->count && !memcmp(&k->list[0], n, sizeof *n))
        return false;
    /* A full list loses the network that was connected longest ago. */
    if (i == k->count && k->count < WIFI_KNOWN_MAX)
        k->count++;
    if (i == WIFI_KNOWN_MAX)
        i--;
    memmove(&k->list[1], &k->list[0], (size_t)i * sizeof *n);
    k->list[0] = *n;
    return true;
}

/* Decides the next thing to do when nothing is under way that it has to wait for. */
static unsigned advance(wifi_machine_t *m, int64_t now)
{
    if (!m->allowed) {
        unsigned bits = m->phase != PHASE_OFF ? WIFI_DO_STOP : 0;
        m->phase = PHASE_OFF;
        m->searching = m->syncing = false;
        if (m->holders || m->jobs)
            fail(m, RADIO_NOT_ALLOWED);
        return bits;
    }
    if (m->automatic && m->awake && m->known.count && now >= m->sync_due &&
        now >= m->tried + WIFI_RETRY_US && !(m->jobs & JOB_SYNC) && m->phase != PHASE_ONLINE) {
        m->jobs |= JOB_SYNC;
        m->tried = now;
    }
    bool connect_known = wants_connection(m) && !(m->jobs & JOB_JOIN);
    switch (m->phase) {
    case PHASE_OFF:
        if (connect_known && !m->known.count && !(m->jobs & JOB_SEARCH))
            return fail(m, RADIO_NO_NETWORK);
        if (!has_work(m))
            return 0;
        m->phase = PHASE_IDLE;
        m->fast_tried = false;
        m->starting = true;
        return WIFI_DO_START;
    case PHASE_IDLE:
        if (m->starting)
            return 0;
        if (m->jobs & JOB_JOIN)
            return connect(m, &m->joining, PHASE_JOIN, now);
        if (connect_known && !m->known.count) {
            fail(m, RADIO_NO_NETWORK);
            connect_known = false;
        }
        if (connect_known && !m->fast_tried && m->known.list[0].channel) {
            m->fast_tried = true;
            return connect(m, &m->known.list[0], PHASE_FAST, now);
        }
        if (connect_known || m->jobs & JOB_SEARCH) {
            m->phase = PHASE_SEARCH;
            return search(m, now);
        }
        if (wants_radio(m, now))
            return 0;
        m->phase = PHASE_OFF;
        return WIFI_DO_STOP;
    case PHASE_ONLINE: {
        if (m->jobs & JOB_JOIN) {
            m->phase = PHASE_IDLE;
            m->searching = m->syncing = false;
            return WIFI_DO_DISCONNECT | advance(m, now);
        }
        unsigned bits = 0;
        if (m->jobs & JOB_SEARCH && !m->searching)
            bits |= search(m, now);
        bool due = m->automatic && now >= m->sync_due && !m->synced_here;
        if ((m->jobs & JOB_SYNC || due) && !m->syncing) {
            m->syncing = m->synced_here = true;
            m->sync_deadline = now + WIFI_STEP_US;
            bits |= WIFI_DO_SYNC;
        }
        if (!bits && !wants_radio(m, now)) {
            m->phase = PHASE_OFF;
            bits = WIFI_DO_STOP;
        }
        return bits;
    }
    default:
        return 0;
    }
}

static unsigned searched(wifi_machine_t *m, int64_t now)
{
    if (m->fresh_search)
        wifi_machine_seen(m, &(wifi_seen_t){0});
    m->searching = false;
    m->jobs &= ~JOB_SEARCH;
    linger(m, now);
    if (m->phase != PHASE_SEARCH)
        return 0;
    m->phase = PHASE_IDLE;
    if (!wants_connection(m) || m->jobs & JOB_JOIN)
        return 0;
    if (m->best < 0)
        return fail(m, RADIO_NO_NETWORK);
    wifi_network_t n = m->known.list[m->best];
    n.channel = m->best_channel;
    memcpy(n.bssid, m->best_bssid, sizeof n.bssid);
    return connect(m, &n, PHASE_JOIN, now);
}

static unsigned dropped(wifi_machine_t *m, wifi_drop_t why, int64_t now)
{
    switch (m->phase) {
    case PHASE_FAST:
        m->phase = PHASE_IDLE;
        return 0;
    case PHASE_JOIN:
        fail(m, why == WIFI_DROP_PASSWORD ? RADIO_WRONG_PASSWORD : RADIO_NO_NETWORK);
        return 0;
    case PHASE_ADDRESS:
        fail(m, RADIO_NO_ADDRESS);
        return 0;
    case PHASE_ONLINE:
        /* Lost: try again, as from the start, if somebody still wants it. */
        m->phase = PHASE_IDLE;
        m->fast_tried = m->searching = m->syncing = false;
        linger(m, now);
        return 0;
    default:
        return 0;
    }
}

static unsigned addressed(wifi_machine_t *m, int64_t now)
{
    if (m->phase != PHASE_ADDRESS)
        return 0;
    m->phase = PHASE_ONLINE;
    m->changed = true;
    m->synced_here = false;
    if (m->jobs & JOB_JOIN && same_name(&m->joining.name, &m->target.name)) {
        m->jobs &= ~JOB_JOIN;
        memset(&m->joining, 0, sizeof m->joining);
        linger(m, now);
    }
    return remember(&m->known, &m->target) ? WIFI_DO_STORE : 0;
}

static int known_as(const wifi_machine_t *m, const radio_name_t *name)
{
    for (int i = 0; i < m->known.count; i++)
        if (same_name(&m->known.list[i].name, name))
            return i;
    return -1;
}

static unsigned forget(wifi_machine_t *m, int i)
{
    if (i < 0)
        return 0;
    unsigned bits = WIFI_DO_STORE;
    wifi_network_t *n = &m->known.list[i];
    m->changed = true;
    if ((connecting(m) || m->phase == PHASE_ONLINE) && same_name(&n->name, &m->target.name)) {
        bits |= WIFI_DO_DISCONNECT;
        m->phase = PHASE_IDLE;
        m->searching = m->syncing = false;
    }
    if (m->jobs & JOB_JOIN && same_name(&n->name, &m->joining.name))
        m->jobs &= ~JOB_JOIN;
    m->known.count--;
    memmove(n, n + 1, (size_t)(m->known.count - i) * sizeof *n);
    memset(&m->known.list[m->known.count], 0, sizeof *n);
    m->best = -1;
    return bits;
}

/* The owner changed their mind: nothing of the join is kept, and nothing has failed. */
static unsigned stop_joining(wifi_machine_t *m)
{
    if (!(m->jobs & JOB_JOIN))
        return 0;
    unsigned bits = 0;
    m->jobs &= ~JOB_JOIN;
    if ((m->phase == PHASE_JOIN || m->phase == PHASE_ADDRESS) &&
        same_name(&m->target.name, &m->joining.name)) {
        bits = WIFI_DO_DISCONNECT;
        m->phase = PHASE_IDLE;
        memset(&m->target, 0, sizeof m->target);
    }
    memset(&m->joining, 0, sizeof m->joining);
    return bits;
}

static void join(wifi_machine_t *m, const wifi_network_t *n)
{
    m->joining = *n;
    m->joining.channel = 0;
    m->jobs |= JOB_JOIN;
    m->failed = false;
}

static void begin_join(wifi_machine_t *m)
{
    m->joins++;
    m->changed = true;
}

static unsigned react(wifi_machine_t *m, const radio_event_t *e, int64_t now)
{
    switch (e->type) {
    case WIFI_HOLD:
        m->holders++;
        m->failed = false;
        return 0;
    case WIFI_RELEASE:
        if (m->holders && !--m->holders)
            linger(m, now);
        return 0;
    case WIFI_ALLOW:
        m->allowed = e->value;
        m->failed = false;
        if (!m->allowed)
            m->jobs = 0;
        return 0;
    case WIFI_AWAKE:
        m->awake = e->value;
        return 0;
    case WIFI_SEARCH:
        m->jobs |= JOB_SEARCH;
        return 0;
    case WIFI_JOIN:
        begin_join(m);
        join(m, &e->network);
        return 0;
    case WIFI_CONNECT: {
        begin_join(m);
        int i = known_as(m, &e->network.name);
        if (i >= 0)
            join(m, &m->known.list[i]);
        return 0;
    }
    case WIFI_FORGET:
        return forget(m, known_as(m, &e->network.name));
    case WIFI_STOP_JOINING:
        return stop_joining(m);
    case WIFI_SYNC:
        m->jobs |= JOB_SYNC;
        m->failed = false;
        return 0;
    case WIFI_CLOCK:
        if (e->value && !m->automatic) {
            m->sync_due = now;
            m->tried = now - WIFI_RETRY_US;
            m->synced_here = false;
        }
        m->automatic = e->value;
        return 0;
    case WIFI_TICK:
        if (m->syncing && now >= m->sync_deadline)
            react(m, &(radio_event_t){.type = WIFI_UNSYNCED}, now);
        if (now < m->deadline)
            return 0;
        if (m->searching)
            return searched(m, now);
        if (m->phase == PHASE_FAST || m->phase == PHASE_JOIN)
            return WIFI_DO_DISCONNECT | dropped(m, WIFI_DROP_ABSENT, now);
        if (m->phase == PHASE_ADDRESS)
            return WIFI_DO_DISCONNECT | dropped(m, WIFI_DROP_OTHER, now);
        return 0;
    case WIFI_STARTED:
        m->starting = false;
        return 0;
    case WIFI_NO_MEMORY:
        if (!m->starting)
            return 0;
        m->starting = false;
        m->phase = PHASE_OFF;
        return fail(m, RADIO_NO_MEMORY);
    case WIFI_SEARCHED:
        return m->searching ? searched(m, now) : 0;
    case WIFI_ASSOCIATED:
        if (m->phase != PHASE_FAST && m->phase != PHASE_JOIN)
            return 0;
        m->target.channel = e->network.channel;
        memcpy(m->target.bssid, e->network.bssid, sizeof m->target.bssid);
        m->phase = PHASE_ADDRESS;
        m->deadline = now + WIFI_STEP_US;
        return 0;
    case WIFI_ADDRESSED:
        return addressed(m, now);
    case WIFI_DROPPED:
        return dropped(m, (wifi_drop_t)e->value, now);
    case WIFI_SYNCED: {
        if (!m->syncing)
            return 0;
        unsigned daily = now >= m->sync_due ? WIFI_DO_DAILY : 0;
        m->sync_due = now + WIFI_DAY_US;
        m->synced = e->utc;
        m->changed = true;
        m->syncing = false;
        m->jobs &= ~JOB_SYNC;
        linger(m, now);
        return daily;
    }
    case WIFI_UNSYNCED:
        m->tried = now;
        m->syncing = false;
        m->jobs &= ~JOB_SYNC;
        linger(m, now);
        return 0;
    default:
        return 0;
    }
}

unsigned wifi_machine_step(wifi_machine_t *m, const radio_event_t *e, int64_t now)
{
    uint8_t was = state(m), reason = m->reason;
    unsigned bits = react(m, e, now);
    bool settled = m->phase == PHASE_OFF || m->phase == PHASE_IDLE || m->phase == PHASE_ONLINE;
    if (settled || !m->allowed)
        bits |= advance(m, now);
    if (m->changed || state(m) != was || m->reason != reason)
        m->version++;
    m->changed = false;
    return bits;
}

int64_t wifi_machine_due(const wifi_machine_t *m)
{
    int64_t due = INT64_MAX;
    if (m->searching || connecting(m))
        due = m->deadline;
    if (m->syncing && m->sync_deadline < due)
        due = m->sync_deadline;
    if ((m->phase == PHASE_IDLE || m->phase == PHASE_ONLINE) && !has_work(m) && m->linger_end < due)
        due = m->linger_end;
    if (m->automatic && m->allowed && m->awake && m->known.count && m->phase == PHASE_OFF) {
        int64_t daily =
            m->sync_due > m->tried + WIFI_RETRY_US ? m->sync_due : m->tried + WIFI_RETRY_US;
        if (daily < due)
            due = daily;
    }
    return due;
}

void wifi_machine_seen(wifi_machine_t *m, const wifi_seen_t *ap)
{
    m->changed = true;
    if (m->fresh_search) {
        m->fresh_search = m->country_mixed = false;
        memset(m->found, 0, sizeof m->found);
        memset(m->country, 0, sizeof m->country);
        m->found_count = 0;
        m->best = -1;
    }
    bool country = ap->country[0] >= 'A' && ap->country[0] <= 'Z' && ap->country[1] >= 'A' &&
                   ap->country[1] <= 'Z';
    if (country && !m->country[0])
        memcpy(m->country, ap->country, 2);
    else if (country && memcmp(m->country, ap->country, 2))
        m->country_mixed = true;
    /* Hidden networks are joined by their typed name. */
    if (!ap->name.length || ap->name.length > RADIO_NAME_MAX)
        return;

    for (int k = 0; k < m->known.count; k++) {
        const wifi_network_t *n = &m->known.list[k];
        if (same_name(&n->name, &ap->name) && !!n->password[0] == ap->locked &&
            (m->best < 0 || ap->rssi > m->best_rssi)) {
            m->best = (int8_t)k;
            m->best_rssi = ap->rssi;
            m->best_channel = ap->channel;
            memcpy(m->best_bssid, ap->bssid, sizeof m->best_bssid);
        }
    }

    int i = 0;
    while (i < m->found_count && !same_name(&m->found[i].name, &ap->name))
        i++;
    if (i < m->found_count) {
        if (ap->rssi <= m->rssi[i])
            return;
    } else if (m->found_count < WIFI_FOUND_MAX) {
        m->found_count++;
    } else if (ap->rssi > m->rssi[WIFI_FOUND_MAX - 1]) {
        i = WIFI_FOUND_MAX - 1;
    } else {
        return;
    }
    for (; i > 0 && m->rssi[i - 1] < ap->rssi; i--) {
        m->found[i] = m->found[i - 1];
        m->rssi[i] = m->rssi[i - 1];
    }
    m->found[i] = (wifi_found_t){ap->name, wifi_bars(ap->rssi), ap->locked};
    m->rssi[i] = ap->rssi;
}

uint8_t wifi_bars(int rssi)
{
    return rssi >= -60 ? 3 : rssi >= -75 ? 2 : 1;
}

void wifi_machine_facts(const wifi_machine_t *m, wifi_facts_t *out)
{
    memset(out, 0, sizeof *out);
    out->version = m->version;
    out->state = state(m);
    out->reason = m->failed ? m->reason : 0;
    out->known_count = m->known.count;
    out->found_count = m->found_count;
    out->joins = m->joins;
    if (!m->country_mixed)
        memcpy(out->country, m->country, 2);
    out->synced = m->synced;
    for (int i = 0; i < m->known.count; i++)
        out->known[i] = m->known.list[i].name;
    memcpy(out->found, m->found, sizeof out->found);
}

static bool valid(const wifi_network_t *n, const wifi_known_t *k, int before)
{
    const char *end = memchr(n->password, 0, sizeof n->password);
    size_t length = end ? (size_t)(end - n->password) : 0;
    if (!end || (length && length < 8) || !n->name.length || n->name.length > RADIO_NAME_MAX ||
        n->channel > 14)
        return false;
    for (int i = 0; i < before; i++)
        if (same_name(&k->list[i].name, &n->name))
            return false;
    return true;
}

int wifi_known_check(wifi_known_t *k)
{
    int count = k->format == WIFI_FORMAT && k->count <= WIFI_KNOWN_MAX ? k->count : 0, kept = 0;
    for (int i = 0; i < count; i++) {
        wifi_network_t n = k->list[i];
        if (!valid(&n, k, kept))
            continue;
        memset(n.name.bytes + n.name.length, 0, RADIO_NAME_MAX - n.name.length);
        size_t length = strlen(n.password);
        memset(n.password + length, 0, sizeof n.password - length);
        k->list[kept++] = n;
    }
    memset(&k->list[kept], 0, (size_t)(WIFI_KNOWN_MAX - kept) * sizeof k->list[0]);
    k->format = WIFI_FORMAT;
    k->count = (uint8_t)kept;
    return kept;
}

void wifi_machine_start(wifi_machine_t *m, size_t known_size, bool allowed, int64_t synced,
                        int64_t sync_in, int64_t now)
{
    _Static_assert(offsetof(wifi_machine_t, known) == 0, "the known networks come first");
    memset((uint8_t *)m + sizeof m->known, 0, sizeof *m - sizeof m->known);
    if (known_size != sizeof m->known)
        memset(&m->known, 0, sizeof m->known);
    wifi_known_check(&m->known);
    m->allowed = allowed;
    m->awake = m->automatic = true;
    m->best = -1;
    m->synced = synced;
    m->sync_due = now + sync_in;
    m->tried = now - WIFI_RETRY_US;
    m->version = 1;
}
