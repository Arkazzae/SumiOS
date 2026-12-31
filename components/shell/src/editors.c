/* What opens over a page: a password or the name of a network, the date and time, and the code for
 * pairing. The first start uses the same. */
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>

#include "ui/setup.h"

enum { HOUR, MINUTE, DAY, MONTH, YEAR, PARTS };
enum { JOIN_ASKED = 1, JOIN_FAILED = 2 };

_Static_assert(TEXT_MONTH_12 == TEXT_MONTH_1 + 11, "the months are in order in en.json");

static int month_days(int year, int month)
{
    return (int)(city_days(year, month + 1, 1) - city_days(year, month, 1));
}

void set_clock(shell_t *sh, int32_t local, int64_t now)
{
    int32_t utc = city_utc(sh->settings.city, local);
    sh->utc = utc * MINUTE_US - now;
    sh->clock_known = true;
    sh->ask_utc = (int64_t)utc * 60;
    ask(sh, LINK_CLOCK);
    redraw(sh);
}

static void join(shell_t *sh)
{
    sh->joining = JOIN_ASKED;
    ask(sh, LINK_JOIN);
}

void open_editor(shell_t *sh, int edit, int64_t now)
{
    sh->edit = (uint8_t)edit;
    sh->joining = 0;
    sh->pairing = false;
    sh->cursor = sh->field_len;
    if (edit == EDIT_PASSWORD && sh->unlocked)
        join(sh);
    if (edit == EDIT_CLOCK) {
        /* Noon on the first day the system can know, until the clock is known. */
        int32_t local = sh->clock_known ? local_minutes(sh, now) : 20454 * 1440 + 12 * 60;
        int32_t days = local / 1440, year = 1970 + days / 366, month = 1;
        while (city_days(year + 1, 1, 1) <= days)
            year++;
        while (month < 12 && city_days(year, month + 1, 1) <= days)
            month++;
        int16_t parts[PARTS] = {(int16_t)(local % 1440 / 60), (int16_t)(local % 60),
                                (int16_t)(days - city_days(year, month, 1) + 1), (int16_t)month,
                                (int16_t)year};
        memcpy(sh->clock, parts, sizeof parts);
        sh->part = sh->digits = 0;
        sh->touched = false;
    }
    redraw(sh);
}

/* The editor did its job. */
static void done(shell_t *sh)
{
    if (sh->screen == SHELL_SETUP) {
        setup_next(sh);
        return;
    }
    bool joined = sh->edit == EDIT_PASSWORD;
    sh->edit = EDIT_NONE;
    if (joined)
        page_back(sh);
    redraw(sh);
}

static void leave(shell_t *sh)
{
    if (sh->screen == SHELL_SETUP)
        setup_back(sh);
    sh->edit = EDIT_NONE;
    redraw(sh);
}

/* Characters before the cursor and after it, as UTF-8. */
static void field_key(shell_t *sh, os_key_t key)
{
    char c[3];
    size_t n = os_key_text(&key, c);
    int max = sh->edit == EDIT_NAME ? LINK_NAME_MAX : LINK_PASSWORD_MAX;
    char *at = sh->field + sh->cursor;
    switch (key.code) {
    case OS_KEY_LEFT:
        while (sh->cursor && (sh->field[--sh->cursor] & 0xc0) == 0x80)
            ;
        break;
    case OS_KEY_RIGHT:
        while (sh->cursor < sh->field_len && (sh->field[++sh->cursor] & 0xc0) == 0x80)
            ;
        break;
    case OS_KEY_BACKSPACE:
    case OS_KEY_DELETE: {
        int from = sh->cursor;
        while (from && (sh->field[--from] & 0xc0) == 0x80)
            ;
        memmove(sh->field + from, at, (size_t)(sh->field_len - sh->cursor));
        sh->field_len = (uint8_t)(sh->field_len - (sh->cursor - from));
        memset(sh->field + sh->field_len, 0, (size_t)(sh->cursor - from));
        sh->cursor = (uint8_t)from;
        break;
    }
    default:
        if (!n || sh->field_len + n > (size_t)max)
            return;
        memmove(at + n, at, (size_t)(sh->field_len - sh->cursor));
        memcpy(at, c, n);
        sh->field_len = (uint8_t)(sh->field_len + n);
        sh->cursor = (uint8_t)(sh->cursor + n);
    }
    redraw(sh);
}

