/* X.509 path validation, RFC 5280 section 6, reduced to what TLS server
 * authentication needs. The path runs from the leaf through the
 * certificates the server sent to the first trust anchor whose name and
 * key verify. Names compare as exact DER. Only the signed subjectAltName
 * entries identify a service; the common name is never used. */
#include "cert.h"

typedef struct {
    const uint8_t *p;
    size_t n;
} span_t;

/* One DER element with a single-byte tag and a minimal length. */
static bool any(span_t *s, unsigned *tag, span_t *v, span_t *whole)
{
    if (s->n < 2 || (s->p[0] & 0x1f) == 0x1f)
        return false;
    size_t header = 2, n = s->p[1];
    if (n >= 128) {
        size_t bytes = n & 127;
        if (!bytes || bytes > 3 || s->n < 2 + bytes || !s->p[2])
            return false;
        n = 0;
        for (size_t i = 0; i < bytes; ++i)
            n = n << 8 | s->p[2 + i];
        if (n < 128 || (bytes > 1 && n < (1u << (8 * (bytes - 1)))))
            return false;
        header += bytes;
    }
    if (n > s->n - header)
        return false;
    *tag = s->p[0];
    *v = (span_t){s->p + header, n};
    if (whole)
        *whole = (span_t){s->p, header + n};
    s->p += header + n;
    s->n -= header + n;
    return true;
}

static bool take(span_t *s, unsigned type, span_t *v)
{
    span_t copy = *s;
    unsigned tag;
    if (!any(&copy, &tag, v, NULL) || tag != type)
        return false;
    *s = copy;
    return true;
}

