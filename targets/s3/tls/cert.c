/* Restricted X.509 profile. The exact issuer DER is pinned, so a
 * different issuer with the same name or key cannot extend trust.
 * Only the signed DNS names in subjectAltName identify a service. */
#include "cert.h"

typedef struct {
    const uint8_t *p;
    size_t n;
} span_t;

typedef struct {
    span_t tbs, issuer, subject, signature;
    tls_rsa_t key;
} cert_t;

static bool take(span_t *s, unsigned type, span_t *v)
{
    if (s->n < 2 || s->p[0] != type)
        return false;
    size_t header = 2, n = s->p[1];
    if (n >= 128) {
        size_t bytes = n & 127;
        if (!bytes || bytes > 2 || s->n < 2 + bytes || !s->p[2])
            return false;
        n = s->p[2];
        if (bytes == 2)
            n = n * 256 + s->p[3];
        if (n < 128)
            return false;
        header += bytes;
    }
    if (n > s->n - header)
        return false;
    *v = (span_t){s->p + header, n};
    s->p += header + n;
    s->n -= header + n;
    return true;
}

static bool inside(span_t s, unsigned type, span_t *v)
{
    return take(&s, type, v) && !s.n;
}

static bool same(span_t s, const void *raw, size_t n)
{
    return s.n == n && !memcmp(s.p, raw, n);
}

static bool algorithm(span_t *s, unsigned last)
{
    /* sha256WithRSAEncryption or rsaEncryption with NULL parameters */
    static const uint8_t oid[] = {6,9,42,134,72,134,247,13,1,1};
    span_t v;
    return take(s, 48, &v) && v.n == sizeof oid + 3 && !memcmp(v.p, oid, sizeof oid) &&
           v.p[10] == last && v.p[11] == 5 && !v.p[12];
}

static bool read_key(span_t s, tls_rsa_t *key)
{
    span_t bits, seq, n, e;
    if (!algorithm(&s, 1) || !inside(s, 3, &bits) || !bits.n || bits.p[0] ||
        !inside((span_t){bits.p + 1, bits.n - 1}, 48, &seq) ||
        !take(&seq, 2, &n) || n.n != TLS_MODULUS + 1 || n.p[0] || !(n.p[1] & 128) ||
        !(n.p[TLS_MODULUS] & 1) || !inside(seq, 2, &e) || !same(e, "\1\0\1", 3))
        return false;
    memcpy(key->n, n.p + 1, TLS_MODULUS);
    return true;
}

static bool date(span_t *s, int64_t *seconds)
{
    /* Only UTCTime. The pinned issuers expire before 2050. */
    span_t v;
    if (!take(s, 23, &v) || v.n != 13 || v.p[12] != 'Z')
        return false;
    int a[6] = {0};
    for (unsigned i = 0; i < 12; ++i) {
        unsigned d = v.p[i] - '0';
        if (d > 9)
            return false;
        a[i / 2] = a[i / 2] * 10 + d;
    }
    int year = a[0] + (a[0] < 50 ? 2000 : 1900), month = a[1];
    if (year < 1970 || !month || month > 12 || !a[2] ||
        a[3] > 23 || a[4] > 59 || a[5] > 59)
        return false;
    static const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int before = 0;
    for (int y = 1970; y < year; ++y)
        before += 365 + (y % 4 == 0);
    for (int m = 1; m < month; ++m)
        before += days[m - 1] + (m == 2 && year % 4 == 0);
    if (a[2] > days[month - 1] + (month == 2 && year % 4 == 0))
        return false;
    *seconds = ((int64_t)(before + a[2] - 1) * 86400) + a[3] * 3600 + a[4] * 60 + a[5];
    return true;
}

static bool dns_name(span_t name, const char *host)
{
    if (name.n > 2 && name.p[0] == '*' && name.p[1] == '.') {
        const char *dot = strchr(host, '.');
        if (!dot || dot == host || !strchr(dot + 1, '.'))
            return false;
        host = dot + 1;
        name.p += 2;
        name.n -= 2;
    }
    if (!name.n || strlen(host) != name.n)
        return false;
    for (size_t i = 0; i < name.n; ++i) {
        unsigned c = name.p[i];
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c != (unsigned char)host[i])
            return false;
    }
    return true;
}