static void text_key(shell_t *sh, os_key_t key)
{
    bool press = key.kind == OS_PRESS;
    if (key.code == OS_KEY_ESC && press) {
        if (sh->joining == JOIN_ASKED) {
            ask(sh, LINK_STOP);
            sh->joining = 0;
            redraw(sh);
        } else {
            leave(sh);
        }
    } else if (sh->joining == JOIN_ASKED) {
        return;
    } else if (key.code == OS_KEY_ENTER && press) {
        if (sh->edit == EDIT_PASSWORD) {
            join(sh);
        } else if (sh->field_len) {
            sh->network.len = sh->field_len;
            memcpy(sh->network.bytes, sh->field, sh->field_len);
            wipe(sh);
            sh->unlocked = false;
            open_editor(sh, EDIT_PASSWORD, 0);
        }
        redraw(sh);
    } else if (key.code != OS_KEY_ENTER && key.code != OS_KEY_ESC && !sh->unlocked) {
        field_key(sh, key);
    }
}

static void clock_key(shell_t *sh, os_key_t key, int64_t now)
{
    static const int16_t lo[PARTS] = {0, 0, 1, 1, 2026}, hi[PARTS] = {23, 59, 31, 12, 2099};
    int16_t *v = &sh->clock[sh->part];
    int top = sh->part == DAY ? month_days(sh->clock[YEAR], sh->clock[MONTH]) : hi[sh->part];
    bool press = key.kind == OS_PRESS;
    if (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT) {
        sh->part = (uint8_t)clamp(sh->part + (key.code == OS_KEY_LEFT ? -1 : 1), 0, PARTS - 1);
        sh->digits = 0;
    } else if (key.code == OS_KEY_UP || key.code == OS_KEY_DOWN) {
        int span = top - lo[sh->part] + 1;
        *v = (int16_t)(lo[sh->part] +
                       (*v - lo[sh->part] + (key.code == OS_KEY_UP ? 1 : span - 1)) % span);
        sh->digits = 0;
        sh->touched = true;
    } else if (key.code >= '0' && key.code <= '9') {
        /* Digits fill the part, and the next part follows when it is full. */
        *v = (int16_t)((sh->digits ? *v * 10 : 0) + key.code - '0');
        sh->touched = true;
        if (++sh->digits == (sh->part == YEAR ? 4 : 2)) {
            *v = (int16_t)clamp(*v, lo[sh->part], top);
            sh->part = (uint8_t)clamp(sh->part + 1, 0, PARTS - 1);
            sh->digits = 0;
        }
    } else if (key.code == OS_KEY_ENTER && press) {
        for (int i = 0; i < PARTS; i++)
            sh->clock[i] = (int16_t)clamp(sh->clock[i], lo[i], hi[i]);
        sh->clock[DAY] =
            (int16_t)clamp(sh->clock[DAY], 1, month_days(sh->clock[YEAR], sh->clock[MONTH]));
        /* Without a change an unknown clock stays unknown, so that the step can be skipped. */
        if (sh->touched || sh->clock_known)
            set_clock(sh,
                      city_days(sh->clock[YEAR], sh->clock[MONTH], sh->clock[DAY]) * 1440 +
                          sh->clock[HOUR] * 60 + sh->clock[MINUTE],
                      now);
        done(sh);
        return;
    } else if (key.code == OS_KEY_ESC && press) {
        leave(sh);
        return;
    } else {
        return;
    }
    if (sh->part != DAY && !sh->digits)
        sh->clock[DAY] =
            (int16_t)clamp(sh->clock[DAY], 1, month_days(sh->clock[YEAR], sh->clock[MONTH]));
    redraw(sh);
}

void editor_key(shell_t *sh, os_key_t key, int64_t now)
{
    switch (sh->edit) {
    case EDIT_PASSWORD:
    case EDIT_NAME:
        text_key(sh, key);
        break;
    case EDIT_CLOCK:
        clock_key(sh, key, now);
        break;
    case EDIT_PAIRING:
        if (key.code == OS_KEY_ESC && key.kind == OS_PRESS) {
            ask(sh, LINK_PAIR_STOP);
            leave(sh);
        }
        break;
    case EDIT_FACE:
        face_key(sh, key);
        break;
    case EDIT_PORTAL:
        /* The portal stays on behind the list. */
        if (key.code == OS_KEY_ESC && key.kind == OS_PRESS)
            leave(sh);
        break;
    case EDIT_DRIVE:
        drive_key(sh, key);
        break;
    case EDIT_GUEST: case EDIT_BOOT:
        guest_key(sh, key, now);
        break;
    }
}

