/* Web front end to the unmodified Terminal parser, shell and translations.
 * The worker implements just the read side of the SDK and term_print. */
#include <string.h>

#include "terminal.h"
#include "text.h"

#define EXPORT(name) __attribute__((export_name(#name)))

static terminal_t session;
static char code[8];
static os_time_t clock_now;

const char *os_language(void)
{
    return code;
}

const gfx_font_t *os_font(os_font_t font)
{
    (void)font;
    return NULL;
}

/* df can use the full text in a resizable desktop window. */
int gfx_text_width(const gfx_font_t *font, const char *text, size_t len, int track)
{
    (void)font;
    (void)text;
    (void)len;
    (void)track;
    return 0;
}

bool os_time(os_time_t *out)
{
    *out = clock_now;
    return true;
}

EXPORT(clock)
void set_clock(int year, int month, int day, int hour, int minute, int second)
{
    clock_now = (os_time_t){.year = year, .month = month, .day = day,
                            .hour = hour, .minute = minute, .second = second};
}

EXPORT(entry)
char *fill_entry(os_entry_t *entry, bool folder, uint32_t size)
{
    entry->folder = folder;
    entry->size = size;
    return entry->name;
}

EXPORT(language)
char *language(void) { return code; }

EXPORT(input)
char *input(void) { return session.input; }

EXPORT(cwd)
char *cwd(void) { return session.cwd; }

EXPORT(previous)
char *previous(void) { return session.previous; }

EXPORT(history)
char *history(int index) { return session.history[index]; }

EXPORT(status)
int status(void) { return session.status; }

EXPORT(run)
bool run(int saved, int status, bool complete)
{
    session.saved = saved;
    session.status = status;
    session.used = 1; /* The clear command resets this to zero. */
    if (complete)
        term_complete(&session);
    else
        term_run(&session);
    while (session.file || session.folder)
        term_step(&session);
    return session.used == 0;
}
