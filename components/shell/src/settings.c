/* The pages of settings. The first start shows the languages, the networks and the time zones. */
#include <stdio.h>

#include "internal.h"

const char *shell_portal_title(const char *language, bool wifi)
{
    return text_in(language, wifi ? TEXT_PORTAL_WIFI : TEXT_PORTAL_USB);
}

/* The rows of the main page: 8 bytes each. */
static const struct {
    uint16_t name; /* A text_t. */
    uint8_t kind, page;
    const gfx_icon_t *icon;
} MAIN[ROWS_MAIN] = {
    [ROW_WIFI] = {TEXT_WIFI, KIND_PAGE, PAGE_WIFI, &gfx_icon_wifi},
    [ROW_BLUETOOTH] = {TEXT_BLUETOOTH, KIND_PAGE, PAGE_BLUETOOTH, &gfx_icon_bluetooth},
    [ROW_INTERNET] = {TEXT_INTERNET, KIND_ACTION, 0, &gfx_icon_lock},
    [ROW_ACCOUNTS] = {TEXT_ACCOUNTS, KIND_ACTION, 0, &gfx_icon_notes},
    [ROW_BRIGHTNESS] = {TEXT_BRIGHTNESS, KIND_STEPS, 0, &gfx_icon_settings},
    [ROW_VOLUME] = {TEXT_VOLUME, KIND_STEPS, 0, &gfx_icon_sound},
    [ROW_NOTICES] = {TEXT_NOTICES, KIND_PAGE, PAGE_NOTICES, &gfx_icon_bell},
    [ROW_DISPLAY] = {TEXT_DISPLAY, KIND_PAGE, PAGE_DISPLAY, &gfx_icon_moon},
    [ROW_LOCK] = {TEXT_LOCK, KIND_PAGE, PAGE_LOCK, &gfx_icon_lock},
    [ROW_TIME] = {TEXT_TIME, KIND_PAGE, PAGE_TIME, &gfx_icon_clock},
    [ROW_LANGUAGE] = {TEXT_LANGUAGE_TITLE, KIND_PAGE, PAGE_LANGUAGE, &gfx_icon_text},
    [ROW_DEVICE] = {TEXT_THIS_DEVICE, KIND_PAGE, PAGE_DEVICE, &gfx_icon_battery},
    [ROW_UPDATE] = {TEXT_UPDATE, KIND_PAGE, PAGE_UPDATE, &gfx_icon_install},
    [ROW_PORTAL] = {TEXT_PORTAL, KIND_PAGE, PAGE_PORTAL, &gfx_icon_remote},
    [ROW_DRIVE] = {TEXT_DRIVE, KIND_ACTION, 0, &gfx_icon_card},
    [ROW_MEMORY] = {TEXT_MEMORY, KIND_PAGE, PAGE_MEMORY, &gfx_icon_card},
    [ROW_GUEST] = {TEXT_GUEST, KIND_ACTION, 0, &gfx_icon_track},
};

/* The titles of the pages, as text_t. */
static const uint16_t TITLES[] = {
    [PAGE_MAIN] = TEXT_SETTINGS,           [PAGE_WIFI] = TEXT_WIFI,
    [PAGE_BLUETOOTH] = TEXT_BLUETOOTH,     [PAGE_TIME] = TEXT_TIME,
    [PAGE_LANGUAGE] = TEXT_LANGUAGE_TITLE, [PAGE_DEVICE] = TEXT_THIS_DEVICE,
    [PAGE_NETWORKS] = TEXT_ADD_NETWORK,    [PAGE_ZONES] = TEXT_ZONE_TITLE,
    [PAGE_UPDATE] = TEXT_UPDATE,           [PAGE_PORTAL] = TEXT_PORTAL,
    [PAGE_DISPLAY] = TEXT_DISPLAY,         [PAGE_MOTION] = TEXT_MOTION,
    [PAGE_ERROR] = TEXT_LAST_ERROR,        [PAGE_LOCK] = TEXT_LOCK,
    [PAGE_NOTICES] = TEXT_NOTICES,         [PAGE_MEMORY] = TEXT_MEMORY,
    [PAGE_FLASH] = TEXT_MEMORY_FLASH,      [PAGE_RAM] = TEXT_MEMORY_RAM,
    [PAGE_SD] = TEXT_MEMORY_SD,
};

text_t row_text(int what)
{
    return what == ROW_OUTSIDE ? TEXT_OUTSIDE : (text_t)MAIN[what].name;
}

const gfx_icon_t *row_icon(int what)
{
    return MAIN[what == ROW_OUTSIDE ? ROW_DEVICE : what].icon;
}

/* "78%". `out` has room for 5 bytes. */
static const char *percent(char *out, unsigned v)
{
    if (v == UINT8_MAX)
        return memcpy(out, "--", 3);
    char *p = out;
    if (v >= 100)
        *p++ = (char)('0' + v / 100);
    if (v >= 10)
        *p++ = (char)('0' + v / 10 % 10);
    *p++ = (char)('0' + v % 10);
    *p++ = '%';
    *p = 0;
    return out;
}

static const char *size(const shell_t *sh, char *out, size_t room, uint32_t kb)
{
    const char *l = sh->settings.language;
    /* Never four digits, which do not fit next to a row. */
    if (kb < 1000)
        return text_size_kb(l, out, room, kb);
    if (kb < 10 * 1024) {
        int tenths = kb * 10 / 1024;
        return text_size_mb(l, out, room, tenths / 10, tenths % 10);
    }
    if (kb < 1000 * 1024)
        return text_size_mb_whole(l, out, room, kb / 1024);
    return text_size_gb(l, out, room, (kb + 512 * 1024) / (1024 * 1024));
}

/* When the network last set the clock. */
static const char *synced(const shell_t *sh, char *out, size_t room, int64_t at)
{
    char time[9];
    const char *l = sh->settings.language;
    int64_t when = sh->config->link->synced;
    if (!when)
        return text_in(l, TEXT_NEVER);
    int32_t utc = (int32_t)(when / 60), local = utc + city_offset(sh->settings.city, utc);
    int days = sh->clock_known ? local_minutes(sh, at) / 1440 - local / 1440 : 0;
    clock_text(sh, time, local);
    if (days <= 0)
        return text_synced_today(l, out, room, time);
    if (days == 1)
        return say(sh, TEXT_SYNCED_YESTERDAY);
    return text_synced_days(l, out, room, days);
}

/* The switch of the portal is on from the moment it is asked for until it stops. */
static bool portal_on(const link_t *link)
{
    return link->portal.state == LINK_PORTAL_STARTING || link->portal.state == LINK_PORTAL_ON;
}

const char *portal_address(const link_portal_t *p, char out[24])
{
    uint32_t a = p->address;
    snprintf(out, 24, "%s://%u.%u.%u.%u", p->https ? "https" : "http", (unsigned)(a >> 24), (unsigned)(a >> 16 & 255),
             (unsigned)(a >> 8 & 255), (unsigned)(a & 255));
    return out;
}

