/* Fixed-size encrypted records. Only the format, salt and nonce are public.
 * An interrupted replacement leaves the previous file available. */
#include "../common/scene_side.h"
#include "otp.h"
enum { LOCK, REPEAT, DERIVE, LIST, DETAIL, FORM, REMOVE, BLOCKED };
enum { BG = 0x480d20, LIGHT = 0xffe1db, PEACH = 0xffae9b, MUTED = 0xe3a9b0, MAX = 32 };
#define VAULT    "/passwords/vault.bin"
#define PREVIOUS "/passwords/vault.bak"
#define NEXT     "/passwords/vault.tmp"
typedef struct {
    char name[48], login[80], pass[97], seed[105];
} account_t;
typedef struct {
    uint8_t count;
    account_t entries[MAX];
} secret_t;
typedef struct {
    uint8_t magic[4], salt[16], nonce[12], data[sizeof(secret_t) + 16];
} disk_t;
_Static_assert(sizeof(secret_t) < OS_VAULT_LIMIT, "vault size");
typedef struct {
    int screen, total, row, at, part, left;
    bool creating, revealed;
    int64_t lock_at, hide_at;
    const char *error;
    char pass[97], repeat[97], query[48];
    uint8_t key[32], matches[MAX];
    account_t draft;
    secret_t secret;
    disk_t file;
} vault_t;
static void block(vault_t *v, const char *reason)
{
    erase(v, sizeof *v);
    v->screen = BLOCKED;
    v->error = reason;
    os_typing(false);
}
static const char *card_error(void)
{
    return os_error() == OS_NO_CARD ? T(NO_CARD) : T(CARD);
}
static void lock(vault_t *v, int64_t now)
{
    erase(v, sizeof *v);
    v->lock_at = now + 60000000;
    os_typing(true);
    if (!os_make_folder("/passwords") && os_error() != OS_EXISTS) {
        block(v, card_error());
        return;
    }
    os_entry_t e;
    if (!os_look(VAULT, &e)) {
        if (os_error() != OS_NOT_FOUND) {
            block(v, card_error());
            return;
        }
        if (os_look(PREVIOUS, &e)) {
            if (!os_rename(PREVIOUS, VAULT)) {
                block(v, card_error());
                return;
            }
        } else if (os_error() == OS_NOT_FOUND) {
            if (os_look(NEXT, &e) || os_error() != OS_NOT_FOUND) {
                block(v, card_error());
                return;
            }
            v->creating = true;
            return;
        } else {
            block(v, card_error());
            return;
        }
    }
    if (e.size != sizeof v->file) {
        block(v, T(DAMAGED));
        return;
    }
    os_file_t *f = os_open(VAULT, OS_READ);
    if (!f) {
        block(v, card_error());
        return;
    }
    size_t read = os_read(f, &v->file, sizeof v->file);
    if (!os_close(f) || read != sizeof v->file || memcmp(v->file.magic, "SV01", 4))
        block(v, T(DAMAGED));
}
static void open_app(void *app, int64_t now)
{
    lock(app, now);
}
static void close_app(void *app)
{
    erase(app, sizeof(vault_t));
    os_typing(false);
}
static bool absent(const char *path)
{
    os_entry_t e;
    return !os_look(path, &e) && os_error() == OS_NOT_FOUND;
}
static bool store(vault_t *v)
{
    /* Detect a card swap or a concurrent change before overwriting anything. */
    if (v->creating) {
        if (!absent(VAULT))
            return false;
        memcpy(v->file.magic, "SV01", 4);
    } else {
        uint8_t old[32];
        os_file_t *f = os_open(VAULT, OS_READ);
        if (!f)
            return false;
        size_t read = os_read(f, old, sizeof old);
        if (!os_close(f) || read != sizeof old || memcmp(old, &v->file, sizeof old))
            return false;
    }
    if (!os_entropy(v->file.nonce, 12) ||
        !os_seal(v->key, v->file.nonce, (const uint8_t *)&v->secret, sizeof v->secret,
                 v->file.data))
        return false;
    if (!absent(NEXT))
        return false;
    os_file_t *out = os_open(NEXT, OS_WRITE);
    if (!out)
        return false;
    bool ok = os_write(out, &v->file, sizeof v->file);
    if (!os_close(out) || !ok) {
        os_remove(NEXT);
        return false;
    }
    if (!v->creating) {
        if (!absent(PREVIOUS)) {
            os_remove(NEXT);
            return false;
        }
        if (!os_rename(VAULT, PREVIOUS)) {
            os_remove(NEXT);
            return false;
        }
    }
    if (!os_rename(NEXT, VAULT)) {
        if (!v->creating)
            os_rename(PREVIOUS, VAULT);
        os_remove(NEXT);
        return false;
    }
    if (!v->creating)
        os_remove(PREVIOUS);
    v->creating = false;
    return true;
}
static void filter(vault_t *v)
{
    v->row = 0;
    v->total = 0;
    for (int i = 0; i < v->secret.count; i++) {
        account_t *e = &v->secret.entries[i];
        if (contains(e->name, v->query) || contains(e->login, v->query))
            v->matches[v->total++] = i;
    }
}
static void listing(vault_t *v)
{
    v->screen = LIST;
    v->revealed = false;
    v->left = 0;
    erase(&v->draft, sizeof v->draft);
    os_typing(true);
    filter(v);
}
static void begin(vault_t *v)
{
    if ((v->creating && !os_entropy(v->file.salt, 16)) || !os_derive(v->pass, v->file.salt)) {
        block(v, T(FAILED));
        return;
    }
    erase(v->pass, sizeof v->pass);
    erase(v->repeat, sizeof v->repeat);
    v->screen = DERIVE;
    os_typing(false);
}
static void unlock(vault_t *v, int64_t now)
{
    int status = os_derived(v->key);
    if (!status)
        return;
    if (status < 0) {
        block(v, T(FAILED));
        return;
    }
    v->lock_at = now + 60000000;
    if (v->creating) {
        if (!store(v)) {
            block(v, T(FAIL_WRITE));
            return;
        }
    } else if (!os_unseal(v->key, v->file.nonce, v->file.data, sizeof v->secret,
                          (uint8_t *)&v->secret) ||
               v->secret.count > MAX) {
        lock(v, now);
        v->error = T(BAD);
        return;
    }
    for (int i = 0; i < v->secret.count; i++) {
        account_t *a = v->secret.entries + i;
        a->name[47] = a->login[79] = a->pass[96] = a->seed[104] = 0;
    }
    listing(v);
}
static char *input(vault_t *v, size_t *room)
{
    account_t *a = &v->draft;
    if (v->part == 0) {
        *room = sizeof a->name;
        return a->name;
    }
    if (v->part == 1) {
        *room = sizeof a->login;
        return a->login;
    }
    if (v->part == 2) {
        *room = sizeof a->pass;
        return a->pass;
    }
    *room = sizeof a->seed;
    return a->seed;
}
static void commit(vault_t *v)
{
    if (!store(v)) {
        block(v, T(FAIL_WRITE));
        return;
    }
    erase(v->query, sizeof v->query);
    listing(v);
}
static void submit(vault_t *v)
{
    if (!*v->draft.name || (!*v->draft.pass && !*v->draft.seed)) {
        v->error = T(REQUIRED);
        return;
    }
    uint8_t key[64];
    bool good = !*v->draft.seed || decode_secret(v->draft.seed, key) > 0;
    erase(key, sizeof key);
    if (!good) {
        v->error = T(INVALID);
        return;
    }
    if (v->at == v->secret.count)
        v->secret.count++;
    v->secret.entries[v->at] = v->draft;
    commit(v);
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    vault_t *v = app;
    if (k->kind == OS_RELEASE)
        return true;
    int c = lower(k->code);
    if (v->screen == DERIVE)
        return c != OS_KEY_ESC;
    if (v->screen == BLOCKED) {
        if (c == 'r')
            lock(v, now);
        return c != OS_KEY_ESC;
    }
    if (k->kind == OS_REPEAT && (c == OS_KEY_ENTER || c == OS_KEY_ESC || c == OS_KEY_DELETE))
        return true;
    if (now >= v->lock_at) {
        lock(v, now);
        return true;
    }
    v->lock_at = now + 60000000;
    v->error = NULL;
    if (c == OS_KEY_ESC) {
        if (v->screen == LOCK)
            return false;
        if (v->screen == DETAIL || v->screen == FORM || v->screen == REMOVE)
            listing(v);
        else
            lock(v, now);
        return true;
    }
    if (v->screen == LOCK || v->screen == REPEAT) {
        char *p = v->screen == LOCK ? v->pass : v->repeat;
        if (c == OS_KEY_ENTER) {
            int count = 0;
            for (const char *q = p; *q; q = next_char(q))
                count++;
            if (count < 12) {
                v->error = T(REQUIRE);
                return true;
            }
            if (v->screen == REPEAT && strcmp(v->pass, v->repeat)) {
                lock(v, now);
                v->error = T(MISMATCH);
            } else if (v->creating && v->screen == LOCK)
                v->screen = REPEAT;
            else
                begin(v);
        } else
            edit(p, sizeof v->pass, k, false);
    } else if (v->screen == LIST) {
        if ((c == 'n' && (k->held & OS_CTRL)) || (c == OS_KEY_ENTER && !v->secret.count)) {
            if (v->secret.count == MAX)
                v->error = T(FULL);
            else {
                v->screen = FORM;
                v->part = 0;
                v->at = v->secret.count;
            }
        } else if (arrow(c))
            v->row = step(v->row, arrow(c), v->total);
        else if (c == OS_KEY_ENTER && v->total) {
            v->at = v->matches[v->row];
            v->screen = DETAIL;
            os_typing(false);
        } else if (edit(v->query, sizeof v->query, k, false))
            filter(v);
    } else if (v->screen == FORM) {
        size_t room;
        char *p = input(v, &room);
        if (c == OS_KEY_TAB)
            v->part = step(v->part, k->held & OS_SHIFT ? -1 : 1, 4);
        else if (c == OS_KEY_ENTER) {
            if (v->part < 3)
                v->part++;
            else
                submit(v);
        } else if (c == OS_KEY_DELETE)
            erase(p, room);
        else
            edit(p, room, k, false);
    } else if (v->screen == REMOVE) {
        if (c == OS_KEY_ENTER) {
            account_t *items = v->secret.entries;
            v->secret.count--;
            memmove(&items[v->at], &items[v->at + 1], (v->secret.count - v->at) * sizeof *items);
            erase(&items[v->secret.count], sizeof *items);
            commit(v);
        }
    } else {
        account_t *a = v->secret.entries + v->at;
        if (c == 'e') {
            v->screen = FORM;
            v->part = 0;
            v->draft = *a;
            os_typing(true);
        } else if (c == OS_KEY_DELETE)
            v->screen = REMOVE;
        else if ((c == ' ' || c == OS_KEY_ENTER) && k->kind == OS_PRESS) {
            if (!*a->pass) {
                v->screen = FORM;
                v->part = 0;
                v->draft = *a;
                os_typing(true);
            } else {
                v->revealed = !v->revealed;
                v->hide_at = now + 8000000;
                v->left = 0;
            }
        } else if (arrow(c) && v->revealed) {
            if (arrow(c) > 0 && a->pass[v->left])
                v->left = (int)(next_char(a->pass + v->left) - a->pass);
            else if (arrow(c) < 0)
                while (v->left > 0 && ((unsigned char)a->pass[--v->left] & 0xc0) == 0x80) {
                }
        }
    }
    return true;
}
static void field_view(gfx_surface_t *s, const char *p, bool mask)
{
    box(s, 8, 46, 224, 36, 10, LIGHT);
    if (!mask) {
        field(s, 16, 69, p, 208, BG, true);
        return;
    }
    int x = 22;
    while (*p && x < 215) {
        circle(s, x, 64, 3, BG);
        x += 11;
        p = next_char(p);
    }
    fill(s, x, 54, 2, 20, BG);
}
static void detail(vault_t *v, gfx_surface_t *s, int64_t now)
{
    account_t *a = v->secret.entries + v->at;
    if (now >= v->hide_at)
        v->revealed = false;
    L(12, 24, a->name, Title, LIGHT);
    L(12, 42, a->login, Small, MUTED);
    if (v->revealed)
        L(12, 78, a->pass + v->left, Mono, LIGHT);
    else if (*a->seed) {
        os_time_t t;
        int64_t utc = os_time(&t) ? epoch(&t) : -1;
        int code = totp(a->seed, utc);
        if (code < 0)
            C(120, 79, T(CLOCK), Medium, PEACH);
        else {
            char b[20];
            snprintf(b, sizeof b, "%03d %03d", code / 1000, code % 1000);
            gfx_number(s, FX(11), FX(91), b,
                       &(gfx_number_style_t){FX(44), GFX_LEFT, false, ink(PEACH)});
            erase(b, sizeof b);
            ring(s, 213, 76, 11, 4, 0x84454c);
            gfx_arc(s, FX(213), FX(76), FX(11), FX(4), -16384, (int)(65536 * (30 - utc % 30) / 30),
                    ink(PEACH));
        }
    } else
        for (int i = 0; i < 10; i++)
            circle(s, 28 + 14 * i, 73, 3, PEACH);
    box(s, 8, 102, 224, 26, 10, LIGHT);
    fit(20, 120, !*a->pass ? T(EDIT) : v->revealed ? T(HIDE) : T(SHOW), RowB, BG, 158);
    R(220, 120, "Enter", Caption, 0xa83246);
}
/* The padlock of the lock screen, 80 px high. */
static void padlock(gfx_surface_t *s, double x, double y, bool open)
{
    double left = x + 9, right = x + 51, top = y + 21 - (open ? 10 : 0);
    gfx_arc(s, FX(x + 30), FX(top), FX(21), FX(8), -16384, 32768, ink(PEACH));
    box(s, left - 4, top, 8, y + 44 - top, 0, PEACH);
    box(s, right - 4, top, 8, open ? 9 : y + 44 - top, 0, PEACH);
    box(s, x, y + 36, 60, 46, 10, PEACH);
    circle(s, x + 30, y + 55, 5, BG);
    line(s, x + 30, y + 57, x + 30, y + 67, 4, BG);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    vault_t *v = app;
    if (v->screen == DERIVE)
        unlock(v, now);
    if (v->screen != DERIVE && v->screen != BLOCKED && now >= v->lock_at)
        lock(v, now);
    clear(s, BG);
    if (v->screen == BLOCKED) {
        bool out = v->error == T(NO_CARD);
        L(12, 25, T(TITLE), Title, LIGHT);
        if (out)
            sd_card(s, 164, 40, 78, PEACH, BG);
        else
            padlock(s, 164, 36, false);
        beside(s, 12, 62, 142, v->error, out ? T(PUT_CARD) : T(RETRY), LIGHT, MUTED);
        return OS_NEVER;
    }
    if (v->screen == DERIVE) {
        L(12, 25, T(TITLE), Title, LIGHT);
        padlock(s, 164, 36, false);
        beside(s, 12, 62, 142, T(UNLOCKING), T(WAIT), LIGHT, MUTED);
        return now + 150000;
    }
    if (v->screen == LOCK || v->screen == REPEAT) {
        ring(s, 22, 18, 5, 2.4, PEACH);
        box(s, 14, 20, 16, 11, 3, PEACH);
        L(40, 28,
          v->screen == REPEAT ? T(AGAIN)
          : v->creating       ? T(CREATE)
                              : T(TITLE),
          Title, LIGHT);
        field_view(s, v->screen == LOCK ? v->pass : v->repeat, true);
        if (!v->error) {
            L(12, 105, v->creating ? T(REQUIRE) : T(LOCK), Small, LIGHT);
            L(12, 124, T(WARNING), Caption, MUTED);
        }
    } else if (v->screen == LIST) {
        field(s, 12, 26, *v->query ? v->query : T(SEARCH), 154, LIGHT, *v->query);
        if (v->total) {
            char b[24];
            snprintf(b, sizeof b, "%d / %d", v->row + 1, v->total);
            R(228, 26, b, Small, MUTED);
            int start = first_row(v->row, v->total, 2);
            for (int i = start; i < v->total && i < start + 2; i++) {
                account_t *a = &v->secret.entries[v->matches[i]];
                int y = 38 + 46 * (i - start);
                bool on = i == v->row;
                if (on)
                    box(s, 4, y, 232, 42, 10, LIGHT);
                L(14, y + 18, a->name, RowB, on ? BG : LIGHT);
                L(14, y + 34, a->login, Caption, on ? 0xa33046 : MUTED);
            }
        } else if (v->secret.count) {
            C(120, 80, T(EMPTY), Row, LIGHT);
        } else {
            padlock(s, 164, 42, true);
            beside(s, 12, 68, 142, T(NONE), T(ADD), LIGHT, MUTED);
        }
    } else if (v->screen == DETAIL)
        detail(v, s, now);
    else if (v->screen == REMOVE)
        message(s, BG, PEACH, T(REMOVE), T(YES));
    else {
        const char *labels[] = {T(NAME), T(LOGIN), T(PASS), T(SECRET)};
        L(12, 28, labels[v->part], Title, LIGHT);
        size_t room;
        field_view(s, input(v, &room), v->part >= 2);
        if (!v->error)
            L(12, 110, v->part == 3 ? T(SAVE) : T(NEXT), Small, LIGHT);
    }
    if (v->error) {
        fill(s, 0, 96, 240, 39, BG);
        C(120, 119, v->error, SmallB, PEACH);
    }
    return v->screen == DETAIL ? now + 250000 : v->lock_at;
}
const os_app_t app_passwords = {SUMIOS_API, sizeof(vault_t), open_app, close_app, key, draw};
