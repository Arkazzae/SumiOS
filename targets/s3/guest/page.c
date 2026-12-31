#include "page.h"
#include "system.h"
#include "../app.h"
#include "../drive.h"
#include "../guard.h"
#include "../net/portal.h"
#include "../panel.h"
#include "../playback.h"
#include "../preferences.h"
#include "../speaker.h"
#include "../store.h"
#include "../svc/system_update.h"
#include "../transfer.h"
#include "../usb/hid.h"
#include "../voice.h"
#include "../card/apps.h"
#include "../card/blocks.h"
#include "../card/files.h"
#include <string.h>

enum {
    SHOWN_MS = 60,    /* A picture first, then a step that holds everything up. */
    RESTART_MS = 1500, LEAVE_MS = 1000,
    QUIET_MS = 3000,  /* The longest wait for the end of a sound. */
    PIECES = 4,       /* In one turn while a file is only read. */
};

static uint32_t kb(uint32_t bytes)
{
    return (bytes + 1023) / 1024;
}

static unsigned pages(uint32_t end)
{
    return end <= GUEST_LIBRARY ? 0 : (end - GUEST_LIBRARY + GUEST_PAGE - 1) / GUEST_PAGE;
}

/* The system has confirmed itself, so flash may change. */
static bool settled(void)
{
    const ota_running_t *r = OTA_RUNNING;
    return r->state == OTA_STABLE || (r->slot == OTA_A && r->state == OTA_FACTORY);
}

#ifdef __XTENSA__
/* An image without system updates over the network (svc/system_update.c). */
__attribute__((weak)) bool svc_update_holds(void) { return false; }
#endif

bool guest_page_free(void)
{
    return !svc_update_holds() && !s3_portal_on() && !s3_portal_pending() && !s3_drive_pending() && !s3_hid_pending() &&
           s3_transfer()->state == LINK_CLOSED && s3_voice()->state == VOICE_CLOSED &&
           !blocks_reserved() && !*s3_app_id();
}

static void let_go(guest_page_t *p)
{
    if (p->source)
        os_close(p->source);
    p->source = NULL;
}

/* Which guest flash has. */
static void look(guest_page_t *p)
{
    guest_record_t r;
    p->view.here = guest_look(&s3_guest_io, &r) == GUEST_HERE;
    memset(p->view.name, 0, sizeof p->view.name);
    if (p->view.here)
        memcpy(p->view.name, r.name, sizeof p->view.name);
}

/* Ends the work in hand. Flash gets a state that the next start and the
 * library agree on, and what is left of a copy has no more news. */
static void rest(guest_page_t *p)
{
    let_go(p);
    p->phase = GUEST_IDLE;
    if (!p->touched)
        return;
    p->touched = false;
    guest_note_set(GUEST_NOTE_COPY | GUEST_NOTE_MOVE, false);
    s3_guest_start();
    look(p);
}

static void say(guest_page_t *p, link_guest_state_t state)
{
    p->view.state = (uint8_t)state;
    p->view.percent = 0;
}

static void fail(guest_page_t *p, link_guest_why_t why)
{
    rest(p);
    say(p, LINK_GUEST_FAILED);
    p->view.why = (uint8_t)why;
}

static void card_failed(guest_page_t *p)
{
    fail(p, os_error() == OS_NO_CARD ? LINK_GUEST_NO_CARD : LINK_GUEST_CARD_ERROR);
}

static void begin(guest_page_t *p, int phase, link_guest_state_t state)
{
    say(p, state);
    p->phase = phase;
    p->fresh = true;
}

/* --- The list --- */

static int order(const char *a, const char *b)
{
    for (;; ++a, ++b) {
        int x = (unsigned char)*a, y = (unsigned char)*b;
        x += x >= 'A' && x <= 'Z' ? 32 : 0;
        y += y >= 'A' && y <= 'Z' ? 32 : 0;
        if (x != y || !x)
            return x - y;
    }
}