text_t portal_why(const link_t *link)
{
    const link_portal_t *p = &link->portal;
    static const uint16_t WHY[] = {
        [LINK_PORTAL_NO_WIFI] = TEXT_PORTAL_NO_WIFI,
        [LINK_PORTAL_WIFI_OFF] = TEXT_WIFI_IS_OFF,
        [LINK_PORTAL_NO_MEMORY] = TEXT_PORTAL_NO_MEMORY,
        [LINK_PORTAL_NOT_STARTED] = TEXT_PORTAL_NOT_STARTED,
        [LINK_PORTAL_USB_DISCONNECTED] = TEXT_PORTAL_USB_DISCONNECTED,
        [LINK_PORTAL_OPEN_NETWORK] = TEXT_PORTAL_OPEN_NETWORK,
        [LINK_PORTAL_FORGOTTEN] = TEXT_PORTAL_FORGOTTEN,
        [LINK_PORTAL_WRONG_CODES] = TEXT_PORTAL_WRONG_CODES,
    };
    if (p->why == LINK_PORTAL_NO_WIFI && !link->wifi.known_count)
        return TEXT_PORTAL_NO_NETWORK;
    return (text_t)(p->why < sizeof WHY / sizeof *WHY ? WHY[p->why] : TEXT_PORTAL_NOT_STARTED);
}

static void main_value(const shell_t *sh, int what, item_t *it, int64_t at)
{
    static const uint8_t minutes[] = {1, 2, 5};
    const link_t *link = sh->config->link;
    const char *l = sh->settings.language;
    char *v = it->value;
    const char *value = v;
    switch (what) {
    case ROW_WIFI:
        if (!link->wifi.on)
            value = text_in(l, TEXT_WIFI_OFF);
        else if (link->wifi.state == LINK_ONLINE && link->wifi.connected >= 0)
            value = name_text(it->name, &link->wifi.known[link->wifi.connected]);
        else
            value = text_in(l, TEXT_WIFI_ON);
        break;
    case ROW_BLUETOOTH:
        value = link->bluetooth.on ? text_devices(l, v, sizeof it->value, link->bluetooth.count)
                                   : text_in(l, TEXT_BLUETOOTH_OFF);
        break;
    case ROW_BRIGHTNESS:
        percent(v, sh->settings.brightness * 10u);
        break;
    case ROW_VOLUME:
        percent(v, sh->settings.volume * 10u);
        break;
    case ROW_DISPLAY:
        value = say(sh, (text_t)(TEXT_FACE_1 + sh->settings.face));
        break;
    case ROW_LOCK:
        value = say(sh, link->lock.pin ? TEXT_LOCK_PIN : TEXT_LOCK_OFF);
        break;
    case ROW_SCREEN_OFF:
        if (!sh->settings.screen_off)
            text_seconds(l, v, sizeof it->value, 30);
        else if (sh->settings.screen_off < 4)
            text_minutes(l, v, sizeof it->value, minutes[sh->settings.screen_off - 1]);
        else
            value = text_in(l, TEXT_NEVER);
        break;
    case ROW_TIME:
        value = sh->clock_known ? clock_text(sh, v, local_minutes(sh, at)) : say(sh, TEXT_NOT_SET);
        break;
    case ROW_LANGUAGE:
        value = say(sh, TEXT_LANGUAGE);
        break;
    case ROW_DEVICE:
        percent(v, sh->battery);
        break;
    case ROW_UPDATE: {
        /* Only what is offered: not one that did not start. */
        const link_update_t *u = &link->update;
        bool news = u->state == LINK_UPDATE_FOUND && !u->failed;
        value = news ? u->version : NULL;
        break;
    }
    case ROW_PORTAL:
        value = text_in(l, portal_on(link) ? TEXT_WIFI_ON : TEXT_WIFI_OFF);
        break;
    case ROW_NOTICES:
        value = sh->config->inbox->quiet ? say(sh, TEXT_NOTICES_QUIET) : NULL;
        break;
    case ROW_INTERNET:
    case ROW_ACCOUNTS:
    case ROW_DRIVE:
    case ROW_GUEST:
    case ROW_MEMORY:
        value = NULL;
        break;
    }
    it->row.value = value;
}

/* The city at place `i` of the list of time zones: those that always show the time of the guess
 * first, the guess before them, then all others. */
static int zone_city(const shell_t *sh, int i)
{
    int guess = sh->guess;
    if (!i)
        return guess;
    for (int pass = 1; pass >= 0; pass--)
        for (int city = 0; city_name(NULL, city); city++)
            if (city != guess && city_same_zone(city, guess) == pass && !--i)
                return city;
    return -1;
}

static void fill(item_t *it, int kind, int what, int arg, const char *label)
{
    it->row = (ui_row_t){.label = label};
    it->kind = (uint8_t)kind;
    it->what = (uint8_t)what;
    it->arg = (uint8_t)arg;
}

static bool switch_row(item_t *it, int what, const char *label, bool on)
{
    fill(it, KIND_SWITCH, what, 0, label);
    it->row.toggle = on ? UI_SWITCH_ON : UI_SWITCH_OFF;
    return true;
}

/* The known network at place `i`, the connected one first. */
static int known(const link_t *link, int i)
{
    int connected = link->wifi.connected;
    if (connected < 0)
        return i;
    return i == 0 ? connected : i <= connected ? i - 1 : i;
}

static bool wifi_item(const shell_t *sh, int i, item_t *it)
{
    const link_t *link = sh->config->link;
    if (i == 0)
        return switch_row(it, ROW_WIFI_SWITCH, say(sh, TEXT_WIFI), link->wifi.on);
    if (!link->wifi.on || i > link->wifi.known_count + 1)
        return false;
    if (i == link->wifi.known_count + 1) {
        fill(it, KIND_PAGE, ROW_ADD, PAGE_NETWORKS, say(sh, TEXT_ADD_NETWORK));
        return true;
    }
    int k = known(link, i - 1);
    bool on = k == link->wifi.connected && link->wifi.state == LINK_ONLINE;
    fill(it, KIND_ACTION, ROW_KNOWN, k, name_text(it->name, &link->wifi.known[k]));
    it->row.value = say(sh, on ? TEXT_CONNECTED : TEXT_SAVED);
    return true;
}

static bool bluetooth_item(const shell_t *sh, int i, item_t *it)
{
    const link_t *link = sh->config->link;
    if (i == 0)
        return switch_row(it, ROW_BLUETOOTH_SWITCH, say(sh, TEXT_BLUETOOTH), link->bluetooth.on);
    if (!link->bluetooth.on || i > link->bluetooth.count + 1)
        return false;
    if (i == link->bluetooth.count + 1) {
        fill(it, KIND_ACTION, ROW_PAIR, 0, say(sh, TEXT_PAIR_DEVICE));
        return true;
    }
    int d = i - 1;
    fill(it, KIND_ACTION, ROW_PAIRED, d, device_text(sh, it->name, d));
    it->row.value = say(sh, d == link->bluetooth.connected ? TEXT_CONNECTED : TEXT_PAIRED);
    return true;
}

