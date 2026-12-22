/* EAPOL-Key frames, IEEE 802.11-2020 12.7.2. Offsets from the start of
 * the EAPOL header:
 *   0 version, 1 type (3), 2 body length
 *   4 descriptor type (2), 5 key information, 7 key length,
 *   9 replay counter, 17 nonce, 49 IV, 65 RSC, 73 reserved,
 *   81 MIC, 97 key data length, 99 key data. */
#include "eapol.h"
#include "frame.h"
#include "wpa3.h"
#include <string.h>

enum { INFO = 5, LENGTH = 7, REPLAY = 9, NONCE = 17, RSC = 65, MIC = 81, DATA_SIZE = 97, DATA = 99 };

static unsigned be16(const uint8_t *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

static void put_be16(uint8_t *p, unsigned v)
{
    p[0] = v >> 8;
    p[1] = v;
}

static const uint8_t *lesser(const uint8_t *a, const uint8_t *b, unsigned size)
{
    return memcmp(a, b, size) < 0 ? a : b;
}

static void parties(const uint8_t aa[6], const uint8_t spa[6], const uint8_t anonce[32],
                    const uint8_t snonce[32], uint8_t data[76])
{
    const uint8_t *low = lesser(aa, spa, 6);
    memcpy(data, low, 6);
    memcpy(data + 6, low == aa ? spa : aa, 6);
    low = lesser(anonce, snonce, 32);
    memcpy(data + 12, low, 32);
    memcpy(data + 44, low == anonce ? snonce : anonce, 32);
}

static const char expansion[] = "Pairwise key expansion";

void wifi_ptk(const uint8_t pmk[32], const uint8_t aa[6], const uint8_t spa[6],
              const uint8_t anonce[32], const uint8_t snonce[32], uint8_t ptk[48])
{
    uint8_t data[76];
    parties(aa, spa, anonce, snonce, data);
    wifi_prf(pmk, 32, expansion, data, sizeof data, ptk, 48);
    wifi_wipe(data, sizeof data);
}

static void derive(wifi_supplicant_t *s)
{
    if (!s->sae) {
        wifi_ptk(s->pmk, s->aa, s->spa, s->anonce, s->snonce, s->tptk);
        return;
    }
    uint8_t data[76];
    parties(s->aa, s->spa, s->anonce, s->snonce, data);
    wifi_kdf(s->pmk, expansion, data, sizeof data, s->tptk, 48);
    wifi_wipe(data, sizeof data);
}

void wifi_supplicant_begin(wifi_supplicant_t *s, const uint8_t pmk[32], const uint8_t aa[6],
                           const uint8_t spa[6], const uint8_t *ap_rsn, unsigned ap_rsn_size,
                           const uint8_t snonce[32])
{
    wifi_wipe(s, sizeof *s);
    memcpy(s->pmk, pmk, 32);
    memcpy(s->aa, aa, 6);
    memcpy(s->spa, spa, 6);
    memcpy(s->snonce, snonce, 32);
    if (ap_rsn && ap_rsn_size <= WIFI_RSN_MAX) {
        memcpy(s->ap_rsn, ap_rsn, ap_rsn_size);
        s->ap_rsn_size = ap_rsn_size;
    }
}

bool wifi_supplicant_sae(wifi_supplicant_t *s, const uint8_t pmkid[16], bool h2e,
                         const uint8_t *rsnx, unsigned rsnx_size)
{
    if (!s->ap_rsn_size || s->ap_rsn_size + rsnx_size > WIFI_RSN_MAX)
        return false;
    if (rsnx_size)
        memcpy(s->ap_rsn + s->ap_rsn_size, rsnx, rsnx_size);
    s->ap_rsnx_size = rsnx_size;
    memcpy(s->pmkid, pmkid, 16);
    s->sae = true;
    s->h2e = h2e;
    return true;
}

/* Key descriptor version: which MIC and key wrap (12.7.2). */
static unsigned version(const wifi_supplicant_t *s)
{
    return s->sae ? 0 : 2;
}

static void mic(bool sae, const uint8_t kck[16], const uint8_t *frame, unsigned size, uint8_t out[16])
{
    static const uint8_t zero[16];
    if (sae) {
        wifi_cmac_t c;
        wifi_cmac_begin(&c, kck);
        wifi_cmac_add(&c, frame, MIC);
        wifi_cmac_add(&c, zero, 16);
        wifi_cmac_add(&c, frame + MIC + 16, size - MIC - 16);
        wifi_cmac_end(&c, out);
        return;
    }
    uint8_t digest[20];
    wifi_hmac_t h;
    wifi_hmac_begin(&h, kck, 16);
    wifi_hmac_add(&h, frame, MIC);
    wifi_hmac_add(&h, zero, 16);
    wifi_hmac_add(&h, frame + MIC + 16, size - MIC - 16);
    wifi_hmac_end(&h, digest);
    memcpy(out, digest, 16);
    wifi_wipe(digest, sizeof digest);
}

static bool verify(bool sae, const uint8_t kck[16], const uint8_t *frame, unsigned size)
{
    uint8_t want[16];
    mic(sae, kck, frame, size, want);
    bool ok = wifi_equal(want, frame + MIC, 16);
    wifi_wipe(want, sizeof want);
    return ok;
}

static unsigned reply(const wifi_supplicant_t *s, const uint8_t *kck, const uint8_t *in, unsigned info,
                      const uint8_t *nonce, const uint8_t *data, unsigned data_size, uint8_t *out,
                      unsigned room)
{
    unsigned size = DATA + data_size;
    if (room < size)
        return 0;
    memset(out, 0, DATA);
    out[0] = s->version;
    out[1] = 3;
    put_be16(out + 2, size - WIFI_EAPOL_HEADER);
    out[4] = 2;
    put_be16(out + INFO, info | version(s));
    memcpy(out + REPLAY, in + REPLAY, 8);
    if (nonce)
        memcpy(out + NONCE, nonce, 32);
    put_be16(out + DATA_SIZE, data_size);
    /* Message 4 and group message 2 have no key data and pass NULL. */
    if (data_size)
        memcpy(out + DATA, data, data_size);
    mic(s->sae, kck, out, size, out + MIC);
    return size;
}

/* What messages 3 and group 1 carry. Pointers go into the key data. */
typedef struct {
    const uint8_t *rsn, *rsnx, *gtk, *igtk;
    unsigned rsn_size, rsnx_size;
} key_data_t;

/* Key data elements and KDEs (12.7.2, table 12-9). Finds the RSN elements,
 * the GTK and the IGTK. Padding starts with 0xdd and zeros. */
static bool key_data(const uint8_t *p, unsigned size, bool sae, key_data_t *d)
{
    const uint8_t *end = p + size;
    memset(d, 0, sizeof *d);
    while (end - p >= 2) {
        unsigned id = p[0], len = p[1];
        if (id == 0xdd && len == 0)
            break;
        if ((unsigned)(end - p - 2) < len)
            return false;
        if (id == 48 && !d->rsn) {
            d->rsn = p;
            d->rsn_size = len + 2;
        } else if (id == 244 && !d->rsnx) {
            d->rsnx = p;
            d->rsnx_size = len + 2;
        } else if (id == 0xdd && len >= 4 && !memcmp(p + 2, "\x00\x0f\xac\x01", 4)) {
            /* Key ID and Tx bits, reserved, then a CCMP key. */
            if (d->gtk || len != 6 + 16)
                return false;
            d->gtk = p + 6;
        } else if (sae && id == 0xdd && len >= 4 && !memcmp(p + 2, "\x00\x0f\xac\x09", 4)) {
            /* Key ID (2), IPN (6), then a BIP-CMAC-128 key. */
            if (d->igtk || len != 4 + 24 || (p[6] != 4 && p[6] != 5) || p[7])
                return false;
            d->igtk = p + 6;
        }
        p += 2 + len;
    }
    if (p < end && *p++ != 0xdd)
        return false;
    while (p < end)
        if (*p++)
            return false;
    return true;
}

static void take_gtk(wifi_supplicant_t *s, const uint8_t *kde, const uint8_t *in)
{
    s->gtk_id = kde[0] & 3;
    memcpy(s->gtk, kde + 2, 16);
    memcpy(s->gtk_rsc, in + RSC, 6);
    s->gtk_valid = true;
}

/* The same IGTK again keeps its packet number: with an older one, old
 * frames could be replayed. */
static void take_igtk(wifi_supplicant_t *s, const uint8_t *kde)
{
    if (!s->sae || !kde ||
        (s->igtk_valid && s->igtk_id == kde[0] && wifi_equal(s->igtk, kde + 8, 16)))
        return;
    s->igtk_id = kde[0];
    s->ipn = 0;
    for (unsigned i = 0; i < 6; ++i)
        s->ipn |= (uint64_t)kde[2 + i] << 8 * i;
    memcpy(s->igtk, kde + 8, 16);
    s->igtk_valid = true;
}

/* Message 3 must repeat what the beacon said. */
static bool as_announced(const wifi_supplicant_t *s, const key_data_t *d)
{
    if (!d->rsn || d->rsn_size != s->ap_rsn_size || memcmp(d->rsn, s->ap_rsn, d->rsn_size))
        return false;
    return !s->sae || (d->rsnx_size == s->ap_rsnx_size &&
                       (!d->rsnx || !memcmp(d->rsnx, s->ap_rsn + s->ap_rsn_size, d->rsnx_size)));
}

wifi_eapol_result_t wifi_eapol_input(wifi_supplicant_t *s, const uint8_t *in, unsigned size,
                                     uint8_t *out, unsigned room, unsigned *out_size)
{
    *out_size = 0;
    if (size < DATA || in[1] != 3 || in[4] != 2)
        return WIFI_EAPOL_IGNORED;
    unsigned body = be16(in + 2);
    if (body < DATA - WIFI_EAPOL_HEADER || body > size - WIFI_EAPOL_HEADER)
        return WIFI_EAPOL_IGNORED;
    size = WIFI_EAPOL_HEADER + body;
    unsigned info = be16(in + INFO), data_size = be16(in + DATA_SIZE);
    if (data_size > size - DATA || (info & WIFI_KEY_VERSION) != version(s) ||
        (info & (WIFI_KEY_REQUEST | WIFI_KEY_ERROR)) || !(info & WIFI_KEY_ACK))
        return WIFI_EAPOL_IGNORED;
    uint64_t replay = 0;
    for (unsigned i = 0; i < 8; ++i)
        replay = replay << 8 | in[REPLAY + i];
    if (s->replay_valid && replay <= s->replay)
        return WIFI_EAPOL_IGNORED;
    const uint8_t *data = in + DATA;
    uint8_t plain[WIFI_KEY_DATA_MAX];
    unsigned pairwise = info & (WIFI_KEY_PAIRWISE | WIFI_KEY_INSTALL | WIFI_KEY_MIC |
                                WIFI_KEY_SECURE | WIFI_KEY_ENCRYPTED);

    if ((pairwise & ~WIFI_KEY_SECURE) == WIFI_KEY_PAIRWISE) {
        /* Message 1 has no MIC. It may only change the temporary PTK;
         * the replay counter and the PTK in use stay as they are. */
        memcpy(s->anonce, in + NONCE, 32);
        s->anonce_valid = true;
        s->version = in[0];
        derive(s);
        /* Message 2 repeats our elements of the association request. */
        uint8_t ours[WIFI_SAE_ELEMENTS];
        unsigned ours_size = s->sae ? wifi_sae_elements(ours, s->pmkid, s->h2e) : 0;
        *out_size = reply(s, s->tptk, in, WIFI_KEY_PAIRWISE | WIFI_KEY_MIC, s->snonce,
                          s->sae ? ours : wifi_rsn_element,
                          s->sae ? ours_size : sizeof wifi_rsn_element, out, room);
        return *out_size ? WIFI_EAPOL_REPLY : WIFI_EAPOL_IGNORED;
    }

    if (pairwise == (WIFI_KEY_PAIRWISE | WIFI_KEY_INSTALL | WIFI_KEY_MIC | WIFI_KEY_SECURE |
                     WIFI_KEY_ENCRYPTED)) {
        /* Message 3. */
        if (!s->anonce_valid || memcmp(in + NONCE, s->anonce, 32) || !verify(s->sae, s->tptk, in, size))
            return WIFI_EAPOL_IGNORED;
        if (data_size < 24 || data_size % 8 || data_size - 8 > sizeof plain ||
            !wifi_unwrap(s->tptk + 16, data, data_size, plain))
            return WIFI_EAPOL_IGNORED;
        key_data_t d;
        /* Without an IGTK, group management frames could not be checked. */
        if (!key_data(plain, data_size - 8, s->sae, &d) || !d.gtk || (s->sae && !d.igtk)) {
            wifi_wipe(plain, sizeof plain);
            return WIFI_EAPOL_IGNORED;
        }
        bool again = s->installed && wifi_equal(s->ptk + 32, s->tptk + 32, 16);
        s->replay = replay;
        s->replay_valid = true;
        memcpy(s->ptk, s->tptk, sizeof s->ptk);
        if (!as_announced(s, &d)) {
            wifi_wipe(plain, sizeof plain);
            return WIFI_EAPOL_MISMATCH;
        }
        if (!again) {
            take_gtk(s, d.gtk, in);
            take_igtk(s, d.igtk);
        }
        wifi_wipe(plain, sizeof plain);
        *out_size = reply(s, s->ptk, in, WIFI_KEY_PAIRWISE | WIFI_KEY_MIC | WIFI_KEY_SECURE, NULL,
                          NULL, 0, out, room);
        if (!*out_size)
            return WIFI_EAPOL_IGNORED;
        if (again)
            return WIFI_EAPOL_AGAIN;
        s->installed = true;
        return WIFI_EAPOL_PAIRWISE;
    }

    if (pairwise == (WIFI_KEY_MIC | WIFI_KEY_SECURE | WIFI_KEY_ENCRYPTED)) {
        /* Group message 1. */
        if (!s->installed || !verify(s->sae, s->ptk, in, size))
            return WIFI_EAPOL_IGNORED;
        if (data_size < 24 || data_size % 8 || data_size - 8 > sizeof plain ||
            !wifi_unwrap(s->ptk + 16, data, data_size, plain))
            return WIFI_EAPOL_IGNORED;
        key_data_t d;
        if (!key_data(plain, data_size - 8, s->sae, &d) || !d.gtk) {
            wifi_wipe(plain, sizeof plain);
            return WIFI_EAPOL_IGNORED;
        }
        s->replay = replay;
        s->replay_valid = true;
        bool same = s->gtk_valid && s->gtk_id == (d.gtk[0] & 3) &&
                    wifi_equal(s->gtk, d.gtk + 2, sizeof s->gtk);
        /* The same GTK again keeps the RSC it was installed with. */
        if (!same)
            take_gtk(s, d.gtk, in);
        take_igtk(s, d.igtk);
        wifi_wipe(plain, sizeof plain);
        *out_size = reply(s, s->ptk, in, WIFI_KEY_MIC | WIFI_KEY_SECURE, NULL, NULL, 0, out, room);
        if (!*out_size)
            return WIFI_EAPOL_IGNORED;
        return same ? WIFI_EAPOL_AGAIN : WIFI_EAPOL_GROUP;
    }
    return WIFI_EAPOL_IGNORED;
}