static bool names(span_t value, const char *host)
{
    span_t list, name;
    if (!inside(value, 48, &list))
        return false;
    bool matched = false;
    while (list.n) {
        if (!take(&list, 130, &name))
            return false;
        matched |= dns_name(name, host);
    }
    return matched;
}

static bool extensions(span_t s, const char *host)
{
    enum { USAGE = 1, BASIC = 2, PURPOSE = 4, HOST = 8 };
    unsigned seen = 0;
    span_t list;
    if (!inside(s, 48, &list))
        return false;
    while (list.n) {
        span_t ext, oid, value;
        if (!take(&list, 48, &ext) || !take(&ext, 6, &oid) || !oid.n)
            return false;
        bool critical = ext.n && ext.p[0] == 1;
        if (critical && (!take(&ext, 1, &value) || !same(value, "\377", 1)))
            return false;
        if (!inside(ext, 4, &value))
            return false;
        unsigned field = 0;
        if (same(oid, "\125\35\17", 3)) {
            field = USAGE;
            span_t usage;
            if (!inside(value, 3, &usage) || usage.n != 2 || usage.p[0] > 7 ||
                (usage.p[1] & ((1u << usage.p[0]) - 1)) ||
                (host ? (!(usage.p[1] & 128) || (usage.p[1] & 4)) : !(usage.p[1] & 4)))
                return false;
        } else if (same(oid, "\125\35\23", 3)) {
            field = BASIC;
            if (host ? !same(value, "\60\0", 2) :
                (!same(value, "\60\6\1\1\377\2\1\0", 8) && !same(value, "\60\3\1\1\377", 5)))
                return false;
        } else if (same(oid, "\125\35\45", 3)) {
            field = PURPOSE;
            span_t u, purpose;
            if (!inside(value, 48, &u))
                return false;
            bool server = false;
            while (u.n) {
                if (!take(&u, 6, &purpose))
                    return false;
                server |= same(purpose, "\53\6\1\5\5\7\3\1", 8);
            }
            if (!server)
                return false;
        } else if (same(oid, "\125\35\21", 3)) {
            field = HOST;
            if (!host || !names(value, host))
                return false;
        } else if (critical) {
            return false;
        }
        if (seen & field)
            return false;
        seen |= field;
    }
    return seen == (unsigned)(USAGE | BASIC | PURPOSE | (host ? HOST : 0));
}

static bool read_cert(span_t s, const char *host, int64_t now, cert_t *cert)
{
    span_t list, tbs, version, serial, period, key, ext;
    int64_t from, until;
    if (!inside(s, 48, &list))
        return false;
    const uint8_t *start = list.p;
    if (!take(&list, 48, &tbs))
        return false;
    cert->tbs = (span_t){start, (size_t)(list.p - start)};
    return algorithm(&list, 11) && inside(list, 3, &cert->signature) &&
           cert->signature.n && !cert->signature.p[0] &&
           take(&tbs, 160, &version) && same(version, "\2\1\2", 3) &&
           take(&tbs, 2, &serial) && serial.n && serial.n <= 20 && !(serial.p[0] & 128) &&
           algorithm(&tbs, 11) &&
           take(&tbs, 48, &cert->issuer) && cert->issuer.n &&
           take(&tbs, 48, &period) && date(&period, &from) && date(&period, &until) &&
           !period.n && from <= now && now <= until && take(&tbs, 48, &cert->subject) &&
           take(&tbs, 48, &key) && read_key(key, &cert->key) &&
           inside(tbs, 163, &ext) && extensions(ext, host);
}

bool tls_certificate(const tls_peer_t *peer, const uint8_t *leaf, size_t size,
                     const uint8_t *issuer, size_t issuer_size, tls_rsa_t *key)
{
    uint8_t hash[32];
    tls_hash(issuer, issuer_size, hash);
    bool trusted = false;
    for (size_t i = 0; i < peer->count; ++i)
        trusted |= tls_equal(hash, peer->issuers[i], 32);
    cert_t ca, end;
    if (!trusted || !read_cert((span_t){issuer, issuer_size}, NULL, peer->now, &ca) ||
        !read_cert((span_t){leaf, size}, peer->name, peer->now, &end) ||
        !same(ca.subject, end.issuer.p, end.issuer.n) || end.signature.n != TLS_MODULUS + 1)
        return false;
    tls_hash(end.tbs.p, end.tbs.n, hash);
    if (!tls_rsa_check(&ca.key, false, hash, end.signature.p + 1))
        return false;
    *key = end.key;
    return true;
}