static bool time_item(const shell_t *sh, int i, item_t *it, int64_t at)
{
    switch (i) {
    case 0:
        return switch_row(it, ROW_AUTOMATIC, say(sh, TEXT_AUTOMATIC), sh->settings.automatic);
    case 1: /* Without Wi-Fi only a cable brings the time, so it can always be typed in. */
        if (sh->config->wifi && sh->settings.automatic) {
            fill(it, KIND_ACTION, ROW_SYNC, 0, say(sh, TEXT_SYNC_NOW));
            it->row.value = synced(sh, it->value, sizeof it->value, at);
        } else {
            fill(it, KIND_ACTION, ROW_CLOCK, 0, say(sh, TEXT_DATE_AND_TIME));
            main_value(sh, ROW_TIME, it, at);
        }
        return true;
    case 2:
        fill(it, KIND_PAGE, ROW_ZONE, PAGE_ZONES, say(sh, TEXT_ZONE));
        it->row.value = city_name(sh->settings.language, sh->settings.city);
        return true;
    case 3:
        return switch_row(it, ROW_CLOCK_24, say(sh, TEXT_CLOCK_24), sh->settings.clock_24);
    case 4:
        fill(it, KIND_ACTION, ROW_FACE, 0, say(sh, TEXT_CLOCK_FACE));
        it->row.value = say(sh, (text_t)(TEXT_FACE_1 + sh->settings.face));
        return true;
    }
    return false;
}

static bool shown(const shell_t *sh, int page)
{
    return sh->screen == SHELL_SETTINGS && sh->depth && sh->pages[sh->depth - 1] == page;
}

bool shell_memory_shown(const shell_t *sh)
{
    return shown(sh, PAGE_MEMORY) || shown(sh, PAGE_FLASH) || shown(sh, PAGE_RAM) || shown(sh, PAGE_SD);
}

static bool measure(const shell_t *sh, item_t *it, text_t label, int page, uint32_t kb)
{
    fill(it, page ? KIND_PAGE : KIND_VALUE, ROW_MEMORY_VALUE, page, say(sh, label));
    if (label == TEXT_MEMORY_APPS || label == TEXT_MEMORY_ROOM || label == TEXT_MEMORY_GUEST)
        it->row.value = text_size_kb(sh->settings.language, it->value, sizeof it->value, kb);
    else
        it->row.value = size(sh, it->value, sizeof it->value, kb);
    return true;
}

static bool refresh(const shell_t *sh, item_t *it)
{
    fill(it, KIND_ACTION, ROW_MEMORY_REFRESH, 0, say(sh, TEXT_MEMORY_REFRESH));
    return true;
}

static const char *card_state(const shell_t *sh, int state)
{
    switch (state) {
    case LINK_SD_ABSENT: return say(sh, TEXT_NO_CARD);
    case LINK_SD_COUNTING: return say(sh, TEXT_MEMORY_COUNTING);
    case LINK_SD_OTHER: return say(sh, TEXT_MEMORY_FOREIGN);
    case LINK_SD_BUSY: return say(sh, TEXT_MEMORY_BUSY);
    case LINK_SD_DONE: return say(sh, TEXT_MEMORY_DONE);
    case LINK_SD_CHANGED: return say(sh, TEXT_MEMORY_CHANGED);
    default: return say(sh, TEXT_MEMORY_FAILED);
    }
}

static bool sd_item(const shell_t *sh, int i, item_t *it)
{
    const link_memory_t *m = &sh->config->link->memory;
    if (m->state == LINK_SD_FORMATTING) {
        if (i > 1)
            return false;
        fill(it, KIND_VALUE, ROW_MEMORY_VALUE, 0, say(sh, i ? TEXT_MEMORY_WAIT : TEXT_MEMORY_WRITING));
        if (!i)
            it->row.value = percent(it->value, m->progress);
        return true;
    }
    if (m->state != LINK_SD_READY && !i--) {
        fill(it, KIND_VALUE, ROW_MEMORY_VALUE, 0, card_state(sh, m->state));
        return true;
    }
    bool mounted = m->state == LINK_SD_READY || m->state == LINK_SD_DONE;
    if (mounted) {
        switch (i) {
        case 0: return measure(sh, it, TEXT_MEMORY_USED, 0, m->total - m->free);
        case 1: return measure(sh, it, TEXT_MEMORY_FREE, 0, m->free);
        case 2: return measure(sh, it, TEXT_MEMORY_TOTAL, 0, m->total);
        case 3:
            fill(it, KIND_VALUE, ROW_MEMORY_VALUE, 0, say(sh, TEXT_MEMORY_TYPE));
            it->row.value = m->fat == 32 ? "FAT32" : "FAT16";
            return true;
        }
        i -= 4;
    }
    if (!i)
        return refresh(sh, it);
    if (i != 1 || !m->target || (!mounted && m->state != LINK_SD_OTHER))
        return false;
    fill(it, KIND_ACTION, ROW_MEMORY_FORMAT, 0, say(sh, TEXT_MEMORY_FORMAT));
    it->row.value = m->target == 32 ? "FAT32" : "FAT16";
    return true;
}

/* The 8 MiB board has 128 pages. Another system reserves slot B, the
 * crash area and sometimes the first pages of the library as well. */
static bool flash_item(const shell_t *sh, int i, item_t *it)
{
    const link_t *link = sh->config->link;
    const link_memory_t *m = &link->memory;
    bool guest = link->guest_here;
    enum { PAGE_KB = 64 };
    int left = m->library_pages - m->used_pages - m->index_pages - m->guest_pages;
    if (left >= 0) {
        if (!i--)
            return measure(sh, it, TEXT_MEMORY_APPS, 0, m->used_pages * PAGE_KB);
        if (!i--)
            return measure(sh, it, TEXT_MEMORY_ROOM, 0, left * PAGE_KB);
        if (m->index_pages && !i--)
            return measure(sh, it, TEXT_MEMORY_INDEX, 0, m->index_pages * PAGE_KB);
    }
    switch (i) {
    case 0: return measure(sh, it, TEXT_MEMORY_SLOT_A, 0, m->slot_pages * PAGE_KB);
    case 1:
        return measure(sh, it, guest ? TEXT_MEMORY_GUEST : TEXT_MEMORY_SLOT_B, 0,
                       (m->slot_pages + (guest ? 1 + m->guest_pages : 0)) * PAGE_KB);
    case 2: return measure(sh, it, TEXT_MEMORY_BOOT, 0, PAGE_KB);
    case 3: return measure(sh, it, TEXT_SETTINGS, 0, PAGE_KB);
    case 4: return !guest && measure(sh, it, TEXT_MEMORY_CRASH, 0, PAGE_KB);
    default: return false;
    }
}