/* The first GUEST_LISTED by name. */
static void list(guest_page_t *p)
{
    unsigned n = 0;
    os_folder_t *folder = os_folder_open(GUEST_FOLDER);
    p->view.card = folder || os_error() == OS_NOT_FOUND;
    if (folder) {
        os_entry_t entry;
        while (os_folder_next(folder, &entry)) {
            if (entry.folder || !guest_file_listed(entry.name))
                continue;
            unsigned at = n;
            while (at && order(entry.name, p->files[at - 1].name) < 0)
                --at;
            if (at == GUEST_LISTED)
                continue;
            n += n < GUEST_LISTED;
            memmove(p->files + at + 1, p->files + at, (n - at - 1) * sizeof *p->files);
            memset(p->files + at, 0, sizeof *p->files);
            memcpy(p->files[at].name, entry.name, strlen(entry.name));
            p->files[at].size = entry.size;
        }
        os_folder_close(folder);
    }
    p->view.count = (uint8_t)n;
    if (p->view.card)
        guest_note_set(GUEST_NOTE_FILES, n != 0);
}

void guest_page_open(guest_page_t *p, guest_page_why_t why)
{
    _Static_assert(sizeof p->files->name == GUEST_NAME && sizeof p->view.file == GUEST_NAME &&
                   sizeof p->view.name == GUEST_NAME, "names");
    *p = (guest_page_t){.view.files = p->files};
    guest_note_t note;
    guest_note_load(&note);
    p->view.warned = note.flags & GUEST_NOTE_WARNED;
    p->view.aside = OTA_RUNNING->slot == OTA_B;
    p->view.most = kb(GUEST_END - GUEST_AT);
    look(p);
    list(p);
    guest_note_set(GUEST_NOTE_COPY | GUEST_NOTE_MOVE, false);
    if (why == GUEST_PAGE_UPDATE && p->view.here) {
        say(p, LINK_GUEST_IN_WAY);
    } else if (why == GUEST_PAGE_BACK && p->view.here) {
        p->view.why = s3_guest_back() == GUEST_BACK_STOPPED ? LINK_GUEST_STOPPED : LINK_GUEST_NO_START;
        say(p, LINK_GUEST_BACK);
        s3_guest_seen();
    } else if (guest_file_listed(note.name)) {
        memcpy(p->view.file, note.name, sizeof note.name);
        if (note.flags & GUEST_NOTE_MOVE && !p->view.aside) {
            say(p, LINK_GUEST_CUT); /* From which the file can be read again. */
            guest_page_read(p, LINK_GUEST_SAME);
        } else if (note.flags & GUEST_NOTE_COPY && !p->view.here) {
            say(p, LINK_GUEST_CUT);
        }
    }
}

void guest_page_close(guest_page_t *p)
{
    rest(p);
}

void guest_page_list(guest_page_t *p)
{
    if (p->phase != GUEST_IDLE)
        return;
    let_go(p);
    list(p);
    say(p, LINK_GUEST_LIST);
}

/* --- The first reading --- */

void guest_page_read(guest_page_t *p, unsigned file)
{
    link_guest_t *v = &p->view;
    if (p->phase != GUEST_IDLE || (v->state != LINK_GUEST_LIST && v->state != LINK_GUEST_CUT))
        return;
    if (file != LINK_GUEST_SAME) {
        if (file >= v->count)
            return;
        memcpy(v->file, p->files[file].name, sizeof v->file);
    }
    if (!guest_page_free()) {
        fail(p, LINK_GUEST_BUSY);
        return;
    }
    char path[sizeof GUEST_FOLDER + GUEST_NAME + 1] = GUEST_FOLDER "/";
    memcpy(path + sizeof GUEST_FOLDER, v->file, sizeof v->file);
    os_entry_t entry;
    if (!os_look(path, &entry) || !(p->source = os_open(path, OS_READ))) {
        card_failed(p);
        return;
    }
    v->size = kb(entry.size);
    v->done = v->takes = 0;
    v->give = v->lose = 0;
    guest_file_begin(&p->file, entry.size);
    begin(p, GUEST_READS, LINK_GUEST_READING);
}