void editor_link(shell_t *sh)
{
    const link_t *link = sh->config->link;
    if (sh->edit == EDIT_PASSWORD && sh->joining == JOIN_ASKED) {
        int connected = link->wifi.connected;
        if (link->wifi.state == LINK_ONLINE && connected >= 0 &&
            same_name(&link->wifi.known[connected], &sh->network)) {
            wipe(sh);
            sh->joining = 0;
            done(sh);
        } else if (link->wifi.state == LINK_FAILED) {
            sh->joining = (uint8_t)(JOIN_FAILED + link->wifi.reason);
#if S3_VENDOR_ON
            sh->refused = link->wifi.code;
#endif
        }
    } else if (sh->edit == EDIT_PAIRING) {
        /* Pairing ends with a device or with Esc on the other one. A failure stays to be read. */
        if (link->bluetooth.pairing)
            sh->pairing = true;
        else if (sh->pairing && !link->bluetooth.failed)
            leave(sh);
    }
}

text_t wifi_why(uint8_t reason)
{
    static const uint8_t reasons[] = {
        [LINK_OUT_OF_REACH] = TEXT_OUT_OF_REACH, [LINK_WRONG_PASSWORD] = TEXT_WRONG_PASSWORD,
        [LINK_NO_ADDRESS] = TEXT_NO_ADDRESS,     [LINK_NO_MEMORY] = TEXT_NO_MEMORY,
        [LINK_NOT_ALLOWED] = TEXT_WIFI_IS_OFF,   [LINK_FULL] = TEXT_NOT_STARTED,
        [LINK_NOT_STARTED] = TEXT_NOT_STARTED,   [LINK_RADIO_BUSY] = TEXT_RADIO_BUSY,
        [LINK_SLOW_CLOCK] = TEXT_SLOW_CLOCK,
    };
#if S3_VENDOR_ON
    /* Texts past the 255th do not fit the table. */
    if (reason == LINK_WEAK)
        return TEXT_WEAK_SIGNAL;
    if (reason == LINK_DOUBT)
        return TEXT_WRONG_OR_WEAK;
    if (reason == LINK_REFUSED)
        return TEXT_OUT_OF_REACH; /* With its number in lines(). */
#endif
    return (text_t)reasons[reason < sizeof reasons ? reason : LINK_NOT_STARTED];
}

/* What happens next, in two lines under the field. */
static void lines(const shell_t *sh, ui_field_t *f)
{
    int reason = sh->joining - JOIN_FAILED;
    if (sh->joining == JOIN_ASKED) {
        f->line = say(sh, TEXT_CONNECTING);
        f->note = say(sh, TEXT_ESC_STOPS);
    } else if (sh->joining) {
        f->line = say(sh, wifi_why((uint8_t)reason));
#if S3_VENDOR_ON
        static char why[64]; /* Until the field is drawn. */
        if (reason == LINK_REFUSED) {
            /* IEEE 802.11, table 9-49: 5 is that it has as many stations as it can take. */
            f->line = (sh->refused == 5 ? text_router_busy : text_router_refused)(
                sh->settings.language, why, sizeof why, sh->refused);
        }
        if (reason == LINK_DOUBT)
            reason = LINK_WRONG_PASSWORD; /* The next step is the same. */
#endif
        f->note = say(sh, reason == LINK_WRONG_PASSWORD ? TEXT_FIX_IT :
                          reason == LINK_SLOW_CLOCK ? TEXT_ESC_TO_LIST : TEXT_TRY_AGAIN);
        f->alert = true;
    } else {
        f->line = say(sh, sh->edit == EDIT_NAME ? TEXT_ENTER_GOES_ON : TEXT_ENTER_CONNECTS);
        f->note = say(sh, TEXT_ESC_TO_LIST);
    }
}

/* "482 913". */
static const char *code_text(char out[8], uint32_t code)
{
    for (int i = 6; i >= 0; i--) {
        out[i] = i == 3 ? ' ' : (char)('0' + code % 10);
        code /= i == 3 ? 1 : 10;
    }
    out[7] = 0;
    return out;
}