static bool memory_item(const shell_t *sh, int page, int i, item_t *it)
{
    const link_memory_t *m = &sh->config->link->memory;
    if (page == PAGE_SD)
        return sd_item(sh, i, it);
    if (page == PAGE_FLASH)
        return flash_item(sh, i, it);
    if (page == PAGE_RAM) {
        switch (i) {
        case 0: return measure(sh, it, TEXT_MEMORY_DATA, 0, m->ram);
        case 1: return measure(sh, it, TEXT_MEMORY_PAGE, 0, m->page);
        case 2: return measure(sh, it, TEXT_MEMORY_ARENA, 0, m->arena);
        case 3: return measure(sh, it, TEXT_MEMORY_STACK, 0, m->stack);
        default: return false;
        }
    }
    switch (i) {
    case 0: return measure(sh, it, TEXT_MEMORY_FLASH, PAGE_FLASH, m->flash_pages * 64u);
    case 1:
        measure(sh, it, TEXT_MEMORY_SD, PAGE_SD, m->capacity);
        if (!m->capacity || m->state == LINK_SD_BUSY || m->state == LINK_SD_CHANGED ||
            m->state == LINK_SD_FAILED)
            it->row.value = card_state(sh, m->state == LINK_SD_CHANGED ? LINK_SD_FAILED : m->state);
        return true;
    case 2: return measure(sh, it, TEXT_MEMORY_RAM, PAGE_RAM, m->ram);
    case 3: return refresh(sh, it);
    default: return false;
    }
}

bool shell_device_shown(const shell_t *sh)
{
    return shown(sh, PAGE_DEVICE);
}

bool shell_motion_shown(const shell_t *sh)
{
    return shown(sh, PAGE_MOTION);
}

bool shell_update_shown(const shell_t *sh)
{
    return shown(sh, PAGE_UPDATE);
}

bool shell_error_shown(const shell_t *sh)
{
    return shown(sh, PAGE_ERROR);
}

/* The rows about the device, in their order. */
static const struct {
    uint16_t name; /* A text_t. */
    uint8_t what, kind;
} DEVICE[] = {
    {TEXT_BATTERY, ROW_BATTERY, KIND_VALUE},
    {TEXT_FREE_MEMORY, ROW_FREE, KIND_VALUE},
    {TEXT_MEMORY_CARD, ROW_CARD, KIND_VALUE},
    {TEXT_VERSION, ROW_VERSION, KIND_VALUE},
    {TEXT_TEST_VERSIONS, ROW_TEST_VERSIONS, KIND_SWITCH},
    {TEXT_CHIP, ROW_CHIP, KIND_VALUE},
    {TEXT_SCREEN, ROW_SCREEN, KIND_VALUE},
    {TEXT_KEYBOARD, ROW_KEYBOARD, KIND_VALUE},
    {TEXT_MOTION, ROW_MOTION, KIND_PAGE},
    {TEXT_LAST_ERROR, ROW_ERROR, KIND_VALUE}, /* A page once there is one. */
    {TEXT_OUTSIDE, ROW_OUTSIDE, KIND_ACTION},
    {TEXT_ERASE, ROW_ERASE, KIND_ACTION},
};

static bool device_row(const shell_t *sh, int what)
{
    switch (what) {
    case ROW_TEST_VERSIONS:
        return !sh->config->link->fixed_firmware;
    case ROW_CHIP:
    case ROW_SCREEN:
    case ROW_KEYBOARD:
    case ROW_MOTION:
        return sh->config->link->device.mhz != 0;
    case ROW_ERROR:
        return sh->config->error != NULL;
    case ROW_OUTSIDE:
        return sh->config->link->outside;
    }
    return true;
}

static bool device_item(const shell_t *sh, int i, item_t *it)
{
    enum { ROWS = sizeof DEVICE / sizeof *DEVICE };
    const link_t *link = sh->config->link;
    int at = 0;
    while (at < ROWS && (!device_row(sh, DEVICE[at].what) || i--))
        at++;
    if (at == ROWS)
        return false;
    int what = DEVICE[at].what;
    const char *label = say(sh, (text_t)DEVICE[at].name);
    if (what == ROW_TEST_VERSIONS)
        return switch_row(it, what, label, link->update.test);
    fill(it, DEVICE[at].kind, what, what == ROW_MOTION ? PAGE_MOTION : 0, label);
    char amount[16];
    switch (what) {
    case ROW_BATTERY:
        it->row.value = percent(it->value, sh->battery);
        break;
    case ROW_FREE:
        it->row.value = size(sh, it->value, sizeof it->value, link->flash_free);
        break;
    case ROW_CARD:
        it->row.value = link->card_free == LINK_NO_CARD        ? say(sh, TEXT_NO_CARD)
                        : link->card_free == LINK_CARD_FOREIGN ? say(sh, TEXT_NOT_FAT32)
                        : text_space_free(sh->settings.language, it->value, sizeof it->value,
                                          size(sh, amount, sizeof amount, link->card_free));
        break;
    case ROW_VERSION:
        it->row.value = sh->config->version;
        break;
    case ROW_CHIP:
        snprintf(it->value, sizeof it->value, "%u MHz", (unsigned)link->device.mhz);
        it->row.value = it->value;
        break;
    case ROW_SCREEN:
        it->row.value = link->device.screen ? "240 × 135" : say(sh, TEXT_NO_ANSWER);
        break;
    case ROW_KEYBOARD:
        it->row.value = say(sh, link->device.keyboard ? TEXT_WORKS : TEXT_NO_ANSWER);
        break;
    case ROW_ERROR:
        it->row.value = error_name(sh, it->name);
        if (it->row.value) {
            it->kind = KIND_PAGE;
            it->arg = PAGE_ERROR;
        } else {
            it->row.value = say(sh, TEXT_NO_ERROR);
        }
        break;
    }
    return true;
}

/* The three axes while the sensor runs, or one row with why it does not. */
static bool motion_item(const shell_t *sh, int i, item_t *it)
{
    static const char *const names[] = {"X", "Y", "Z"};
    const link_device_t *d = &sh->config->link->device;
    bool on = d->motion == LINK_MOTION_ON;
    if (i >= (on ? 3 : 1))
        return false;
    fill(it, KIND_VALUE, ROW_AXIS, 0,
         on ? names[i]
            : say(sh, d->motion == LINK_MOTION_FAILED ? TEXT_NO_ANSWER : TEXT_MOTION_STARTING));
    if (on) {
        snprintf(it->value, sizeof it->value, "%d mg", d->tilt[i]);
        it->row.value = it->value;
    }
    return true;
}

_Static_assert(TEXT_LOCK_START == TEXT_LOCK_DARK + LINK_LOCK_START, "the choices are in order in en.json");
_Static_assert(ROW_PIN_OFF == ROW_PIN_SET + 4, "the rows are in their order on the page");

/* One row and a note until there is a PIN. */
static bool lock_item(const shell_t *sh, int i, item_t *it)
{
    static const uint16_t labels[] = {TEXT_PIN_SET, TEXT_PIN_NOTE, TEXT_LOCK_WHEN, TEXT_PIN_CHANGE,
                                      TEXT_PIN_OFF};
    const link_lock_t *lock = &sh->config->link->lock;
    if (i >= (lock->pin ? 3 : 2))
        return false;
    if (lock->pin)
        i += ROW_LOCK_WHEN - ROW_PIN_SET;
    int what = ROW_PIN_SET + i;
    fill(it, what == ROW_PIN_NOTE ? KIND_VALUE : what == ROW_LOCK_WHEN ? KIND_STEPS : KIND_ACTION,
         what, 0, say(sh, (text_t)labels[i]));
    if (what == ROW_LOCK_WHEN)
        it->row.value = say(sh, (text_t)(TEXT_LOCK_DARK + clamp(lock->when, 0, LINK_LOCK_START)));
    return true;
}