static link_guest_why_t reason(guest_error_t error)
{
    switch (error) {
    case GUEST_NOT_FIRMWARE: return LINK_GUEST_NOT_FIRMWARE;
    case GUEST_OTHER_CHIP: return LINK_GUEST_OTHER_CHIP;
    case GUEST_ENCRYPTED: return LINK_GUEST_ENCRYPTED;
    case GUEST_UNSUPPORTED: return LINK_GUEST_UNSUPPORTED;
    case GUEST_TOO_LARGE: return LINK_GUEST_TOO_LARGE;
    default: return LINK_GUEST_DAMAGED;
    }
}

/* All of it was read: what it takes, and what gives way. */
static void found(guest_page_t *p)
{
    link_guest_t *v = &p->view;
    guest_error_t error = guest_file_end(&p->file);
    if (!error) {
        uint32_t end = guest_most(&p->file);
        v->takes = kb(guest_least(&p->file) - GUEST_AT);
        error = guest_place(&p->file, end < GUEST_END ? end : GUEST_END);
    }
    if (error) {
        fail(p, reason(error));
        return;
    }
    v->takes = kb(guest_end(&p->file) - GUEST_AT);
    unsigned page = 0, most = pages(guest_end(&p->file));
    const os_package_t *app;
    while ((app = s3_apps_next(&page)) && page - catalog_pages(app) < most)
        ++v->give;
    let_go(p);
    p->phase = GUEST_IDLE;
    say(p, LINK_GUEST_FOUND);
}

static bool percent(guest_page_t *p, uint32_t done, uint32_t all)
{
    uint8_t before = p->view.percent;
    p->view.percent = (uint8_t)(all ? (uint64_t)done * 100 / all : 0);
    return p->view.percent != before;
}

/* The next piece of the file, or 0 after an error, which it reports. */
static uint32_t piece(guest_page_t *p, uint32_t at)
{
    uint32_t n = p->file.size - at < GUEST_PIECE ? p->file.size - at : GUEST_PIECE;
    if (!n || os_read(p->source, p->piece, n) != n) {
        card_failed(p);
        return 0;
    }
    return n;
}

static bool reads(guest_page_t *p)
{
    guest_file_t *f = &p->file;
    for (unsigned i = 0; i < PIECES && f->at < f->size; ++i) {
        uint32_t n = piece(p, f->at);
        if (!n)
            return true;
        if (!guest_file_feed(f, p->piece, n)) {
            fail(p, reason(f->error));
            return true;
        }
    }
    if (f->at < f->size)
        return percent(p, f->at, f->size);
    found(p);
    return true;
}

/* --- The copy --- */

/* What every change of flash asks for. */
static bool may(guest_page_t *p)
{
    if (!settled())
        fail(p, LINK_GUEST_SETTLING);
    else if (!guest_page_free() || s3_guest_locked())
        fail(p, LINK_GUEST_BUSY);
    else
        return true;
    return false;
}

/* So that a power cut can be told, and nothing waits for flash meanwhile. */
static bool noted(guest_page_t *p, uint8_t flag)
{
    guest_note_t note;
    guest_note_load(&note);
    note.flags |= flag | GUEST_NOTE_WARNED;
    memcpy(note.name, p->view.file, sizeof note.name);
    if (guest_note_save(&note) && s3_store_flush())
        return true;
    p->touched = true;
    fail(p, LINK_GUEST_FLASH);
    return false;
}

void guest_page_write(guest_page_t *p, bool lose)
{
    if (p->phase != GUEST_IDLE || p->view.state != (lose ? LINK_GUEST_LOSE : LINK_GUEST_FOUND) ||
        p->view.aside || !may(p))
        return;
    s3_play_stop();
    p->view.warned = true;
    p->lose = lose;
    begin(p, GUEST_YIELDS, LINK_GUEST_COPYING);
}

