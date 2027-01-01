/* The scripts of a page. The machine that runs them needs more memory than an app can have beside
 * the network. So the browser first fetches the scripts that the page names, into the file of the
 * page. Then it goes on as another table, app_scripts in running.h, which has the memory and no
 * network. That one writes the page as its scripts left it behind everything else in the file, and
 * here it is laid out like one that has just come.
 *
 * A page that is empty without its scripts gets them on its own, any other when somebody asks. What
 * scripts ask for while they run is not there. It is noted in the file, and the page runs once more
 * from its start with that as well: one that is still empty for a script, and any for data. */
#pragma once

enum {
    AS_IT_CAME,
    WITH_SCRIPTS,
    SCRIPTS_RAN
}; /* In web_page_t.run. WITH_SCRIPTS: it wants them. */
enum { ROUNDS = 3 };

static const os_app_t app_scripts;

/* Whether the page waits for scripts. */
static bool scripts_wanted(const browser_t *b)
{
    return b->now.run == WITH_SCRIPTS && !b->now.still;
}

/* Somebody wants them, or no longer. */
static void scripts_ask(browser_t *b)
{
    web_page_t *p = current(b);
    stop_job(b);
    p->run = p->run == WITH_SCRIPTS ? AS_IT_CAME : WITH_SCRIPTS;
    p->rounds = 0;
    p->still = false;
    b->calm = 0; /* This key asks for work. */
    b->changed = true;
}

/* The page stays as it came. One that is empty says why by itself. */
static void scripts_failed(browser_t *b)
{
    restore(b);
    if (b->mode == READ_VIEW && !b->now.frame && b->now.run == SCRIPTS_RAN)
        alert(b, T(NO_SCRIPTS));
}

/* Asks for the next of them, and runs them all when they are there. */
static void scripts_step(browser_t *b, int64_t now)
{
    web_page_t *p = current(b);
    kept_t *k = &b->work.kept;
    b->changed = true; /* It says how many are there. */
    if (p->asked < p->named && p->code < SCRIPTS_LIMIT) {
        sheet_next(b, true, now);
        return;
    }
    p->run = SCRIPTS_RAN;
    p->rounds++;
    typed_secrets(&b->typed);
    memset(k, 0, sizeof *k);
    k->now = *p;
    memcpy(k->past, b->past, sizeof k->past);
    k->jar = b->jar;
    k->typed = b->typed;
    k->depth = b->depth;
    k->serial = b->serial;
    bool goes = os_become_with(&app_scripts, k, sizeof *k);
    erase(k, sizeof *k);
    if (goes) {
        b->depth = 0; /* The files are not ours any more. */
        b->now.file = NULL;
    } else
        scripts_failed(b);
}

/* The browser opens again after the scripts. False when it opens for the first time. */
static bool scripts_back(browser_t *b)
{
    kept_t *k = &b->work.kept;
    if (os_kept(k, sizeof *k) != sizeof *k)
        return false;
    uint32_t made = k->made;
    bool left = k->left, again = k->again;
    b->now = k->now;
    memcpy(b->past, k->past, sizeof b->past);
    b->jar = k->jar;
    b->typed = k->typed;
    b->depth = k->depth;
    b->serial = k->serial;
    erase(k, sizeof *k);
    if (left)
        show_page(b);
    else if (again) {
        b->now.run = WITH_SCRIPTS;
        restore(b);
    } else if (!made || !pictures_read(&b->now, b->picture))
        scripts_failed(b);
    else {
        web_page_t *p = &b->loading;
        *p = b->now;
        p->source = p->end;
        p->map = p->source + made;
        p->known = p->sheets = p->got = p->arrived = p->with = 0;
        p->styled = p->worn = p->vain = p->cut = false;
        p->link = 0;
        b->kind = HTML_DATA;
        b->mode = SURVEY_VIEW;
        lay_survey(b);
    }
    return true;
}

/* The page as its scripts left it is laid out. False when there is no use in it, and then the one
 * that came stays. */
static bool scripts_done(browser_t *b)
{
    web_page_t *p = &b->loading, *was = current(b);
    web_picture_t table[PICTURES];
    bool more =
        p->frame && was->asked < was->named && was->code < SCRIPTS_LIMIT && was->rounds < ROUNDS;
    if (more)
        was->run = WITH_SCRIPTS;
    if (more || !p->count || (was->frame && p->frame && p->letters <= was->letters) ||
        !pictures_read(p, table))
        return false;
    keep_pictures(b, table, p->pictures);
    if (!pictures_write(p, table))
        return false;
    /* The sheets that came are good for this one too. */
    for (sheet_t had, sheet; p->got < p->sheets; p->got++) {
        int i = 0;
        if (!sheet_read(p, p->got, &sheet))
            return false;
        while (i < was->got && sheet_read(was, i, &had) && strcmp(had.url, sheet.url))
            i++;
        if (i == was->got || !had.size)
            break;
        if (!sheet_write(p, p->got, &had))
            return false;
        p->arrived++;
    }
    /* It has other fields, so what was typed does not belong to them. */
    b->serial += b->serial == 255 ? 2 : 1;
    p->serial = b->serial;
    was->file = NULL;
    b->reload = true;
    return true;
}