/* The switch, then the address and the code while it is on, or why it turned itself off. */
static bool portal_item(const shell_t *sh, int i, item_t *it)
{
    const link_t *link = sh->config->link;
    const link_portal_t *p = &link->portal;
    bool on = portal_on(link);
    if (link->usb_portal) {
        /* The switch for Wi-Fi and its state stand between the system's two views. Only one
         * portal runs at a time. */
        const int rows = !sh->config->portal ? 0 : p->state == LINK_PORTAL_OFF || p->usb ? 1 : 2;
        if (i > rows + 1)
            return false;
        if (rows && ((i == 0 && on && !p->usb) || (i == 1 && on && p->usb))) {
            fill(it, KIND_VALUE, ROW_PORTAL_WHY, 0, say(sh, i ? TEXT_PORTAL_WIFI : TEXT_PORTAL_USB));
            it->row.value = say(sh, TEXT_PORTAL_INACTIVE);
            return true;
        }
        if (i == 0 || i == rows + 1) {
            fill(it, KIND_ACTION, i ? ROW_SCRIPT : ROW_PORTAL_VIEW, 0,
                 say(sh, i ? TEXT_PORTAL_SCRIPT : TEXT_PORTAL_USB));
            return true;
        }
        if (i == 1)
            return switch_row(it, ROW_PORTAL_SWITCH, say(sh, TEXT_PORTAL_WIFI), on);
        i = 1;
    } else if (link->portal_usb_available) {
        if (i < 2) {
            bool usb = i == 1;
            const char *label = shell_portal_title(sh->settings.language, !usb);
            if (on && usb != p->usb) {
                /* Switch off the active transport before starting another. */
                fill(it, KIND_VALUE, ROW_PORTAL_WHY, 0, label);
                it->row.value = say(sh, TEXT_PORTAL_INACTIVE);
                return true;
            }
            return switch_row(it, usb ? ROW_PORTAL_USB : ROW_PORTAL_SWITCH, label, on);
        }
        if (i == 2 && p->state == LINK_PORTAL_OFF) {
            fill(it, KIND_VALUE, ROW_PORTAL_WHY, 0, say(sh, TEXT_PORTAL_USB_CONSOLE));
            return true;
        }
        i--;
    } else if (i == 0) {
        return switch_row(it, ROW_PORTAL_SWITCH, say(sh, TEXT_PORTAL), on);
    }
    if (i > 1 || p->state == LINK_PORTAL_OFF)
        return false;
    if (p->state == LINK_PORTAL_FAILED) {
        fill(it, KIND_VALUE, ROW_PORTAL_WHY, 0, say(sh, portal_why(link)));
        return true;
    }
    fill(it, KIND_ACTION, ROW_PORTAL_SHOW, 0, say(sh, TEXT_PORTAL_ADDRESS));
    if (p->state == LINK_PORTAL_ON) {
        /* Without the scheme the address fits next to the label. */
        char address[24];
        snprintf(it->value, sizeof it->value, "%s", portal_address(p, address) + (p->https ? 8 : 7));
        it->row.value = it->value;
    } else {
        it->row.value = say(sh, TEXT_PORTAL_STARTING);
    }
    return true;
}

static bool network_item(const shell_t *sh, int i, item_t *it)
{
    const link_t *link = sh->config->link;
    int count = link->wifi.near_count, networks = count ? count : 1;
    if (i > networks)
        return false;
    if (i == networks) {
        bool setup = sh->screen == SHELL_SETUP;
        fill(it, KIND_ACTION, setup ? ROW_WITHOUT : ROW_OTHER, 0,
             say(sh, setup ? TEXT_WITHOUT_WIFI : TEXT_OTHER_NETWORK));
    } else if (!count) {
        /* A radio that does not run finds nothing, however long one waits. */
        bool dead = link->wifi.state == LINK_FAILED && link->wifi.reason >= LINK_NO_MEMORY;
#if S3_VENDOR_ON
        dead = dead && link->wifi.reason < LINK_WEAK; /* That is said of a router. */
#endif
        fill(it, KIND_VALUE, ROW_LOOKING, 0, say(sh, dead ? wifi_why(link->wifi.reason) : TEXT_LOOKING));
    } else {
        const link_network_t *n = &link->wifi.near[i];
        fill(it, KIND_ACTION, ROW_NETWORK, i, name_text(it->name, &n->name));
        it->row.bars = (uint8_t)clamp(n->bars, 1, 3);
        it->row.locked = n->locked;
    }
    return true;
}

/* The two switches, then the muted apps. */
static bool notices_item(const shell_t *sh, int i, item_t *it)
{
    const inbox_t *in = sh->config->inbox;
    if (i == 0)
        return switch_row(it, ROW_QUIET, say(sh, TEXT_NOT_DISTURB), in->quiet);
    if (i == 1)
        return switch_row(it, ROW_SOUND, say(sh, TEXT_NOTICES_SOUND), !in->silent);
    if (i - 2 >= in->muted_n)
        return false;
    fill(it, KIND_ACTION, ROW_MUTED, i - 2, notices_app(sh, in->muted[i - 2]));
    it->row.value = say(sh, TEXT_UNMUTE);
    return true;
}

/* Whether the main page has the row `what`. */
static bool main_row(const shell_t *sh, int what)
{
    const link_t *link = sh->config->link;
    switch (what) {
    case ROW_WIFI:
        return sh->config->wifi;
    case ROW_BLUETOOTH:
        return sh->config->bluetooth;
    case ROW_NOTICES:
        return sh->config->inbox;
    case ROW_INTERNET:
        return link->internet;
    case ROW_ACCOUNTS:
        return link->accounts;
    case ROW_UPDATE:
        return !link->fixed_firmware || link->card_update;
    case ROW_PORTAL:
        return (sh->config->portal && !link->fixed_firmware) || link->usb_portal;
    case ROW_DRIVE:
        return link->drive.available;
    case ROW_LOCK:
        return link->lock.available;
    case ROW_GUEST:
        return link->guest_page;
    case ROW_MEMORY:
        return link->memory.ram != 0;
    }
    return true;
}