static void yields(guest_page_t *p)
{
    uint8_t *work = s3_app_staging(S3_APPS_WORK);
    if (!work || !s3_apps_look(work, false)) {
        fail(p, work ? LINK_GUEST_NO_CARD : LINK_GUEST_BUSY);
        return;
    }
    if (!noted(p, GUEST_NOTE_COPY))
        return;
    int lost = s3_apps_yield(pages(guest_end(&p->file)), p->lose, work);
    if (lost > 0) {
        p->view.lose = (uint8_t)(lost < 255 ? lost : 255);
        guest_note_set(GUEST_NOTE_COPY, false);
        p->phase = GUEST_IDLE;
        say(p, LINK_GUEST_LOSE);
        return;
    }
    p->touched = true;
    if (lost < 0)
        fail(p, LINK_GUEST_FLASH);
    else
        p->phase = GUEST_BEGINS;
}

static void begins(guest_page_t *p)
{
    char name[GUEST_NAME] = {0};
    memcpy(name, p->view.file, strlen(p->view.file) - 4); /* Without ".bin". */
    char path[sizeof GUEST_FOLDER + GUEST_NAME + 1] = GUEST_FOLDER "/";
    memcpy(path + sizeof GUEST_FOLDER, p->view.file, sizeof p->view.file);
    p->source = os_open(path, OS_READ);
    if (!p->source) {
        card_failed(p);
        return;
    }
    if (!guest_remove(&s3_guest_io) ||
        !guest_install_begin(&p->install, &p->file, &s3_guest_io, name)) {
        fail(p, LINK_GUEST_FLASH);
        return;
    }
    /* From here on the place is the guest's, and no update may take it. */
    s3_guest_there = true;
    p->view.here = false;
    p->blank = guest_install_left(&p->install);
    p->phase = GUEST_FEEDS;
}

/* Sectors, of the file and of what the guest expects erased. */
static bool copied(guest_page_t *p, uint32_t left)
{
    uint32_t all = p->file.size / GUEST_SECTOR + p->blank;
    p->view.done = p->install.at / 1024;
    return percent(p, p->install.at / GUEST_SECTOR + p->blank - left, all);
}

static bool feeds(guest_page_t *p)
{
    uint32_t n = piece(p, p->install.at);
    if (!n)
        return true;
    if (!guest_install_feed(&p->install, p->piece, n)) {
        fail(p, LINK_GUEST_FLASH);
        return true;
    }
    if (p->install.at == p->file.size) {
        let_go(p);
        p->phase = GUEST_BLANKS;
    }
    return copied(p, p->blank);
}

static bool blanks(guest_page_t *p)
{
    int more = guest_install_erase(&p->install);
    if (more < 0) {
        fail(p, LINK_GUEST_FLASH);
        return true;
    }
    if (!more)
        p->phase = GUEST_ENDS;
    return copied(p, guest_install_left(&p->install));
}

static void ends(guest_page_t *p)
{
    if (!guest_install_end(&p->install)) {
        fail(p, LINK_GUEST_FLASH);
        return;
    }
    rest(p);
    if (p->view.here)
        say(p, LINK_GUEST_READY);
    else
        fail(p, LINK_GUEST_FLASH);
}

/* --- The system in slot A --- */

void guest_page_move(guest_page_t *p)
{
    if (p->phase != GUEST_IDLE || p->view.state != LINK_GUEST_FOUND || !p->view.aside || !may(p))
        return;
    s3_play_stop();
    if (!guest_move_begin(&p->move, OTA_RUNNING, &s3_slot_io)) {
        fail(p, LINK_GUEST_FLASH);
        return;
    }
    p->view.warned = true;
    begin(p, GUEST_MOVES, LINK_GUEST_MOVING);
}

