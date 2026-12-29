/* What the app tells the owner with os_notify, in the list the device has as well. */
#include "stage/internal.h"
#include "stage/stage.h"

#include "inbox/inbox.h"

#include <string.h>

static inbox_t inbox;

static uint32_t utc(void)
{
    os_time_t t;
    return os_time(&t) ? stage_seconds() - (uint32_t)(t.zone * 60) : 0;
}

/* One name does for all: only one app is open at a time. */
static const char APP[] = "app";

static void deliver(void)
{
    bool loud;
    inbox_due(&inbox, utc(), 0, &loud);
}

bool os_notify(const os_notice_t *n)
{
    deliver();
    inbox_result_t r = inbox_post(&inbox, APP, n->tag, n->title, n->line, n->at, utc());
    if (r != INBOX_REFUSED && r != INBOX_SAME)
        stage_changed();
    return r != INBOX_REFUSED;
}

void os_notify_cancel(uint16_t tag)
{
    deliver();
    inbox_cancel(&inbox, APP, tag);
    stage_changed();
}

void stage_mute(bool is)
{
    if (is)
        inbox_mute(&inbox, APP);
    else
        inbox_unmute(&inbox, APP);
}

const os_notice_t *stage_notice(int i, bool *waits)
{
    static os_notice_t out;
    deliver();
    bool later = i < inbox.waiting_n;
    if (waits)
        *waits = later;
    if (i < 0 || i >= inbox.waiting_n + inbox.come_n)
        return NULL;
    const inbox_entry_t *e = later ? &inbox.waiting[i] : &inbox.come[i - inbox.waiting_n];
    out = (os_notice_t){e->title, e->line[0] ? e->line : NULL, e->at, e->tag};
    return &out;
}

void stage_notices_forget(void)
{
    memset(&inbox, 0, sizeof inbox);
}