static bool take_whole(span_t *s, unsigned type, span_t *whole)
{
    span_t copy = *s, v;
    unsigned tag;
    if (!any(&copy, &tag, &v, whole) || tag != type)
        return false;
    *s = copy;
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

static bool equal_spans(span_t a, span_t b)
{
    return a.n == b.n && !memcmp(a.p, b.p, a.n);
}

/* Object identifiers, content bytes only. */
static const uint8_t RSA_OID[] = {0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01};      /* pkcs-1 arc */
static const uint8_t EC_KEY[] = {0x2a,0x86,0x48,0xce,0x3d,0x02,0x01};
static const uint8_t P256[] = {0x2a,0x86,0x48,0xce,0x3d,0x03,0x01,0x07};
static const uint8_t P384[] = {0x2b,0x81,0x04,0x00,0x22};
static const uint8_t ECDSA_OID[] = {0x2a,0x86,0x48,0xce,0x3d,0x04,0x03};       /* + 2, 3, 4 */
static const uint8_t SHA2_OID[] = {0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02};   /* + 1, 2, 3 */

static unsigned sha2(span_t oid)
{
    if (oid.n != sizeof SHA2_OID + 1 || memcmp(oid.p, SHA2_OID, sizeof SHA2_OID))
        return 0;
    unsigned last = oid.p[sizeof SHA2_OID];
    return last == 1 ? 32 : last == 2 ? 48 : last == 3 ? 64 : 0;
}

/* AlgorithmIdentifier of a hash: OID with absent or NULL parameters. */
static unsigned hash_algorithm(span_t s)
{
    span_t oid, null;
    if (!take(&s, 6, &oid))
        return 0;
    if (s.n && (!take(&s, 5, &null) || null.n || s.n))
        return 0;
    return sha2(oid);
}

/* RSASSA-PSS-params, RFC 4055 section 3.1. SHA-1 defaults are refused. */
static bool pss_params(span_t s, tls_scheme_t *out)
{
    span_t field, inner, oid;
    if (!take(&s, 0xa0, &field) || !inside(field, 0x30, &inner) || !(out->hash = hash_algorithm(inner)))
        return false;
    if (!take(&s, 0xa1, &field) || !inside(field, 0x30, &inner) || !take(&inner, 6, &oid) ||
        !same(oid, "\x2a\x86\x48\x86\xf7\x0d\x01\x01\x08", 9) || !take(&inner, 0x30, &field) ||
        inner.n || hash_algorithm(field) != out->hash)
        return false;
    out->salt = 20;
    if (take(&s, 0xa2, &field)) {
        span_t value;
        if (!inside(field, 2, &value) || !value.n || value.n > 2 || (value.p[0] & 128))
            return false;
        out->salt = value.n == 1 ? value.p[0] : value.p[0] << 8 | value.p[1];
    }
    if (take(&s, 0xa3, &field) && !same(field, "\x02\x01\x01", 3))
        return false;
    return !s.n && out->salt <= 512;
}

/* A certificate's signatureAlgorithm, as a scheme. */
static bool cert_scheme(span_t alg, tls_scheme_t *out)
{
    span_t oid, rest = alg, null;
    memset(out, 0, sizeof *out);
    if (!take(&rest, 6, &oid))
        return false;
    if (oid.n == sizeof RSA_OID + 1 && !memcmp(oid.p, RSA_OID, sizeof RSA_OID)) {
        unsigned last = oid.p[sizeof RSA_OID];
        if (last == 10) {
            span_t params;
            out->kind = TLS_PSS;
            return inside(rest, 0x30, &params) && pss_params(params, out);
        }
        out->kind = TLS_PKCS1;
        out->salt = -1;
        out->hash = last == 11 ? 32 : last == 12 ? 48 : last == 13 ? 64 : 0;
        return out->hash && (!rest.n || (take(&rest, 5, &null) && !null.n && !rest.n));
    }
    if (oid.n == sizeof ECDSA_OID + 1 && !memcmp(oid.p, ECDSA_OID, sizeof ECDSA_OID) && !rest.n) {
        unsigned last = oid.p[sizeof ECDSA_OID];
        out->kind = TLS_ECDSA;
        out->hash = last == 2 ? 32 : last == 3 ? 48 : last == 4 ? 64 : 0;
        return out->hash != 0;
    }
    return false;
}

bool tls_scheme(unsigned code, bool tls13, tls_scheme_t *out)
{
    memset(out, 0, sizeof *out);
    unsigned high = code >> 8, low = code & 255;
    out->hash = high == 4 || low == 4 ? 32 : high == 5 || low == 5 ? 48 : high == 6 || low == 6 ? 64 : 0;
    if (low == 1 && high >= 4 && high <= 6 && !tls13) {
        out->kind = TLS_PKCS1;
        out->salt = -1;
    } else if (low == 3 && (high == 4 || high == 5)) {
        out->kind = TLS_ECDSA;
        out->curve = tls13 ? (high == 4 ? TLS_KEY_P256 : TLS_KEY_P384) : 0;
    } else if (high == 8 && low >= 4 && low <= 6) {
        out->kind = TLS_PSS;
        out->salt = out->hash;
    } else {
        return false;
    }
    return true;
}

bool tls_read_key(const uint8_t *der, size_t size, tls_public_t *key)
{
    span_t s = {der, size}, alg, oid, bits, seq, n, e;
    memset(key, 0, sizeof *key);
    if (!inside(s, 0x30, &s) || !take(&s, 0x30, &alg) || !inside(s, 3, &bits) || !bits.n || bits.p[0] ||
        !take(&alg, 6, &oid))
        return false;
    bits.p++;
    bits.n--;
    if (same(oid, "\x2a\x86\x48\x86\xf7\x0d\x01\x01\x01", 9)) {
        span_t null;
        if ((alg.n && (!take(&alg, 5, &null) || null.n || alg.n)) || !inside(bits, 0x30, &seq) ||
            !take(&seq, 2, &n) || !inside(seq, 2, &e) || !n.n || (n.p[0] & 128) || !e.n || e.n > 4 ||
            (e.p[0] & 128) || (e.n > 1 && !e.p[0]))
            return false;
        if (n.p[0] == 0 && n.n > 1) {
            if (!(n.p[1] & 128))
                return false;
            n.p++;
            n.n--;
        }
        uint32_t exponent = 0;
        for (size_t i = 0; i < e.n; ++i)
            exponent = exponent << 8 | e.p[i];
        if (n.n < TLS_RSA_MIN || n.n > TLS_RSA_BYTES || (n.n == TLS_RSA_MIN && !(n.p[0] & 128)) ||
            !(n.p[n.n - 1] & 1) || exponent < 3 || !(exponent & 1))
            return false;
        *key = (tls_public_t){n.p, (uint16_t)n.n, TLS_KEY_RSA, exponent};
        return true;
    }
    span_t curve;
    if (!same(oid, EC_KEY, sizeof EC_KEY) || !inside(alg, 6, &curve))
        return false;
    uint8_t type = same(curve, P256, sizeof P256) ? TLS_KEY_P256 : same(curve, P384, sizeof P384) ? TLS_KEY_P384 : 0;
    if (!type || bits.n != (type == TLS_KEY_P256 ? 65u : 97u) || bits.p[0] != 4)
        return false;
    *key = (tls_public_t){bits.p, (uint16_t)bits.n, type, 0};
    return true;
}

void tls_key_view(const tls_key_t *key, tls_public_t *view)
{
    *view = (tls_public_t){key->data, key->size, key->type, key->e};
}

/* Signatures. ECDSA values arrive as DER Ecdsa-Sig-Value. */
static bool integer(span_t *s, uint8_t *out, size_t size)
{
    span_t v;
    if (!take(s, 2, &v) || !v.n || (v.p[0] & 128) || (v.n > 1 && !v.p[0] && !(v.p[1] & 128)))
        return false;
    if (!v.p[0] && v.n > 1) {
        v.p++;
        v.n--;
    }
    if (v.n > size)
        return false;
    memset(out, 0, size - v.n);
    memcpy(out + size - v.n, v.p, v.n);
    return true;
}

bool tls_verify_start(tls_verify_t *v, const tls_public_t *key, const tls_scheme_t *scheme,
                      const uint8_t *hash, const uint8_t *sig, size_t sig_size)
{
    memset(v, 0, sizeof *v);
    v->kind = scheme->kind;
    v->size = scheme->hash;
    v->salt = scheme->salt;
    memcpy(v->hash, hash, scheme->hash);
    if (key->type == TLS_KEY_RSA) {
        return (scheme->kind == TLS_PKCS1 || scheme->kind == TLS_PSS) &&
               tls_rsa_start(&v->u.rsa, key->data, key->size, key->e, sig, sig_size);
    }
    const ec_curve_t *c = key->type == TLS_KEY_P256 ? &ec_p256 : &ec_p384;
    uint8_t r[EC_BYTES], s[EC_BYTES];
    ec_point_t q;
    span_t der = {sig, sig_size}, pair;
    size_t n = ec_size(c);
    return scheme->kind == TLS_ECDSA && (!scheme->curve || scheme->curve == key->type) &&
           inside(der, 0x30, &pair) && integer(&pair, r, n) && integer(&pair, s, n) && !pair.n &&
           ec_point_read(c, &q, key->data, key->size) &&
           ec_verify_start(&v->u.ec, c, &q, hash, scheme->hash, r, s);
}

bool tls_verify_step(tls_verify_t *v, const tls_public_t *key, unsigned budget)
{
    if (v->kind == TLS_ECDSA)
        return ec_step(&v->u.ec, budget);
    return tls_rsa_step(&v->u.rsa, key->data, key->size, budget);
}

bool tls_verify_result(tls_verify_t *v, const tls_public_t *key)
{
    bool ok = v->kind == TLS_ECDSA ? ec_verify_result(&v->u.ec) :
              tls_rsa_result(&v->u.rsa, key->data, key->size, v->salt, v->size, v->hash);
    vault_wipe(v, sizeof *v);
    return ok;
}

/* Certificates. */
typedef struct {
    span_t whole, tbs, algorithm, signature, issuer, subject, key, names;
    int64_t from, until;
    int path;               /* pathLenConstraint, -1 when absent */
    int usage;              /* first byte of keyUsage, -1 when absent */
    unsigned purposes;      /* extendedKeyUsage, 0 when absent */
    bool ca, basic, refused;
    tls_scheme_t scheme;
} cert_t;
enum { SERVER = 1, CLIENT = 2, ANY = 4, LISTED = 8 };

static int64_t days(int year, int month, int day)
{
    /* Days from 1970-01-01 to the given proleptic Gregorian date. */
    int y = year - (month <= 2);
    int era = y / 400, yoe = y - era * 400;
    int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}

static bool date(span_t *s, int64_t *seconds)
{
    span_t v;
    unsigned tag;
    if (!any(s, &tag, &v, NULL))
        return false;
    unsigned digits = tag == 23 ? 12 : tag == 24 ? 14 : 0;
    if (!digits || v.n != digits + 1 || v.p[digits] != 'Z')
        return false;
    int a[7] = {0};
    for (unsigned i = 0; i < digits; ++i) {
        unsigned d = v.p[i] - '0';
        if (d > 9)
            return false;
        a[i / 2] = a[i / 2] * 10 + d;
    }
    /* UTCTime YYMMDDhhmmss, years 1950 to 2049; GeneralizedTime YYYYMMDDhhmmss. */
    int year = tag == 23 ? a[0] + (a[0] < 50 ? 2000 : 1900) : a[0] * 100 + a[1];
    const int *f = a + (tag == 23 ? 1 : 2);
    int month = f[0], day = f[1];
    static const int lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    bool leap = (year % 4 == 0 && year % 100) || year % 400 == 0;
    if (!month || month > 12 || !day || day > lengths[month - 1] + (month == 2 && leap) ||
        f[2] > 23 || f[3] > 59 || f[4] > 59)
        return false;
    *seconds = days(year, month, day) * 86400 + f[2] * 3600 + f[3] * 60 + f[4];
    return true;
}

static bool extensions(span_t s, cert_t *c)
{
    enum { USAGE = 1, BASIC = 2, PURPOSE = 4, NAMES = 8 };
    unsigned seen = 0;
    span_t list;
    if (!inside(s, 0x30, &list) || !list.n)
        return false;
    while (list.n) {
        span_t ext, oid, value, flag;
        if (!take(&list, 0x30, &ext) || !take(&ext, 6, &oid) || !oid.n)
            return false;
        bool critical = false;
        if (take(&ext, 1, &flag)) {
            if (flag.n != 1 || (flag.p[0] && flag.p[0] != 255))
                return false;
            critical = flag.p[0] != 0;
        }
        if (!inside(ext, 4, &value))
            return false;
        unsigned field = 0;
        if (same(oid, "\x55\x1d\x0f", 3)) {
            field = USAGE;
            span_t bits;
            if (!inside(value, 3, &bits) || !bits.n || bits.p[0] > 7 || (bits.n == 1 && bits.p[0]))
                return false;
            c->usage = bits.n > 1 ? bits.p[1] : 0;
        } else if (same(oid, "\x55\x1d\x13", 3)) {
            field = BASIC;
            span_t seq, item;
            if (!inside(value, 0x30, &seq))
                return false;
            c->basic = true;
            if (take(&seq, 1, &item)) {
                if (item.n != 1 || item.p[0] != 255) /* DER omits FALSE */
                    return false;
                c->ca = true;
            }
            if (take(&seq, 2, &item)) {
                if (!item.n || item.n > 2 || (item.p[0] & 128) || !c->ca)
                    return false;
                c->path = item.n == 1 ? item.p[0] : 255;
            }
            if (seq.n)
                return false;
        } else if (same(oid, "\x55\x1d\x25", 3)) {
            field = PURPOSE;
            span_t seq, purpose;
            if (!inside(value, 0x30, &seq) || !seq.n)
                return false;
            c->purposes = LISTED;
            while (seq.n) {
                if (!take(&seq, 6, &purpose))
                    return false;
                if (same(purpose, "\x2b\x06\x01\x05\x05\x07\x03\x01", 8))
                    c->purposes |= SERVER;
                else if (same(purpose, "\x2b\x06\x01\x05\x05\x07\x03\x02", 8))
                    c->purposes |= CLIENT;
                else if (same(purpose, "\x55\x1d\x25\x00", 4))
                    c->purposes |= ANY;
            }
        } else if (same(oid, "\x55\x1d\x11", 3)) {
            field = NAMES;
            if (!inside(value, 0x30, &c->names) || !c->names.n)
                return false;
        } else if (same(oid, "\x55\x1d\x1e", 3)) {
            /* Name constraints are not enforced, so never trust past them. */
            c->refused = true;
        } else if (critical) {
            c->refused = true;
        }
        if (seen & field)
            return false;
        seen |= field;
    }
    return true;
}

static bool parse(const uint8_t *der, size_t size, cert_t *c)
{
    span_t s = {der, size}, list, tbs, version, serial, alg, period, inner_alg, ext;
    memset(c, 0, sizeof *c);
    c->path = c->usage = -1;
    if (!take_whole(&s, 0x30, &c->whole) || s.n)
        return false;
    s = c->whole;
    if (!take(&s, 0x30, &list))
        return false;
    span_t rest = list;
    if (!take_whole(&rest, 0x30, &c->tbs) || !take(&rest, 0x30, &alg) || !inside(rest, 3, &c->signature) ||
        !c->signature.n || c->signature.p[0])
        return false;
    c->signature.p++;
    c->signature.n--;
    c->algorithm = alg;
    if (!inside(c->tbs, 0x30, &tbs) || !take(&tbs, 0xa0, &version) || !same(version, "\2\1\2", 3) ||
        !take(&tbs, 2, &serial) || !serial.n || serial.n > 32 || !take(&tbs, 0x30, &inner_alg) ||
        !equal_spans(inner_alg, alg) || !take_whole(&tbs, 0x30, &c->issuer) ||
        !take(&tbs, 0x30, &period) || !date(&period, &c->from) || !date(&period, &c->until) || period.n ||
        !take_whole(&tbs, 0x30, &c->subject) || !take_whole(&tbs, 0x30, &c->key))
        return false;
    span_t unique;
    take(&tbs, 0x81, &unique);
    take(&tbs, 0x82, &unique);
    if (!inside(tbs, 0xa3, &ext) || !extensions(ext, c))
        return false;
    return cert_scheme(alg, &c->scheme);
}

/* Names. */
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
        unsigned ch = name.p[i];
        if (ch >= 'A' && ch <= 'Z')
            ch += 32;
        if (ch != (unsigned char)host[i])
            return false;
    }
    return true;
}