static bool moves(guest_page_t *p)
{
    int more = guest_move_step(&p->move);
    if (more > 0)
        return percent(p, p->move.done, p->move.header.size);
    if (more < 0) {
        fail(p, LINK_GUEST_FLASH);
    } else if (noted(p, GUEST_NOTE_MOVE)) {
        begin(p, GUEST_RESTARTS, LINK_GUEST_RESTARTING);
    }
    return true;
}

/* --- The guest in flash --- */

void guest_page_start(guest_page_t *p)
{
    link_guest_state_t s = p->view.state;
    if (p->phase != GUEST_IDLE || !p->view.here || (s != LINK_GUEST_LIST && s != LINK_GUEST_READY))
        return;
    if (s == LINK_GUEST_LIST) {
        say(p, LINK_GUEST_READY); /* Asks once more, and says how one gets back. */
        return;
    }
    if (may(p))
        begin(p, GUEST_LEAVES, LINK_GUEST_LEAVING);
}

static void leaves(guest_page_t *p)
{
    s3_play_stop();
    s3_files_release();
    if (!s3_store_flush()) {
        fail(p, LINK_GUEST_FLASH);
        return;
    }
    s3_panel_light(0);
    s3_guest_open(); /* Or it comes back: */
    s3_panel_light(s3_brightness());
    fail(p, LINK_GUEST_NO_START);
}

void guest_page_remove(guest_page_t *p)
{
    link_guest_state_t s = p->view.state;
    if (p->phase == GUEST_IDLE && p->view.here && (s == LINK_GUEST_LIST || s == LINK_GUEST_BACK || s == LINK_GUEST_IN_WAY) &&
        may(p))
        begin(p, GUEST_REMOVES, LINK_GUEST_REMOVING);
}

static void removes(guest_page_t *p)
{
    p->touched = true;
    if (!guest_remove(&s3_guest_io)) {
        fail(p, LINK_GUEST_FLASH);
        return;
    }
    rest(p);
    guest_page_list(p);
}

/* --- The turns --- */

void guest_page_stop(guest_page_t *p)
{
    switch (p->phase) {
    case GUEST_LEAVES: /* Before the last flush and restart, Esc still works. */
        rest(p);
        say(p, LINK_GUEST_READY);
        break;
    case GUEST_READS:
        rest(p);
        guest_page_list(p);
        break;
    case GUEST_MOVES: /* The loader does not take half a system. */
        rest(p);
        guest_page_list(p);
        break;
    case GUEST_YIELDS: case GUEST_BEGINS: case GUEST_FEEDS: case GUEST_BLANKS: case GUEST_ENDS:
        rest(p);
        say(p, LINK_GUEST_CUT);
        break;
    default:
        break;
    }
}

bool guest_page_pending(const guest_page_t *p)
{
    return p->phase != GUEST_IDLE;
}

bool guest_page_step(guest_page_t *p, uint32_t now)
{
    if (p->phase == GUEST_IDLE)
        return false;
    if (p->fresh) {
        p->fresh = false;
        p->since = now;
        return true;
    }
    uint32_t wait = p->phase == GUEST_LEAVES ? LEAVE_MS : p->phase == GUEST_RESTARTS ? RESTART_MS : SHOWN_MS;
    /* A tone would go on in the speaker while a long step holds everything up. */
    if (now - p->since < wait || (s3_speaker_pending() && now - p->since < QUIET_MS))
        return false;
    switch (p->phase) {
    case GUEST_IDLE: break;
    case GUEST_READS: return reads(p);
    case GUEST_YIELDS: yields(p); break;
    case GUEST_BEGINS: begins(p); break;
    case GUEST_FEEDS: return feeds(p);
    case GUEST_BLANKS: return blanks(p);
    case GUEST_ENDS: ends(p); break;
    case GUEST_REMOVES: removes(p); break;
    case GUEST_MOVES: return moves(p);
    case GUEST_RESTARTS: s3_restart(); break;
    case GUEST_LEAVES: leaves(p); break;
    }
    return true;
}