void draw_editor(const shell_t *sh, gfx_surface_t *s)
{
    char name[LINK_NAME_MAX + 1], code[8];
    const link_t *link = sh->config->link;
    ui_status_t bar = status(sh, NULL);
    switch (sh->edit) {
    case EDIT_PASSWORD:
    case EDIT_NAME: {
        bool password = sh->edit == EDIT_PASSWORD;
        ui_field_t f = {
            .status = bar,
            .title = password ? name_text(name, &sh->network) : say(sh, TEXT_OTHER_NETWORK),
            .icon = sh->unlocked ? NULL
                    : password   ? &gfx_icon_lock
                                 : &gfx_icon_wifi,
            .text = sh->field,
            .cursor = sh->cursor,
            .hint = say(sh, password ? TEXT_PASSWORD : TEXT_NETWORK_NAME),
        };
        lines(sh, &f);
        ui_field(s, &f);
        break;
    }
    case EDIT_CLOCK: {
        const char *months[12];
        for (int i = 0; i < 12; i++)
            months[i] = say(sh, (text_t)(TEXT_MONTH_1 + i));
        ui_clock(s, &(ui_clock_t){bar, say(sh, TEXT_SET_TIME), (uint8_t)sh->clock[HOUR],
                                  (uint8_t)sh->clock[MINUTE], (uint8_t)sh->clock[DAY],
                                  (uint8_t)sh->clock[MONTH], sh->clock[YEAR], months, sh->part});
        break;
    }
    case EDIT_PAIRING: {
        static const uint8_t reasons[] = {
            [LINK_NO_MEMORY] = TEXT_BLUETOOTH_NO_MEMORY,
            [LINK_NOT_ALLOWED] = TEXT_BLUETOOTH_IS_OFF,
            [LINK_FULL] = TEXT_DEVICES_FULL,
        };
        unsigned reason = link->bluetooth.reason;
        ui_code_t c = {bar,
                       say(sh, TEXT_PAIR_DEVICE),
                       NULL,
                       say(sh, TEXT_TYPE_CODE),
                       say(sh, TEXT_ESC_STOPS_PAIRING),
                       false};
        if (link->bluetooth.failed && reason < sizeof reasons && reasons[reason]) {
            c.line = say(sh, reasons[reason]);
            c.note = say(sh, reason == LINK_FULL ? TEXT_FORGET_ONE : TEXT_ESC_TO_LIST);
            c.alert = true;
        } else if (link->bluetooth.pairing && link->bluetooth.code >= 0) {
            c.code = code_text(code, (uint32_t)link->bluetooth.code);
        } else {
            c.line = say(sh, TEXT_FIND_ME);
        }
        ui_code(s, &c);
        break;
    }
    case EDIT_PORTAL: {
        const link_portal_t *p = &link->portal;
        char address[24], host[LINK_HOST_MAX + 9], code_link[24];
        ui_portal_t v = {.status = bar,
                         .title = say(sh, p->usb ? TEXT_PORTAL_USB : link->usb_portal ? TEXT_PORTAL_WIFI : TEXT_PORTAL)};
        if (p->state == LINK_PORTAL_ON) {
            v.code = code_text(code, (uint32_t)atoi(p->code));
            /* The name first, when it is held: it is easier to type than the address. */
            int i = 0;
            if (p->host[0]) {
                snprintf(host, sizeof host, "%s://%s", p->https ? "https" : "http", p->host);
                v.addresses[i++] = host;
            }
            v.addresses[i] = portal_address(p, address);
            v.note = say(sh, p->usb ? TEXT_PORTAL_USB_RETURN : TEXT_PORTAL_HOME);
            if (!p->usb && !p->https) {
                /* A phone reads the address as a QR code, whose set has capitals only. Beside it
                 * the addresses do without the scheme. */
                memcpy(code_link, "HTTP", 4);
                memcpy(code_link + 4, address + 4, sizeof address - 4);
                v.link = code_link;
                v.note = say(sh, TEXT_PORTAL_PLAIN);
                for (i = 0; i < 2; i++)
                    v.addresses[i] = v.addresses[i] ? v.addresses[i] + 7 : NULL;
            }
        } else if (p->state == LINK_PORTAL_FAILED) {
            v.line = say(sh, portal_why(sh->config->link));
            v.note = say(sh, TEXT_ESC_TO_LIST);
            v.alert = true;
        } else {
            v.line = say(sh, p->usb ? TEXT_PORTAL_USB_WAIT : TEXT_PORTAL_STARTING);
            v.note = say(sh, p->usb ? TEXT_PORTAL_USB_RETURN : TEXT_PORTAL_HOME);
        }
        ui_portal(s, &v);
        break;
    }
    }
}