bool item(const shell_t *sh, int page, int i, item_t *it, int64_t at)
{
    switch (page) {
    case PAGE_MAIN: {
        int what = 0;
        while (what < ROWS_MAIN && (!main_row(sh, what) || i--))
            what++;
        if (what == ROWS_MAIN)
            return false;
        fill(it, MAIN[what].kind, what, MAIN[what].page, say(sh, MAIN[what].name));
        it->row.icon = MAIN[what].icon;
        main_value(sh, what, it, at);
        return true;
    }
    case PAGE_WIFI:
        return wifi_item(sh, i, it);
    case PAGE_BLUETOOTH:
        return bluetooth_item(sh, i, it);
    case PAGE_TIME:
        return time_item(sh, i, it, at);
    case PAGE_DISPLAY:
        switch (i) {
        case 0:
            fill(it, KIND_ACTION, ROW_FACE, 0, say(sh, TEXT_HOME_SCREEN));
            it->row.value = say(sh, (text_t)(TEXT_FACE_1 + sh->settings.face));
            return true;
        case 1:
            fill(it, KIND_STEPS, ROW_BRIGHTNESS, 0, say(sh, TEXT_BRIGHTNESS));
            main_value(sh, ROW_BRIGHTNESS, it, at);
            return true;
        case 2:
            fill(it, KIND_STEPS, ROW_SCREEN_OFF, 0, say(sh, TEXT_SCREEN_OFF));
            main_value(sh, ROW_SCREEN_OFF, it, at);
            return true;
        case 3:
            return switch_row(it, ROW_ALWAYS_ON, say(sh, TEXT_ALWAYS_ON), sh->settings.always_on);
        case 4:
            fill(it, KIND_STEPS, ROW_ICON_STYLE, 0, say(sh, TEXT_ICON_STYLE));
            it->row.value = say(sh, (text_t)(TEXT_ICONS_CLASSIC + sh->settings.icon_style));
            return true;
        }
        return false;
    case PAGE_LANGUAGE:
        if (i >= TEXT_LANGUAGES)
            return false;
        fill(it, KIND_ACTION, ROW_LANGUAGE_CODE, i, text_in(text_codes[i], TEXT_LANGUAGE));
        return true;
    case PAGE_DEVICE:
        return device_item(sh, i, it);
    case PAGE_NETWORKS:
        return network_item(sh, i, it);
    case PAGE_UPDATE:
        return false;
    case PAGE_PORTAL:
        return portal_item(sh, i, it);
    case PAGE_MOTION:
        return motion_item(sh, i, it);
    case PAGE_ERROR:
        return false;
    case PAGE_LOCK:
        return lock_item(sh, i, it);
    case PAGE_MEMORY:
    case PAGE_FLASH:
    case PAGE_RAM:
    case PAGE_SD:
        return memory_item(sh, page, i, it);
    case PAGE_NOTICES:
        return notices_item(sh, i, it);
    default: {
        int city = zone_city(sh, i);
        if (city < 0)
            return false;
        fill(it, KIND_ACTION, ROW_CITY, city, city_name(sh->settings.language, city));
        if (sh->screen != SHELL_SETUP || !sh->clock_typed)
            it->row.value = city_time(sh, it->value, city, at);
        return true;
    }
    }
}

int items(const shell_t *sh, int page)
{
    item_t it;
    int n = 0;
    while (item(sh, page, n, &it, 0))
        n++;
    return n;
}

/* The first row on screen, moved as little as needed to show the selected row and the next. */
static int scroll_top(int top, int row, int count, int visible)
{
    top = clamp(top, row + 2 - visible, row);
    return clamp(top, 0, count > visible ? count - visible : 0);
}

static int visible_rows(const shell_t *sh)
{
    return sh->screen == SHELL_SETUP && sh->step == STEP_LANGUAGE ? 2 : VISIBLE_ROWS;
}

/* Shows the selected row of the page on top, at once or with the spring. */
static void show_row(shell_t *sh, int64_t now)
{
    int page = sh->pages[sh->depth - 1], count = items(sh, page);
    if (page == PAGE_UPDATE || page == PAGE_ERROR) {
        redraw(sh);
        return;
    }
    uint8_t *row = &sh->rows[sh->depth - 1];
    *row = (uint8_t)clamp(*row, 0, count - 1);
    int top = scroll_top((int)sh->scroll.target, *row, count, visible_rows(sh));
    if (now < 0)
        ui_spring_rest(&sh->scroll, (float)top);
    else if (top != (int)sh->scroll.target)
        ui_spring_to(&sh->scroll, (float)top, now);
    redraw(sh);
}

/* What the list of networks holds on to when it changes. */
static void keep(shell_t *sh)
{
    item_t it;
    item(sh, PAGE_NETWORKS, sh->rows[sh->depth - 1], &it, 0);
    sh->keep = it.what == ROW_NETWORK   ? KEEP_NETWORK
               : it.what == ROW_LOOKING ? KEEP_FIRST
                                        : KEEP_LAST;
    if (it.what == ROW_NETWORK)
        sh->held = sh->config->link->wifi.near[it.arg].name;
}

void open_page(shell_t *sh, int page, int row)
{
    sh->pages[sh->depth] = (uint8_t)page;
    sh->rows[sh->depth] = (uint8_t)row;
    sh->depth++;
    sh->scroll.target = 0;
    if (page == PAGE_ZONES && sh->screen == SHELL_SETTINGS)
        sh->guess = sh->settings.city;
    if (page == PAGE_MEMORY)
        ask(sh, LINK_MEMORY_LOOK);
    /* Reading the card stops the music, so there Enter asks for it. */
    if (page == PAGE_UPDATE && sh->config->link->update.state == LINK_UPDATE_IDLE &&
        !sh->config->link->card_update)
        ask(sh, LINK_UPDATE_LOOK);
    if (page != PAGE_NETWORKS) {
        show_row(sh, -1);
        return;
    }
    ask(sh, LINK_SCAN);
    if (sh->screen == SHELL_SETTINGS)
        sh->keep = KEEP_FIRST;
    page_link(sh);
}

static int first_row(const shell_t *sh, int page)
{
    if (page != PAGE_LANGUAGE)
        return 0;
    int i = TEXT_LANGUAGES - 1;
    while (i > 0 && strcmp(text_codes[i], sh->settings.language))
        i--;
    return i;
}

void open_row(shell_t *sh, int what)
{
    sh->depth = 0;
    sh->edit = EDIT_NONE;
    int row = 0, top = what == ROW_OUTSIDE ? ROW_DEVICE : what;
    for (int before = 0; before < top; before++)
        row += main_row(sh, before);
    open_page(sh, PAGE_MAIN, row);
    if (what == ROW_OUTSIDE) {
        item_t it;
        row = 0;
        while (item(sh, PAGE_DEVICE, row, &it, 0) && it.what != ROW_OUTSIDE)
            row++;
        open_page(sh, PAGE_DEVICE, row);
        ask(sh, LINK_OUTSIDE);
        return;
    }
    if (what == ROW_DRIVE)
        open_drive(sh);
    if (what == ROW_GUEST)
        open_guest(sh, LINK_GUEST_CHOICE);
    if (what == ROW_INTERNET)
        ask(sh, LINK_INTERNET);
    if (what == ROW_ACCOUNTS)
        ask(sh, LINK_ACCOUNTS);
    if (what == ROW_UPDATE && sh->config->link->guest_here)
        open_guest(sh, LINK_GUEST_FOR_UPDATE);
    else if (MAIN[what].kind == KIND_PAGE)
        open_page(sh, MAIN[what].page, first_row(sh, MAIN[what].page));
}