static bool names_match(span_t names, const char *host)
{
    uint8_t ip[16];
    int ip_size = tls_host(host, ip);
    bool matched = false;
    while (names.n) {
        span_t v;
        unsigned tag;
        if (!any(&names, &tag, &v, NULL))
            return false;
        if (tag == 0x82 && !ip_size)
            matched |= dns_name(v, host);
        else if (tag == 0x87 && ip_size > 0)
            matched |= v.n == (size_t)ip_size && !memcmp(v.p, ip, v.n);
    }
    return matched;
}

static int digits(const char **s, unsigned base, unsigned limit, unsigned max_digits)
{
    unsigned v = 0, n = 0;
    for (;; ++n, ++*s) {
        unsigned ch = (unsigned char)**s, d;
        if (ch >= '0' && ch <= '9')
            d = ch - '0';
        else if (base == 16 && ch >= 'a' && ch <= 'f')
            d = ch - 'a' + 10;
        else
            break;
        if (n == max_digits || (base == 10 && n == 1 && v == 0))
            return -1;
        v = v * base + d;
    }
    return n && v <= limit ? (int)v : -1;
}

int tls_host(const char *s, uint8_t ip[16])
{
    size_t n = strlen(s);
    if (!n || n > 253)
        return -1;
    if (strchr(s, ':')) {
        /* IPv6: up to eight groups, one "::" for the zeros. */
        uint8_t head[16], tail[16];
        unsigned h = 0, t = 0;
        bool gap = false;
        const char *p = s;
        if (p[0] == ':' && p[1] == ':') {
            gap = true;
            p += 2;
        }
        while (*p) {
            int group = digits(&p, 16, 0xffff, 4);
            if (group < 0 || h + t >= 16)
                return -1;
            uint8_t *out = gap ? tail + t : head + h;
            out[0] = group >> 8;
            out[1] = group;
            if (gap)
                t += 2;
            else
                h += 2;
            if (!*p)
                break;
            if (*p++ != ':' || !*p)
                return -1;
            if (*p == ':') {
                if (gap)
                    return -1;
                gap = true;
                if (!*++p)
                    break;
            }
        }
        if ((gap ? h + t > 14 : h != 16))
            return -1;
        memset(ip, 0, 16);
        memcpy(ip, head, h);
        memcpy(ip + 16 - t, tail, t);
        return 16;
    }
    const char *p = s;
    bool numeric = true;
    for (unsigned i = 0; i < 4 && numeric; ++i) {
        int octet = digits(&p, 10, 255, 3);
        if (octet < 0 || (i < 3 && *p++ != '.'))
            numeric = false;
        else
            ip[i] = (uint8_t)octet;
    }
    if (numeric && !*p)
        return 4;
    /* Lower-case letters, digits and hyphens in dot-separated labels,
     * not all-numeric at the end. */
    size_t label = 0;
    bool letters = false;
    for (size_t i = 0; i < n; ++i) {
        unsigned ch = (unsigned char)s[i];
        if (ch == '.' && label) {
            label = 0;
            letters = false;
        } else if (((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-') && label < 63) {
            ++label;
            letters |= !(ch >= '0' && ch <= '9');
        } else {
            return -1;
        }
    }
    return label && letters ? 0 : -1;
}

/* Purposes: absent, serverAuth or anyExtendedKeyUsage. */
static bool server_purpose(const cert_t *c)
{
    return !c->purposes || (c->purposes & (SERVER | ANY));
}

static bool usable_key(const cert_t *c, tls_public_t *key)
{
    return tls_read_key(c->key.p, c->key.n, key);
}

static bool check_leaf(const cert_t *c, const tls_peer_t *peer, bool trusted)
{
    tls_public_t key;
    return !c->refused && peer->now >= c->from && peer->now <= c->until && (!c->ca || trusted) &&
           (c->usage < 0 || (c->usage & 0x80)) && server_purpose(c) && c->names.n &&
           names_match(c->names, peer->name) && usable_key(c, &key);
}

/* An intermediate that would have below it this many intermediates. */
static bool check_ca(const cert_t *c, const tls_peer_t *peer, unsigned below)
{
    tls_public_t key;
    return !c->refused && c->basic && c->ca && (c->path < 0 || (unsigned)c->path >= below) &&
           (c->usage < 0 || (c->usage & 0x04)) && server_purpose(c) &&
           peer->now >= c->from && peer->now <= c->until && usable_key(c, &key);
}

static bool pinned(const tls_peer_t *peer, span_t der)
{
    uint8_t hash[32];
    bool found = false;
    if (!peer->pin_count)
        return false;
    tls_hash(32, der.p, der.n, hash);
    for (size_t i = 0; i < peer->pin_count; ++i)
        found |= tls_equal(hash, peer->pins[i], 32);
    return found;
}

static bool server_cert(const tls_chain_t *c, const uint8_t *base, unsigned i, cert_t *out)
{
    return i < c->count && parse(base + c->at[i], c->size[i], out);
}

/* Candidates: 0 is the extra CA, 1 to tls_root_count the roots, then
 * the server's certificates. */
static unsigned candidates(const tls_chain_t *c)
{
    return 1 + tls_root_count + c->count;
}

void tls_chain_key(const tls_chain_t *c, const tls_peer_t *peer, const uint8_t *base, tls_public_t *key)
{
    unsigned i = c->next - 1;
    cert_t cert;
    memset(key, 0, sizeof *key);
    if (i == 0) {
        if (parse(peer->ca, peer->ca_size, &cert))
            usable_key(&cert, key);
    } else if (i <= tls_root_count) {
        const tls_root_t *r = &tls_roots[i - 1];
        *key = (tls_public_t){r->key, r->key_size, r->type, 65537};
    } else if (server_cert(c, base, i - 1 - tls_root_count, &cert)) {
        usable_key(&cert, key);
    }
}

/* Certificate signatures that verified since the start, as marks. A service
 * sends the same chain on every connection, and three P-384 checks take
 * seconds. A mark is a SHA-256 over all that decides the result of the
 * arithmetic, so it says nothing about dates, names, purposes or trust: the
 * path checks those each time. Only certificates come here, never the
 * handshake's own signature, and never a check that failed. */
enum { MARKS = 8, MARK = 32 };
static struct {
    uint8_t mark[MARKS][MARK];
    uint8_t count, oldest;
} verified;

/* The sizes come first and the rest has the length they say, so different
 * inputs never make the same bytes. */
static void mark_of(const cert_t *cert, const tls_public_t *key, const uint8_t *hash, uint8_t mark[MARK])
{
    static const char label[] = "SumiOS certificate signature 1";
    const tls_scheme_t *s = &cert->scheme;
    const uint32_t numbers[] = {key->type, key->e, key->size, s->kind, s->hash, s->curve,
                                (uint32_t)(int32_t)s->salt, (uint32_t)cert->signature.n};
    tls_digest_t d;
    tls_digest_begin(&d, MARK);
    tls_digest_add(&d, label, sizeof label);
    tls_digest_add(&d, numbers, sizeof numbers);
    tls_digest_add(&d, key->data, key->size);
    tls_digest_add(&d, hash, s->hash);
    tls_digest_add(&d, cert->signature.p, cert->signature.n);
    tls_digest_end(&d, mark);
}

static bool remembered(const uint8_t mark[MARK])
{
    bool found = false;
    for (unsigned i = 0; i < verified.count; ++i)
        found |= tls_equal(mark, verified.mark[i], MARK);
    return found;
}

static void remember(const uint8_t mark[MARK])
{
    if (remembered(mark))
        return;
    memcpy(verified.mark[verified.oldest], mark, MARK);
    verified.oldest = (verified.oldest + 1) % MARKS;
    if (verified.count < MARKS)
        ++verified.count;
}

/* Finds the next issuer whose name and limits fit the end of the path. DONE
 * when its signature is remembered, CHECK when v has to run, FAIL without one. */
static int next_issuer(tls_chain_t *c, const tls_peer_t *peer, const uint8_t *base, tls_verify_t *v)
{
    cert_t current, issuer;
    if (!server_cert(c, base, c->path[c->depth - 1], &current))
        return TLS_CHAIN_FAIL;
    unsigned below = c->depth - 1;
    for (; c->next < candidates(c); ++c->next) {
        unsigned i = c->next;
        tls_public_t key;
        if (i == 0) {
            if (!peer->ca || !parse(peer->ca, peer->ca_size, &issuer) || !equal_spans(issuer.subject, current.issuer) ||
                issuer.refused || (issuer.basic && !issuer.ca) || (issuer.path >= 0 && (unsigned)issuer.path < below) ||
                peer->now < issuer.from || peer->now > issuer.until || !usable_key(&issuer, &key))
                continue;
        } else if (i <= tls_root_count) {
            const tls_root_t *r = &tls_roots[i - 1];
            if (!peer->roots || r->subject_size != current.issuer.n ||
                memcmp(r->subject, current.issuer.p, current.issuer.n) || (r->path != 255 && r->path < below))
                continue;
            key = (tls_public_t){r->key, r->key_size, r->type, 65537};
        } else {
            unsigned k = i - 1 - tls_root_count;
            bool used = false;
            for (unsigned d = 0; d < c->depth; ++d)
                used |= c->path[d] == k;
            if (used || !server_cert(c, base, k, &issuer) || !equal_spans(issuer.subject, current.issuer) ||
                !check_ca(&issuer, peer, below) || !usable_key(&issuer, &key))
                continue;
            /* Without roots or a matching CA, only pinned certificates end a path. */
        }
        uint8_t hash[TLS_HASH_MAX], mark[MARK];
        tls_hash(current.scheme.hash, current.tbs.p, current.tbs.n, hash);
        mark_of(&current, &key, hash, mark);
        if (remembered(mark)) {
            ++c->next;
            return TLS_CHAIN_DONE;
        }
        if (!tls_verify_start(v, &key, &current.scheme, hash, current.signature.p, current.signature.n))
            continue;
        ++c->next;
        return TLS_CHAIN_CHECK;
    }
    return TLS_CHAIN_FAIL;
}

/* The issuer before c->next signed the end of the path. DONE at a trust
 * anchor, CHECK when the path goes on above it. */
static __attribute__((noinline)) int climb(tls_chain_t *c, const tls_peer_t *peer, const uint8_t *base)
{
    cert_t issuer;
    unsigned i = c->next - 1;
    if (i <= tls_root_count)
        return TLS_CHAIN_DONE;
    i -= 1 + tls_root_count;
    if (!server_cert(c, base, i, &issuer))
        return TLS_CHAIN_FAIL;
    if (pinned(peer, issuer.whole))
        return TLS_CHAIN_DONE;
    if (c->depth == TLS_DEPTH)
        return TLS_CHAIN_FAIL;
    c->path[c->depth++] = i;
    c->next = 0;
    return TLS_CHAIN_CHECK;
}

/* The check of c->next - 1 has just succeeded by computation. */
static __attribute__((noinline)) void keep(const tls_chain_t *c, const tls_peer_t *peer, const uint8_t *base)
{
    cert_t current;
    tls_public_t key;
    uint8_t hash[TLS_HASH_MAX], mark[MARK];
    tls_chain_key(c, peer, base, &key);
    if (!key.size || !server_cert(c, base, c->path[c->depth - 1], &current))
        return;
    tls_hash(current.scheme.hash, current.tbs.p, current.tbs.n, hash);
    mark_of(&current, &key, hash, mark);
    remember(mark);
}

/* The certificates parsed in keep and climb stay off the stack below
 * tls_verify_start, the deepest call here. */
int tls_chain_next(tls_chain_t *c, const tls_peer_t *peer, const uint8_t *base, tls_verify_t *v, bool ok)
{
    ok = ok && c->next;
    if (ok)
        keep(c, peer, base);
    /* Each round that goes on adds a certificate to the path, TLS_DEPTH at most. */
    for (;;) {
        if (ok) {
            int r = climb(c, peer, base);
            if (r != TLS_CHAIN_CHECK)
                return r;
        }
        int r = next_issuer(c, peer, base, v);
        if (r != TLS_CHAIN_DONE)
            return r;
        ok = true;
    }
}

int tls_chain_begin(tls_chain_t *c, const tls_peer_t *peer, const uint8_t *base, tls_verify_t *v)
{
    cert_t leaf;
    c->depth = 1;
    c->path[0] = 0;
    c->next = 0;
    if (!c->count || !server_cert(c, base, 0, &leaf))
        return TLS_CHAIN_FAIL;
    /* The extra CA may be the server's own certificate, or a pin may name it. */
    bool own = peer->ca && peer->ca_size == leaf.whole.n && !memcmp(peer->ca, leaf.whole.p, leaf.whole.n);
    bool trusted = own || pinned(peer, leaf.whole);
    if (!check_leaf(&leaf, peer, trusted))
        return TLS_CHAIN_FAIL;
    if (trusted)
        return TLS_CHAIN_DONE;
    return tls_chain_next(c, peer, base, v, false);
}

bool tls_chain_leaf(const tls_chain_t *c, const uint8_t *base, tls_key_t *key)
{
    cert_t leaf;
    tls_public_t view;
    if (!server_cert(c, base, 0, &leaf) || !usable_key(&leaf, &view))
        return false;
    key->type = view.type;
    key->size = view.size;
    key->e = view.e;
    memcpy(key->data, view.data, view.size);
    return true;
}

/* PEM. Base64 from RFC 4648 section 4, whitespace allowed anywhere. */
static int sextet(unsigned c)
{
    if (c >= 'A' && c <= 'Z')
        return (int)(c - 'A');
    if (c >= 'a' && c <= 'z')
        return (int)(c - 'a' + 26);
    if (c >= '0' && c <= '9')
        return (int)(c - '0' + 52);
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

static const uint8_t *find(const uint8_t *p, const uint8_t *end, const char *s)
{
    size_t n = strlen(s);
    for (; (size_t)(end - p) >= n; ++p)
        if (!memcmp(p, s, n))
            return p;
    return NULL;
}

static bool key_label(const uint8_t *p, size_t n, bool *encrypted)
{
    static const char *const labels[] = {"PRIVATE KEY", "RSA PRIVATE KEY", "EC PRIVATE KEY"};
    *encrypted = n == 21 && !memcmp(p, "ENCRYPTED PRIVATE KEY", 21);
    for (unsigned i = 0; i < 3; ++i)
        if (n == strlen(labels[i]) && !memcmp(p, labels[i], n))
            return true;
    return *encrypted;
}

int tls_pem(uint8_t *text, size_t size, const char *label)
{
    const uint8_t *end = text + size, *p = text;
    while ((p = find(p, end, "-----BEGIN "))) {
        p += 11;
        const uint8_t *close = find(p, end, "-----");
        if (!close)
            return TLS_PEM_BAD;
        size_t n = (size_t)(close - p);
        bool encrypted = false;
        bool wanted = label ? n == strlen(label) && !memcmp(p, label, n) : key_label(p, n, &encrypted);
        p = close + 5;
        if (!wanted)
            continue;
        if (encrypted)
            return TLS_PEM_ENCRYPTED;
        /* RFC 1421 headers, as written for encrypted traditional keys. */
        const uint8_t *body = p, *stop = find(p, end, "-----END ");
        if (!stop)
            return TLS_PEM_BAD;
        for (const uint8_t *line = body; line < stop;) {
            const uint8_t *next = line;
            while (next < stop && *next != '\n')
                ++next;
            if (memchr(line, ':', (size_t)(next - line))) {
                if (find(line, next, "ENCRYPTED"))
                    return TLS_PEM_ENCRYPTED;
                body = next;
            }
            line = next + 1;
        }
        uint32_t bits = 0;
        unsigned count = 0, pad = 0;
        size_t out = 0;
        for (const uint8_t *q = body; q < stop; ++q) {
            unsigned c = *q;
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                continue;
            int v = sextet(c);
            if (c == '=' && count % 4 >= 2) {
                ++pad;
                v = 0;
            } else if (v < 0 || pad) {
                return TLS_PEM_BAD;
            }
            bits = bits << 6 | (uint32_t)v;
            if (++count % 4 == 0) {
                uint8_t bytes[3] = {(uint8_t)(bits >> 16), (uint8_t)(bits >> 8), (uint8_t)bits};
                memcpy(text + out, bytes, 3 - pad);
                out += 3 - pad;
                bits = 0;
            }
        }
        if (count % 4 || !out || out > INT32_MAX)
            return TLS_PEM_BAD;
        return (int)out;
    }
    return TLS_PEM_NONE;
}

/* A positive INTEGER without its sign byte. */
static bool positive(span_t *s, span_t *v)
{
    if (!take(s, 2, v) || !v->n || (v->p[0] & 128) || (v->n > 1 && !v->p[0] && !(v->p[1] & 128)))
        return false;
    if (!v->p[0] && v->n > 1) {
        v->p++;
        v->n--;
    }
    return !(v->n == 1 && !v->p[0]);
}

static bool small(span_t s, unsigned value)
{
    return s.n == 1 && s.p[0] == value;
}

static int rsa_private(span_t s, tls_private_t *key)
{
    span_t seq, version, f[8];
    if (!inside(s, 0x30, &seq) || !take(&seq, 2, &version) || !small(version, 0))
        return TLS_PEM_BAD;
    for (unsigned i = 0; i < 8; ++i)
        if (!positive(&seq, &f[i]))
            return TLS_PEM_BAD;
    if (seq.n)
        return TLS_PEM_BAD;
    size_t n = f[0].n, half = n / 2;
    uint32_t e = 0;
    if (n < TLS_RSA_MIN || n > TLS_RSA_BYTES || n % 8 || !(f[0].p[0] & 128) || f[1].n > 4)
        return TLS_PEM_BAD;
    for (size_t i = 0; i < f[1].n; ++i)
        e = e << 8 | f[1].p[i];
    if (e < 3 || !(e & 1) || f[3].n != half || f[4].n != half || !(f[3].p[0] & 128) ||
        !(f[4].p[0] & 128) || f[5].n > half || f[6].n > half || f[7].n > half)
        return TLS_PEM_BAD;
    key->type = TLS_KEY_RSA;
    key->rsa = (tls_rsa_private_t){f[0].p, f[3].p, f[4].p, f[5].p, f[6].p, f[7].p, (uint16_t)n,
                                   (uint16_t)half, (uint16_t)f[5].n, (uint16_t)f[6].n, (uint16_t)f[7].n, e};
    return 0;
}

static int ec_private(span_t s, bool named, tls_private_t *key)
{
    span_t seq, version, d, field, value;
    if (!inside(s, 0x30, &seq) || !take(&seq, 2, &version) || !small(version, 1) || !take(&seq, 4, &d) ||
        d.n != 32 || !ec_scalar_ok(&ec_p256, d.p))
        return TLS_PEM_BAD;
    key->type = TLS_KEY_P256;
    key->d = d.p;
    key->point = NULL;
    if (take(&seq, 0xa0, &field)) {
        if (!inside(field, 6, &value) || !same(value, P256, sizeof P256))
            return TLS_PEM_BAD;
        named = true;
    }
    if (take(&seq, 0xa1, &field)) {
        if (!inside(field, 3, &value) || value.n != 66 || value.p[0] || value.p[1] != 4)
            return TLS_PEM_BAD;
        key->point = value.p + 1;
    }
    return named && !seq.n ? 0 : TLS_PEM_BAD;
}

int tls_private_read(const uint8_t *der, size_t size, tls_private_t *key)
{
    span_t s = {der, size}, seq, first, alg, oid, inner;
    memset(key, 0, sizeof *key);
    if (!inside(s, 0x30, &seq))
        return TLS_PEM_BAD;
    span_t peek = seq;
    unsigned tag;
    if (!any(&peek, &tag, &first, NULL))
        return TLS_PEM_BAD;
    if (tag == 0x30)
        return TLS_PEM_ENCRYPTED; /* EncryptedPrivateKeyInfo starts with its algorithm */
    if (small(first, 0) && peek.n && peek.p[0] == 0x30) {
        /* PKCS#8: version, algorithm, the key in an OCTET STRING. */
        span_t null;
        if (!take(&seq, 2, &first) || !take(&seq, 0x30, &alg) || !take(&alg, 6, &oid) ||
            !take(&seq, 4, &inner))
            return TLS_PEM_BAD;
        if (same(oid, "\x2a\x86\x48\x86\xf7\x0d\x01\x01\x01", 9))
            return (!alg.n || (take(&alg, 5, &null) && !null.n && !alg.n)) ? rsa_private(inner, key) : TLS_PEM_BAD;
        span_t curve;
        if (!same(oid, EC_KEY, sizeof EC_KEY) || !inside(alg, 6, &curve) || !same(curve, P256, sizeof P256))
            return TLS_PEM_BAD;
        return ec_private(inner, true, key);
    }
    return small(first, 1) ? ec_private(s, false, key) : rsa_private(s, key);
}

bool tls_private_matches(const tls_private_t *key, const uint8_t *cert, size_t cert_size)
{
    cert_t c;
    tls_public_t pub;
    if (!parse(cert, cert_size, &c) || !usable_key(&c, &pub) || pub.type != key->type)
        return false;
    if (key->type == TLS_KEY_RSA)
        return pub.size == key->rsa.n_size && !memcmp(pub.data, key->rsa.n, pub.size) && pub.e == key->rsa.e;
    return !key->point || !memcmp(pub.data, key->point, 65);
}

bool tls_cert_key(const uint8_t *cert, size_t size, tls_public_t *key)
{
    cert_t c;
    return parse(cert, size, &c) && usable_key(&c, key);
}

/* ECDSA P-256 signing helpers for CertificateVerify. */
bool tls_ecdsa_nonce(const uint8_t seed[32], const uint8_t d[32], const uint8_t *hash, size_t hash_size,
                     uint8_t k[32])
{
    for (uint8_t counter = 0; counter <= 8; ++counter) {
        tls_hmac_t h;
        tls_hmac_begin(&h, 32, seed, 32);
        tls_hmac_add(&h, "ecdsa", 5);
        tls_hmac_add(&h, d, 32);
        tls_hmac_add(&h, hash, hash_size);
        tls_hmac_add(&h, &counter, 1);
        tls_hmac_end(&h, k);
        vault_wipe(&h, sizeof h);
        if (ec_scalar_ok(&ec_p256, k))
            return true;
    }
    vault_wipe(k, 32);
    return false;
}

unsigned tls_ecdsa_der(const uint8_t r[32], const uint8_t s[32], uint8_t *out)
{
    unsigned n = 2;
    const uint8_t *parts[2] = {r, s};
    for (unsigned i = 0; i < 2; ++i) {
        const uint8_t *v = parts[i];
        unsigned skip = 0;
        while (skip < 31 && !v[skip])
            ++skip;
        unsigned size = 32 - skip, pad = v[skip] >> 7;
        out[n] = 2;
        out[n + 1] = (uint8_t)(size + pad);
        out[n + 2] = 0;
        memcpy(out + n + 2 + pad, v + skip, size);
        n += 2 + pad + size;
    }
    out[0] = 0x30;
    out[1] = (uint8_t)(n - 2);
    return n;
}