/* One page back, or out of settings. */
void page_back(shell_t *sh)
{
    if (sh->screen == SHELL_SETUP) {
        setup_back(sh);
        return;
    }
    if (--sh->depth == 0) {
        go(sh, SHELL_LAUNCHER);
        return;
    }
    sh->scroll.target = 0;
    show_row(sh, -1);
}

void open_dialog(shell_t *sh, int asking, const char *title, text_t body, text_t first,
                 text_t second, int selected)
{
    sh->asking = (uint8_t)asking;
    sh->dialog = (ui_dialog_t){
        title, body ? say(sh, body) : NULL, {say(sh, first), say(sh, second)}, selected, false};
    sh->dialog_open = true;
    redraw(sh);
}

void answer_dialog(shell_t *sh, int choice)
{
    if (sh->asking == ASK_NETWORK && choice >= 0) {
        wipe(sh);
        ask(sh, choice ? LINK_JOIN : LINK_FORGET);
    } else if (sh->asking == ASK_DEVICE && choice == 1) {
        ask(sh, LINK_FORGET_DEVICE);
    } else if (sh->asking == ASK_FORMAT && choice == 1 && shown(sh, PAGE_SD)) {
        ask(sh, LINK_MEMORY_FORMAT);
    } else if (sh->asking == ASK_ERASE && choice == 1) {
        ask(sh, LINK_ERASE);
    } else if (sh->asking == ASK_DRIVE && choice == 1) {
        drive_take(sh);
    } else if (sh->asking == ASK_MUTE && choice == 1) {
        notices_mute(sh);
    } else if (sh->asking == ASK_GUEST) {
        guest_answer(sh, choice);
    } else if (sh->asking == ASK_REMOVE && choice == 1) {
        store_remove_app(sh);
    }
    sh->asking = ASK_NONE;
}

void choose_city(shell_t *sh, int city, int64_t now)
{
    /* The first start took the time by hand in the guessed zone: that time stays on the clock. */
    int32_t local = local_minutes(sh, now);
    sh->settings.city = (uint8_t)city;
    change(sh);
    if (sh->screen == SHELL_SETTINGS) {
        page_back(sh);
        return;
    }
    if (sh->clock_typed && sh->clock_known)
        set_clock(sh, local, now);
    setup_next(sh);
}

static void step(shell_t *sh, int what, int by)
{
    if (what == ROW_LOCK_WHEN) {
        int when = clamp(sh->config->link->lock.when + by, 0, LINK_LOCK_START);
        if (when != sh->config->link->lock.when) {
            sh->device = (uint8_t)when;
            ask(sh, LINK_LOCK_WHEN);
        }
        return;
    }
    uint8_t *v = what == ROW_BRIGHTNESS   ? &sh->settings.brightness
                 : what == ROW_VOLUME     ? &sh->settings.volume
                 : what == ROW_ICON_STYLE ? &sh->settings.icon_style
                                          : &sh->settings.screen_off;
    int lo = what == ROW_BRIGHTNESS;
    int hi = what == ROW_SCREEN_OFF ? 4 : what == ROW_ICON_STYLE ? SHELL_ICON_STYLES - 1 : 10;
    int to = clamp(*v + by, lo, hi);
    if (to != *v) {
        if (what == ROW_VOLUME && !to)
            sh->previous_volume = *v;
        *v = (uint8_t)to;
        if (what == ROW_SCREEN_OFF && to == 4)
            sh->settings.always_on = false;
        change(sh);
    }
}

static void act(shell_t *sh, const item_t *it, int64_t now)
{
    const link_t *link = sh->config->link;
    switch (it->what) {
    case ROW_WIFI_SWITCH:
        sh->ask_on = !link->wifi.on;
        ask(sh, LINK_WIFI);
        break;
    case ROW_BLUETOOTH_SWITCH:
        sh->ask_on = !link->bluetooth.on;
        ask(sh, LINK_BLUETOOTH);
        break;
    case ROW_AUTOMATIC:
        sh->settings.automatic = !sh->settings.automatic;
        change(sh);
        break;
    case ROW_CLOCK_24:
        sh->settings.clock_24 = !sh->settings.clock_24;
        change(sh);
        break;
    case ROW_VOLUME:
        mute_volume(sh, now);
        break;
    case ROW_QUIET:
        inbox_set(sh->config->inbox, !sh->config->inbox->quiet, sh->config->inbox->silent);
        redraw(sh);
        break;
    case ROW_SOUND:
        inbox_set(sh->config->inbox, sh->config->inbox->quiet, !sh->config->inbox->silent);
        redraw(sh);
        break;
    case ROW_MUTED:
        inbox_unmute(sh->config->inbox, sh->config->inbox->muted[it->arg]);
        show_row(sh, now);
        break;
    case ROW_ICON_STYLE:
        sh->settings.icon_style = (sh->settings.icon_style + 1) % SHELL_ICON_STYLES;
        change(sh);
        break;
    case ROW_ALWAYS_ON:
        sh->settings.always_on = !sh->settings.always_on;
        /* With no timeout the clock would never appear. */
        if (sh->settings.always_on && sh->settings.screen_off == 4)
            sh->settings.screen_off = 1;
        change(sh);
        break;
    case ROW_TEST_VERSIONS:
        sh->ask_on = !link->update.test;
        ask(sh, LINK_TEST_VERSIONS);
        break;
    case ROW_PORTAL_SWITCH:
    case ROW_PORTAL_USB:
        /* Turned on, it shows at once what a browser needs. */
        sh->ask_on = !portal_on(link);
        ask(sh, it->what == ROW_PORTAL_USB ? LINK_PORTAL_USB : LINK_PORTAL);
        if (sh->ask_on)
            open_editor(sh, EDIT_PORTAL, now);
        break;
    case ROW_PORTAL_SHOW:
        open_editor(sh, EDIT_PORTAL, now);
        break;
    case ROW_INTERNET:
        ask(sh, LINK_INTERNET);
        break;
    case ROW_ACCOUNTS:
        ask(sh, LINK_ACCOUNTS);
        break;
    case ROW_OUTSIDE:
        ask(sh, LINK_OUTSIDE);
        break;
    case ROW_PORTAL_VIEW:
        ask(sh, LINK_PORTAL_VIEW);
        break;
    case ROW_SCRIPT:
        ask(sh, LINK_SCRIPT);
        break;
    case ROW_DRIVE:
        open_drive(sh);
        break;
    case ROW_PIN_SET:
        ask(sh, LINK_PIN_SET);
        break;
    case ROW_PIN_CHANGE:
        ask(sh, LINK_PIN_CHANGE);
        break;
    case ROW_PIN_OFF:
        ask(sh, LINK_PIN_OFF);
        break;
    case ROW_GUEST:
        open_guest(sh, LINK_GUEST_CHOICE);
        break;
    case ROW_KNOWN:
        sh->network = link->wifi.known[it->arg];
        open_dialog(sh, ASK_NETWORK, NULL, 0, TEXT_FORGET, TEXT_CONNECT, 1);
        break;
    case ROW_PAIRED:
        sh->device = it->arg;
        open_dialog(sh, ASK_DEVICE, NULL, 0, TEXT_KEEP, TEXT_FORGET, 0);
        break;
    case ROW_MEMORY_REFRESH:
        ask(sh, LINK_MEMORY_LOOK);
        break;
    case ROW_MEMORY_FORMAT:
        open_dialog(sh, ASK_FORMAT, say(sh, TEXT_MEMORY_CONFIRM), TEXT_MEMORY_WARNING, TEXT_CANCEL,
                    TEXT_MEMORY_ERASE, 0);
        sh->dialog.twice = true;
        break;
    case ROW_ERASE:
        open_dialog(sh, ASK_ERASE, say(sh, TEXT_ERASE_TITLE), TEXT_ERASE_BODY, TEXT_KEEP,
                    TEXT_ERASE_BUTTON, 0);
        sh->dialog.twice = true;
        break;
    case ROW_PAIR:
        ask(sh, LINK_PAIR);
        open_editor(sh, EDIT_PAIRING, now);
        break;
    case ROW_SYNC:
        ask(sh, LINK_SYNC);
        break;
    case ROW_CLOCK:
        open_editor(sh, EDIT_CLOCK, now);
        break;
    case ROW_FACE:
        sh->trying = sh->settings.face;
        open_editor(sh, EDIT_FACE, now);
        break;
    case ROW_LANGUAGE_CODE:
        memcpy(sh->settings.language, text_codes[it->arg], sizeof sh->settings.language);
        list_apps(sh);
        change(sh);
        if (sh->screen == SHELL_SETUP)
            setup_next(sh);
        break;
    case ROW_NETWORK: {
        const link_network_t *n = &link->wifi.near[it->arg];
        if (!same_name(&n->name, &sh->network) || !n->locked)
            wipe(sh);
        sh->network = n->name;
        sh->keep = KEEP_NETWORK;
        sh->unlocked = !n->locked;
        if (sh->screen == SHELL_SETUP)
            sh->step = STEP_PASSWORD;
        open_editor(sh, EDIT_PASSWORD, now);
        break;
    }
    case ROW_OTHER:
        wipe(sh);
        open_editor(sh, EDIT_NAME, now);
        break;
    case ROW_WITHOUT:
        setup_next(sh);
        break;
    case ROW_CITY:
        choose_city(sh, it->arg, now);
        break;
    }
}

void page_key(shell_t *sh, os_key_t key, int64_t now)
{
    int page = sh->pages[sh->depth - 1];
    if (page == PAGE_SD && sh->config->link->memory.state == LINK_SD_FORMATTING)
        return;
    if (page == PAGE_UPDATE) {
        update_key(sh, key);
        return;
    }
    if (page == PAGE_ERROR) {
        if (key.code == OS_KEY_ESC && key.kind == OS_PRESS)
            page_back(sh);
        return;
    }
    uint8_t *row = &sh->rows[sh->depth - 1];
    item_t it;
    bool press = key.kind == OS_PRESS;
    switch (key.code) {
    case OS_KEY_UP:
    case OS_KEY_DOWN: {
        int to = clamp(*row + (key.code == OS_KEY_UP ? -1 : 1), 0, items(sh, page) - 1);
        if (to == *row)
            return;
        *row = (uint8_t)to;
        if (page == PAGE_NETWORKS)
            keep(sh);
        show_row(sh, now);
        return;
    }
    case OS_KEY_LEFT:
    case OS_KEY_RIGHT:
        if (item(sh, page, *row, &it, now) && it.kind == KIND_STEPS)
            step(sh, it.what, key.code == OS_KEY_LEFT ? -1 : 1);
        return;
    case OS_KEY_ENTER:
        if (!press || !item(sh, page, *row, &it, now))
            return;
        if (it.kind == KIND_PAGE && it.arg == PAGE_UPDATE && sh->config->link->guest_here)
            open_guest(sh, LINK_GUEST_FOR_UPDATE); /* The other system is where it would go. */
        else if (it.kind == KIND_PAGE)
            open_page(sh, it.arg, first_row(sh, it.arg));
        else
            act(sh, &it, now);
        return;
    case OS_KEY_ESC:
        if (press && sh->depth == 1 && sh->boot == SHELL_BOOT_SETTINGS)
            shell_boot(sh, SHELL_BOOT_MENU, now);
        else if (press)
            page_back(sh);
        return;
    }
    if (page == PAGE_ZONES)
        start_search(sh, key, true);
}

void page_link(shell_t *sh)
{
    if (!sh->depth)
        return;
    uint8_t *row = &sh->rows[sh->depth - 1];
    if (sh->pages[sh->depth - 1] == PAGE_NETWORKS) {
        const link_t *link = sh->config->link;
        int last = items(sh, PAGE_NETWORKS) - 1;
        if (sh->keep == KEEP_LAST)
            *row = (uint8_t)last;
        else if (sh->keep == KEEP_FIRST || !link->wifi.near_count)
            *row = 0;
        for (int i = 0; sh->keep == KEEP_NETWORK && i < link->wifi.near_count; i++)
            if (same_name(&link->wifi.near[i].name, &sh->held))
                *row = (uint8_t)i;
        /* While the list is empty it waits for the network it held. A network that went away
         * leaves the selection on its place, at what is there now. */
        show_row(sh, -1);
        if (link->wifi.near_count)
            keep(sh);
        return;
    }
    if (shown(sh, PAGE_SD) && sh->config->link->memory.state == LINK_SD_FORMATTING)
        *row = 0;
    /* Once the PIN is off the page is shorter, and its last row only a note. */
    if (sh->pages[sh->depth - 1] == PAGE_LOCK && *row >= items(sh, PAGE_LOCK))
        *row = 0;
    show_row(sh, -1);
}

void draw_page(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    enum { SHOWN = VISIBLE_ROWS + 2 };
    if (sh->pages[sh->depth - 1] == PAGE_UPDATE) {
        draw_update(sh, s);
        return;
    }
    if (sh->pages[sh->depth - 1] == PAGE_ERROR) {
        draw_error(sh, s);
        return;
    }
    item_t items_shown[SHOWN];
    ui_row_t rows[SHOWN];
    int page = sh->pages[sh->depth - 1], row = sh->rows[sh->depth - 1];
    float scroll = ui_spring_at(&sh->scroll, at);
    int first = clamp((int)scroll, 0, 255), count = 0;
    while (count < SHOWN && item(sh, page, first + count, &items_shown[count], at)) {
        rows[count] = items_shown[count].row;
        count++;
    }
    ui_list_t list = {status(sh, NULL),
                      say(sh, (text_t)TITLES[page]),
                      rows,
                      count,
                      row - first,
                      (ui_frac_t)((scroll - (float)first) * UI_ONE)};
    if (sh->screen == SHELL_SETUP && row >= first && row < first + count)
        draw_step_page(sh, s, &list, &rows[row - first], at);
    else
        ui_list(s, &list);
}
