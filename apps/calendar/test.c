#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calendar.h"
#include "gfx/text.h"
#include "stage/stage.h"
#include "test.h"
#include "text.h"
#include "words.h"

extern const os_app_t app_calendar;

/* The app's own code once more, over a card that fails at a step the test chooses. The test calls
 * its functions directly. */
static os_error_t fault_error(void);
static os_file_t *fault_open(const char *path, os_mode_t mode);
static size_t fault_read(os_file_t *file, void *data, size_t size);
static bool fault_write(os_file_t *file, const void *data, size_t size);
static bool fault_seek(os_file_t *file, uint32_t position);
static bool fault_close(os_file_t *file);
static os_folder_t *fault_folder_open(const char *path);
static bool fault_folder_next(os_folder_t *folder, os_entry_t *entry);
static bool fault_look(const char *path, os_entry_t *entry);
static bool fault_make_folder(const char *path);
static bool fault_rename(const char *from, const char *to);
static bool fault_remove(const char *path);
#define os_error       fault_error
#define os_open        fault_open
#define os_read        fault_read
#define os_write       fault_write
#define os_seek        fault_seek
#define os_close       fault_close
#define os_folder_open fault_folder_open
#define os_folder_next fault_folder_next
#define os_look        fault_look
#define os_make_folder fault_make_folder
#define os_rename      fault_rename
#define os_remove      fault_remove
#define app_calendar   app_with_faults
#include "app.c"
#undef os_error
#undef os_open
#undef os_read
#undef os_write
#undef os_seek
#undef os_close
#undef os_folder_open
#undef os_folder_next
#undef os_look
#undef os_make_folder
#undef os_rename
#undef os_remove
#undef app_calendar

/* --- Files --- */

static char file[65536];

static void begin_file(void)
{
    snprintf(file, sizeof file,
             "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Test//EN\r\n");
}

static void add(const char *text)
{
    size_t n = strlen(file);
    snprintf(file + n, sizeof file - n, "%s", text);
}

/* An event on a day of December 2026, from hh:mm for some minutes, or all day for 0. */
static void event(int day, const char *from, int minutes, const char *title, const char *colour)
{
    char text[512];
    if (minutes) {
        int h = atoi(from), m = atoi(from + 3), end = h * 60 + m + minutes;
        snprintf(text, sizeof text,
                 "BEGIN:VEVENT\r\nUID:%d-%s@example.com\r\nDTSTART:202612%02dT%02d%02d00\r\n"
                 "DTEND:202612%02dT%02d%02d00\r\nSUMMARY:%s\r\nCOLOR:%s\r\nEND:VEVENT\r\n",
                 day, from, day, h, m, day + end / 1440, end % 1440 / 60, end % 60, title, colour);
    } else {
        snprintf(text, sizeof text,
                 "BEGIN:VEVENT\r\nUID:%d@example.com\r\nDTSTART;VALUE=DATE:202612%02d\r\n"
                 "SUMMARY:%s\r\nCOLOR:%s\r\nEND:VEVENT\r\n",
                 day, day, title, colour);
    }
    /* Without a colour the file says none. */
    if (!*colour) {
        char *line = strstr(text, "COLOR:\r\n");
        memmove(line, line + 8, strlen(line + 8) + 1);
    }
    add(text);
}

static void end_file(const char *path)
{
    add("END:VCALENDAR\r\n");
    stage_file(path, file);
}

/* Takes everything off the card and forgets saved values. */
static void fresh(void)
{
    int at = 0;
    bool folder;
    const void *data;
    size_t size;
    char paths[64][OS_PATH_MAX + 1];
    int n = 0;
    for (const char *path; n < 64 && (path = stage_card_next(&at, &folder, &data, &size));)
        snprintf(paths[n++], sizeof paths[0], "%s", path);
    for (int i = n - 1; i >= 0; i--)
        os_remove(paths[i]);
    stage_forget();
    stage_card_in(true);
    stage_card_space(1u << 20);
    stage_time(&(os_time_t){2026, 12, 17, 3, 14, 5, 0, 60});
}

/* A file of any size as it is on the card, NULL when there is none. */
static const char *card_file(const char *path, size_t *size)
{
    int at = 0;
    bool folder;
    const void *data;
    for (const char *name; (name = stage_card_next(&at, &folder, &data, size));)
        if (!folder && !strcmp(name, path))
            return data;
    return NULL;
}

static bool file_has(const char *path, const char *text)
{
    size_t size, n = strlen(text);
    const char *data = card_file(path, &size);
    for (size_t i = 0; data && i + n <= size; i++)
        if (!memcmp(data + i, text, n))
            return true;
    return false;
}

/* calendar.ics, or the name the card gives it in a test. */
static const char *own = "/calendar/calendar.ics";
static char old_own[1 << 21];
static size_t old_size;

static int events_in(const char *data, size_t size)
{
    int n = 0;
    for (size_t i = 0; data && i + 12 <= size; i++)
        n += !memcmp(data + i, "BEGIN:VEVENT", 12);
    return n;
}

/* Where `bytes` are in `data` from `from` on, or SIZE_MAX. */
static size_t find_from(const char *data, size_t size, size_t from, const char *bytes, size_t n)
{
    for (size_t i = from; data && i + n <= size; i++)
        if (!memcmp(data + i, bytes, n))
            return i;
    return SIZE_MAX;
}

static void keep_own(void)
{
    size_t size;
    const char *data = card_file(own, &size);
    old_size = data ? size : 0;
    if (data)
        memcpy(old_own, data, size);
}

/* Since keep_own(): `delta` events more or fewer, `changed` of the old ones not there byte for
 * byte, and every other one as it was. */
static bool own_kept(int delta, int changed)
{
    size_t size;
    const char *now = card_file(own, &size);
    int missing = 0;
    size_t cursor = 0; /* Events keep their order, so each is looked for after the one before. */
    for (size_t at = 0; at + 12 <= old_size; at++) {
        if (memcmp(old_own + at, "BEGIN:VEVENT", 12))
            continue;
        size_t end = at;
        while (end + 10 <= old_size && memcmp(old_own + end, "END:VEVENT", 10))
            end++;
        end = end + 12 <= old_size ? end + 12 : old_size;
        size_t place = find_from(now, now ? size : 0, cursor, old_own + at, end - at);
        missing += place == SIZE_MAX;
        cursor = place == SIZE_MAX ? cursor : place + 1;
    }
    bool ok = events_in(now, now ? size : 0) - events_in(old_own, old_size) == delta &&
              missing == changed;
    if (!ok)
        printf("events %+d, %d changed\n",
               events_in(now, now ? size : 0) - events_in(old_own, old_size), missing);
    return ok;
}

/* Enter, and what it did to calendar.ics. */
static void enter(int delta, int changed)
{
    keep_own();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(own_kept(delta, changed));
}

static void open_in(const char *language)
{
    stage_language(language);
    stage_open(&app_calendar);
    stage_wait(200);
}

static void keys(unsigned code, int times)
{
    for (int i = 0; i < times; i++)
        stage_press(code, 0);
}

/* --- The approved screens --- */

static void month_events(void)
{
    begin_file();
    event(3, "10:00", 60, "Przegląd auta", "green");
    event(7, "09:00", 60, "Lekarz", "blue");
    event(9, "08:00", 30, "Bieg", "red");
    event(9, "18:00", 60, "Basen", "blue");
    event(11, "12:00", 60, "Lunch z Igą", "gold");
    event(15, "17:00", 60, "Joga", "purple");
    event(17, "15:00", 90, "Dentysta", "red");
    event(17, "19:30", 120, "Kino z Olą", "purple");
    event(18, "14:30", 60, "Spacer", "green");
    event(22, "18:30", 60, "Basen", "blue");
    event(24, "10:00", 60, "Zakupy", "gold");
    event(24, "18:00", 240, "Wigilia", "green");
    event(25, "13:00", 180, "Obiad", "green");
    event(26, "13:00", 180, "Obiad u Oli", "green");
    event(29, "18:30", 60, "Basen", "blue");
    event(31, "20:00", 300, "Sylwester", "purple");
    end_file("/calendar/calendar.ics");
}

static void approved(void)
{
    fresh();
    month_events();
    open_in("pl");
    CHECK(stage_picture("month-pl"));
    stage_close();

    fresh();
    begin_file();
    event(17, "15:00", 90, "Dentysta", "red");
    event(18, "14:30", 60, "Spacer", "green");
    event(18, "16:00", 114, "Basen", "blue");
    event(19, "14:00", 120, "Obiad u Oli", "gold");
    end_file("/calendar/calendar.ics");
    open_in("pl");
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("days-pl"));
    stage_close();

    fresh();
    begin_file();
    event(17, "15:00", 90, "Dentysta", "red");
    event(17, "19:30", 120, "Kino z Olą", "purple");
    event(22, "18:30", 60, "Basen", "blue");
    event(24, "", 0, "Wigilia", "green");
    end_file("/calendar/calendar.ics");
    open_in("pl");
    keys(OS_KEY_TAB, 2);
    CHECK(stage_picture("upcoming-pl"));
    stage_type("wt 18:30 basen");
    CHECK(stage_picture("add-pl"));
    stage_close();
}

/* --- Using it --- */

/* An English week with events that overlap, events of a whole day and one from another file. */
static void busy_week(void)
{
    begin_file();
    event(17, "15:00", 90, "Dentist", "red");
    event(17, "15:30", 60, "Call with the bank about the new account", "blue");
    event(17, "", 0, "Ola's birthday", "gold");
    event(18, "", 0, "Office closed", "green");
    event(18, "", 0, "Pack", "purple");
    event(18, "", 0, "Gift shopping", "blue");
    event(18, "16:00", 60, "Swim", "blue");
    event(19, "23:00", 120, "Night train", "purple");
    end_file("/calendar/calendar.ics");
    begin_file();
    event(18, "14:00", 45, "Team review", "");
    end_file("/calendar/work.ics");
}

static void views(void)
{
    fresh();
    month_events();
    open_in("en");
    CHECK(stage_picture("month-en"));
    /* The chosen day is not today, and only two cells are drawn again. */
    keys(OS_KEY_RIGHT, 5);
    keys(OS_KEY_DOWN, 1);
    CHECK(stage_picture("month-chosen"));
    /* Across the end of the month into January and back. */
    keys(OS_KEY_DOWN, 2);
    keys(OS_KEY_UP, 2);
    CHECK(stage_picture("month-chosen"));
    /* Space goes back to today, Tab goes through the views and Esc leaves. */
    stage_press(' ', 0);
    CHECK(stage_picture("month-en"));
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("upcoming-en"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    /* It opens where it was. */
    open_in("en");
    CHECK(stage_picture("upcoming-en"));
    stage_close();

    fresh();
    busy_week();
    open_in("en");
    stage_press(OS_KEY_ENTER, 0);
    keys(OS_KEY_DOWN, 3);
    CHECK(stage_picture("days-en"));
    /* The selected event, from the other file, cannot be changed. */
    keys(OS_KEY_DOWN, 4);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("details-read-only"));
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("details-read-only"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    /* A month of six weeks. */
    fresh();
    stage_time(&(os_time_t){2026, 3, 10, 1, 9, 0, 0, 60});
    open_in("pl");
    stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("month-six"));
    stage_close();
}

static const char repeating[] =
    "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Test//EN\r\n"
    "BEGIN:VEVENT\r\nUID:swim@example.com\r\nDTSTAMP:20261201T080000Z\r\n"
    "DTSTART;TZID=Europe/Warsaw:20261208T183000\r\nDTEND;TZID=Europe/Warsaw:20261208T193000\r\n"
    "RRULE:FREQ=WEEKLY;BYDAY=TU\r\nSUMMARY:Basen\r\nDESCRIPTION:Czepek\\, okulary i ręcznik. "
    "Wejście "
    "od stro\r\n ny parku.\r\nX-EXAMPLE-NOTE:kept\r\nBEGIN:VALARM\r\nACTION:DISPLAY\r\n"
    "TRIGGER:-PT15M\r\nDURATION:PT5M\r\nSUMMARY:Alarm\r\nEND:VALARM\r\nEND:VEVENT\r\n"
    "BEGIN:VEVENT\r\nUID:dentist@example.com\r\nDTSTART:20261217T140000Z\r\n"
    "DURATION:PT1H30M\r\nSUMMARY:Dentysta\r\nEND:VEVENT\r\n"
    "END:VCALENDAR\r\n";

/* Changing an event leaves every other line where and as it was. */
static void changing(void)
{
    char want[sizeof repeating + 64];
    fresh();
    stage_file("/calendar/calendar.ics", repeating);
    open_in("pl");
    keys(OS_KEY_TAB, 2);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("details-pl"));

    /* Enter shows the event as a line. Only the title changes. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    CHECK(stage_picture("change-pl"));
    keys(OS_KEY_BACKSPACE, 5);
    stage_type("Pływalnia");
    enter(0, 1);
    const char *at = strstr(repeating, "SUMMARY:Basen\r\n");
    const char *end = strstr(repeating, "END:VEVENT");
    snprintf(want, sizeof want, "%.*s%.*sSUMMARY:Pływalnia\r\n%s", (int)(at - repeating), repeating,
             (int)(end - at - 15), at + 15, end);
    CHECK(!strcmp(stage_file_text("/calendar/calendar.ics"), want));
    CHECK(!stage_file_text("/calendar/calendar.new"));

    /* A new time and no repeating: the times and the rule are written again. */
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0);
    keys(OS_KEY_BACKSPACE, 40);
    stage_type("23.12.2026 20-21 Pływalnia");
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_RIGHT, 0);
    enter(0, 1);
    const char *text = stage_file_text("/calendar/calendar.ics");
    CHECK(strstr(text, "DTSTART:20261223T200000\r\nDTEND:20261223T210000\r\nCOLOR:red\r\nEND"));
    CHECK(!strstr(text, "RRULE") && !strstr(text, "TZID") && strstr(text, "X-EXAMPLE-NOTE:kept"));
    CHECK(strstr(text, "DURATION:PT5M\r\nSUMMARY:Alarm") && strstr(text, "DURATION:PT1H30M"));
    stage_close();

    /* Enter held acts once: the details stay. A repeating event asks about all of its repeats. */
    fresh();
    stage_file("/calendar/calendar.ics", repeating);
    open_in("pl");
    keys(OS_KEY_TAB, 2);
    stage_press(OS_KEY_DOWN, 0);
    stage_hold(OS_KEY_ENTER, 1500);
    CHECK(stage_picture("details-pl"));
    stage_hold(OS_KEY_BACKSPACE, 1500);
    CHECK(stage_picture("delete-all-pl"));
    stage_hold(OS_KEY_ESC, 1500);
    CHECK(stage_picture("details-pl"));
    stage_close();
    CHECK(!strcmp(stage_file_text("/calendar/calendar.ics"), repeating));

    /* Days and lengths the line cannot say stay as they were when only the day moves. */
    fresh();
    stage_file("/calendar/calendar.ics",
               "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:trip@example.com\r\n"
               "DTSTART;VALUE=DATE:20261218\r\nDTEND;VALUE=DATE:20261221\r\nSUMMARY:Wyjazd\r\n"
               "END:VEVENT\r\nBEGIN:VEVENT\r\nUID:watch@example.com\r\n"
               "DTSTART:20261222T100000\r\nDTEND:20261223T110000\r\nSUMMARY:Dyżur\r\n"
               "END:VEVENT\r\nBEGIN:VEVENT\r\nUID:call@example.com\r\n"
               "DTSTART:20261224T090000\r\nSUMMARY:Telefon\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n");
    open_in("pl");
    keys(OS_KEY_TAB, 2);
    for (int i = 0; i < 3; i++) {
        static const char *const lines[] = {"20.12.2026 Wyjazd", "23.12.2026 10:00 Dyżur",
                                            "26.12.2026 9:00 Telefon"};
        static const char *const pictures[] = {"change-days-pl", "change-hours-pl", NULL};
        keys(OS_KEY_DOWN, i);
        stage_press(OS_KEY_ENTER, 0);
        stage_press(OS_KEY_ENTER, 0);
        keys(OS_KEY_BACKSPACE, 40);
        stage_type(lines[i]);
        if (pictures[i])
            CHECK(stage_picture(pictures[i]));
        enter(0, 1);
    }
    const char *moved = stage_file_text("/calendar/calendar.ics");
    CHECK(strstr(moved, "DTSTART;VALUE=DATE:20261220\r\nDTEND;VALUE=DATE:20261223\r\n"));
    CHECK(strstr(moved, "DTSTART:20261223T100000\r\nDTEND:20261224T110000\r\n"));
    CHECK(strstr(moved, "DTSTART:20261226T090000\r\nEND:VEVENT"));
    /* A length typed in counts, even the hour the line gave before. */
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0);
    keys(OS_KEY_BACKSPACE, 40);
    stage_type("23.12.2026 10-11 Dyżur");
    enter(0, 1);
    CHECK(strstr(stage_file_text("/calendar/calendar.ics"),
                 "DTSTART:20261223T100000\r\nDTEND:20261223T110000\r\n"));
    stage_close();

    /* Deleting asks once, with Keep chosen. Esc and Enter keep the event, Delete chosen with Right
     * and Enter deletes it. */
    fresh();
    stage_file("/calendar/calendar.ics", repeating);
    open_in("pl");
    keys(OS_KEY_TAB, 2);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("delete-pl"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(500);
    CHECK(!strcmp(stage_file_text("/calendar/calendar.ics"), repeating));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("delete-chosen-pl"));
    enter(-1, 1);
    at = strstr(repeating, "BEGIN:VEVENT\r\nUID:dentist");
    end = strstr(at, "END:VCALENDAR");
    snprintf(want, sizeof want, "%.*s%s", (int)(at - repeating), repeating, end);
    CHECK(!strcmp(stage_file_text("/calendar/calendar.ics"), want));
    stage_close();
}

static void adding(void)
{
    /* The first event makes the folder and the file. */
    fresh();
    open_in("en");
    stage_type("tue 6:30pm swim with Ola every week");
    CHECK(stage_picture("add-en"));
    enter(1, 0);
    const char *text = stage_file_text("/calendar/calendar.ics");
    CHECK(text && strstr(text, "BEGIN:VCALENDAR\r\n") && strstr(text, "END:VCALENDAR\r\n"));
    CHECK(text && strstr(text, "DTSTART:20261222T183000\r\nDTEND:20261222T193000\r\n"
                               "RRULE:FREQ=WEEKLY\r\nCOLOR:blue\r\n"));
    CHECK(text && strstr(text, "SUMMARY:Swim with Ola\r\n") && strstr(text, "DTSTAMP:20261217T13"));
    CHECK(!stage_typing());

    /* Enter on an empty day fills in that day. Tab goes to the colours and to Save. */
    keys(OS_KEY_RIGHT, 2);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Dinner, Ola, Kasia; 7pm");
    stage_press(OS_KEY_TAB, 0);
    keys(OS_KEY_RIGHT, 3);
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("add-save"));
    enter(1, 0);
    text = stage_file_text("/calendar/calendar.ics");
    CHECK(text && strstr(text, "DTSTART:20261224T190000") &&
          strstr(text, "SUMMARY:Dinner\\, Ola\\, Kasia\r\n") && strstr(text, "COLOR:gold"));

    /* A title that is too long for one line of the file is folded. */
    stage_type("jutro Spotkanie z zarządem wspólnoty mieszkaniowej w sprawie remontu dachu "
               "i elewacji");
    enter(1, 0);
    text = stage_file_text("/calendar/calendar.ics");
    CHECK(
        text &&
        strstr(text, "SUMMARY:Spotkanie z zarządem wspólnoty mieszkaniowej w sprawie remontu da"));
    CHECK(text && strstr(text, "\r\n chu i elewacji\r\n"));

    /* Nothing is saved without a title. Esc throws the line away. */
    stage_type("18:00");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_typing());

    /* Closed in the middle, it opens with the line. */
    stage_type("pt kino");
    stage_close();
    open_in("en");
    CHECK(stage_typing());
    enter(1, 0);
    CHECK(strstr(stage_file_text("/calendar/calendar.ics"), "SUMMARY:Kino\r\n"));
    stage_close();
}

static void card(void)
{
    fresh();
    begin_file();
    event(17, "15:00", 90, "Dentysta", "red");
    event(22, "18:30", 60, "Basen", "blue");
    end_file("/calendar/calendar.ics");
    open_in("pl");
    stage_close();
    const os_card_t *home = stage_home_card();
    CHECK(home && !strcmp(home->title, "Dentysta") && !strcmp(home->line, "dziś, 15:00"));
    /* It stays until 16:30, and nothing rings: the reminder does that. */
    CHECK(home && !home->alert);
    int64_t left = home ? home->end - stage_now() : 0;
    CHECK(left > 144 * 60 * 1000000LL && left <= 145 * 60 * 1000000LL);

    /* The same at 14:55. */
    stage_time(&(os_time_t){2026, 12, 17, 3, 14, 55, 0, 60});
    open_in("pl");
    stage_close();
    home = stage_home_card();
    CHECK(home && !home->alert);
    left = home ? home->end - stage_now() : 0;
    CHECK(left > 94 * 60 * 1000000LL && left <= 95 * 60 * 1000000LL);

    /* After the last event there is no card. */
    stage_time(&(os_time_t){2026, 12, 23, 2, 9, 0, 0, 60});
    open_in("pl");
    stage_close();
    CHECK(!stage_home_card());
}

/* --- Reminders --- */

/* What waits, as "title line dd hh:mm" in UTC, in order of time. */
static bool waits(const char *want)
{
    char all[1024] = "";
    bool later;
    const os_notice_t *n;
    for (int i = 0; (n = stage_notice(i, &later)) && later; i++) {
        int y, m, d;
        cal_date((int32_t)(n->at / 86400), &y, &m, &d);
        size_t at = strlen(all);
        snprintf(all + at, sizeof all - at, "%s%s, %s, %d %02d:%02d", at ? "; " : "", n->title, n->line, d,
                 (int)(n->at / 3600 % 24), (int)(n->at / 60 % 60));
    }
    if (strcmp(all, want))
        printf("  waits \"%s\"\n", all);
    return !strcmp(all, want);
}

static int waiting(void)
{
    bool later;
    int n = 0;
    while (stage_notice(n, &later) && later)
        n++;
    return n;
}

static void reopen(const char *language)
{
    open_in(language);
    stage_close();
}

static void reminders(void)
{
    /* Each one of the next days, not those of a whole day, nor what begins in ten minutes. */
    fresh();
    begin_file();
    event(17, "14:15", 60, "Za chwilę", "red");
    event(17, "15:00", 90, "Dentysta", "red");
    event(18, "", 0, "Urlop", "blue");
    event(22, "0:05", 60, "Lot", "blue");
    end_file("/calendar/calendar.ics");
    reopen("pl");
    CHECK(waits("Dentysta, Początek o 15:00, 17 13:50; Lot, Początek o 0:05, 21 22:55"));
    /* Nothing is posted twice, which would wear the flash, and a title that changed takes the place. */
    unsigned writes = stage_notice_writes();
    CHECK(writes > 0);
    reopen("pl");
    CHECK_EQ(stage_notice_writes(), writes);
    CHECK_EQ(waiting(), 2);
    begin_file();
    event(17, "15:00", 90, "Ortodonta", "red");
    event(22, "0:05", 60, "Lot", "blue");
    end_file("/calendar/calendar.ics");
    reopen("en");
    CHECK(waits("Ortodonta, Starts at 15:00, 17 13:50; Lot, Starts at 0:05, 21 22:55"));

    /* Without the card nothing is known, and all of it stays. */
    stage_card_in(false);
    reopen("en");
    CHECK_EQ(waiting(), 2);
    stage_card_in(true);

    /* Another time takes the old one back. So does an event that is gone. */
    begin_file();
    event(17, "17:00", 90, "Ortodonta", "red");
    end_file("/calendar/calendar.ics");
    reopen("en");
    CHECK(waits("Ortodonta, Starts at 17:00, 17 15:50"));

    /* One that has come stays in the list, with its time, when the app opens again. */
    stage_time(&(os_time_t){2026, 12, 17, 3, 16, 55, 0, 60});
    reopen("en");
    bool later;
    const os_notice_t *came = stage_notice(0, &later);
    CHECK(came && !later && !strcmp(came->title, "Ortodonta"));
    CHECK(!stage_notice(1, &later));

    /* An event added in the app has one at once, and deleted there has none. */
    fresh();
    open_in("en");
    stage_type("tomorrow 9:00 swim");
    enter(1, 0);
    CHECK(waits("Swim, Starts at 9:00, 18 07:50"));
    stage_close();

    /* Eight, of one that repeats too, each with its own day. */
    fresh();
    begin_file();
    add("BEGIN:VEVENT\r\nUID:run@example.com\r\nDTSTART:20261216T070000\r\n"
        "DTEND:20261216T073000\r\nRRULE:FREQ=DAILY\r\nSUMMARY:Run\r\nEND:VEVENT\r\n");
    end_file("/calendar/calendar.ics");
    reopen("en");
    CHECK_EQ(waiting(), 8);
    CHECK(stage_notice(0, NULL)->at % 86400 == (5 * 60 + 50) * 60);
    int64_t first = stage_notice(0, NULL)->at;
    CHECK_EQ(stage_notice(7, NULL)->at - first, 7 * 86400);
    /* Two days on, two more, and the two that came. */
    stage_time(&(os_time_t){2026, 12, 19, 5, 14, 5, 0, 60});
    reopen("en");
    CHECK_EQ(waiting(), 8);
    CHECK(stage_notice(9, NULL) && !stage_notice(10, NULL));

    /* When summer time begins the hour on the clock stays, and in UTC it moves. */
    fresh();
    stage_time(&(os_time_t){2027, 3, 27, 5, 14, 5, 0, 60});
    end_file("/calendar/calendar.ics");
    reopen("en");
    CHECK(stage_notice(0, NULL)->at % 86400 == (4 * 60 + 50) * 60);
    fresh();
    stage_time(&(os_time_t){2027, 3, 26, 4, 14, 5, 0, 60});
    end_file("/calendar/calendar.ics");
    reopen("en");
    CHECK(stage_notice(0, NULL)->at % 86400 == (5 * 60 + 50) * 60);
    CHECK(stage_notice(1, NULL)->at % 86400 == (4 * 60 + 50) * 60);

    /* Muted: nothing waits, and the app works. */
    fresh();
    stage_mute(true);
    end_file("/calendar/calendar.ics");
    reopen("en");
    CHECK_EQ(waiting(), 0);
    stage_mute(false);
    reopen("en");
    CHECK_EQ(waiting(), 8);

    /* No clock: the app cannot say when. */
    fresh();
    stage_time(NULL);
    end_file("/calendar/calendar.ics");
    reopen("en");
    CHECK_EQ(waiting(), 0);
}

/* --- When something is missing --- */

static void trouble(void)
{
    /* A notice must leave the selected day visible in the fifth or sixth week. */
    for (int march = 0; march < 2; march++) {
        fresh();
        stage_time(&(os_time_t){2026, march ? 3 : 12, 30, march ? 0 : 2, 14, 5, 0, 60});
        stage_card_in(false);
        open_in("pl");
        stage_wait(6000);
        CHECK(stage_picture(march ? "no-card-six-weeks" : "no-card-five-weeks"));
        stage_close();
    }

    /* No card. */
    fresh();
    stage_card_in(false);
    open_in("pl");
    CHECK(stage_picture("no-card-pl"));
    stage_type("jutro basen");
    enter(0, 0);
    CHECK(stage_picture("not-saved-pl"));
    /* The line stays, and works once the card is back. */
    stage_card_in(true);
    enter(1, 0);
    CHECK(strstr(stage_file_text("/calendar/calendar.ics"), "SUMMARY:Basen"));
    stage_close();

    /* A full card leaves the old file whole. */
    fresh();
    stage_file("/calendar/calendar.ics", repeating);
    open_in("en");
    stage_card_space(0);
    stage_type("tomorrow lunch");
    enter(0, 0);
    CHECK(!strcmp(stage_file_text("/calendar/calendar.ics"), repeating));
    CHECK(!stage_file_text("/calendar/calendar.new"));
    stage_close();

    /* A swap cut short is repaired: with the old file the new one goes, without it it stays. */
    fresh();
    stage_file("/calendar/calendar.ics", repeating);
    stage_file("/calendar/calendar.new", "BEGIN:VCALENDAR\r\nBEGIN:VEV");
    open_in("en");
    CHECK(!stage_file_text("/calendar/calendar.new"));
    CHECK(!strcmp(stage_file_text("/calendar/calendar.ics"), repeating));
    stage_close();
    os_remove("/calendar/calendar.ics");
    stage_file("/calendar/calendar.new", repeating);
    open_in("en");
    CHECK(!stage_file_text("/calendar/calendar.new"));
    CHECK(!strcmp(stage_file_text("/calendar/calendar.ics"), repeating));
    stage_close();

    /* No clock: what needs today says so, a date with a year still works. */
    fresh();
    stage_file("/calendar/calendar.ics", repeating);
    stage_time(NULL);
    open_in("en");
    stage_type("tue swim");
    CHECK(stage_picture("no-clock-add"));
    keys(OS_KEY_BACKSPACE, 8);
    stage_type("1.02.2027 swim");
    enter(1, 0);
    CHECK(strstr(stage_file_text("/calendar/calendar.ics"), "DTSTART;VALUE=DATE:20270201"));
    stage_close();
    CHECK(!stage_home_card());

    /* A delete that fails says so, and the event stays. */
    fresh();
    stage_file("/calendar/calendar.ics", repeating);
    open_in("pl");
    keys(OS_KEY_TAB, 2);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_card_in(false);
    enter(0, 0);
    CHECK(stage_picture("not-deleted-pl"));
    stage_card_in(true);
    CHECK(!strcmp(stage_file_text("/calendar/calendar.ics"), repeating));
    stage_close();

    /* A rule it does not know shows the first day, and says so. */
    fresh();
    begin_file();
    add("BEGIN:VEVENT\r\nUID:odd@example.com\r\nDTSTART:20261217T150000\r\n"
        "DTEND:20261217T160000\r\nRRULE:FREQ=HOURLY;INTERVAL=5\r\nSUMMARY:Leki\r\n"
        "COLOR:red\r\nEND:VEVENT\r\n");
    end_file("/calendar/calendar.ics");
    open_in("pl");
    keys(OS_KEY_TAB, 2);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("odd-rule-pl"));
    stage_close();

    /* More files than it keeps. */
    fresh();
    for (int i = 0; i < 9; i++) {
        char path[64];
        begin_file();
        event(18 + i % 3, "", 0, "Holiday", "");
        snprintf(path, sizeof path, "/calendar/team %d.ics", i);
        end_file(path);
    }
    open_in("en");
    CHECK(stage_picture("files-en"));
    stage_close();

    /* Broken files and saved values. */
    fresh();
    stage_file("/calendar/calendar.ics", "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nSUMMARY:No start\r\n"
                                         "END:VEVENT\r\nBEGIN:VEVENT\r\nDTSTART:2026");
    stage_bytes("/calendar/empty.ics", "", 0);
    stage_bytes("/calendar/zeros.ics", "\0\0\0\xff\xfe", 5);
    os_save("place", "\x01", 1);
    open_in("pl");
    CHECK(stage_picture("broken-pl"));
    /* A key puts the notice away, so the last week shows. It comes back when the app opens. */
    stage_press(' ', 0);
    CHECK(stage_picture("broken-away"));
    stage_close();
    open_in("pl");
    CHECK(stage_picture("broken-pl"));
    /* A new event after the cut line starts on a line of its own, and the broken events of
     * calendar.ics count once however often it is read again. */
    for (int i = 0; i < 2; i++) {
        stage_type(i ? "jutro kino" : "jutro basen");
        enter(1, 0);
    }
    CHECK(strstr(stage_file_text("/calendar/calendar.ics"), "DTSTART:2026\r\nBEGIN:VEVENT\r\n"));
    CHECK(stage_picture("broken-added-pl"));
    stage_close();

    /* The same without END:VCALENDAR at the end of a whole event. */
    fresh();
    stage_file("/calendar/calendar.ics", "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\n"
                                         "DTSTART:20261218T100000\r\nSUMMARY:A\r\nEND:VEVENT");
    open_in("pl");
    stage_type("jutro basen");
    enter(1, 0);
    CHECK(strstr(stage_file_text("/calendar/calendar.ics"), "END:VEVENT\r\nBEGIN:VEVENT\r\n"));
    stage_close();
}

/* An occurrence of a repeating event moved or cancelled by an event with RECURRENCE-ID, before or
 * after the repeating one in the file. */
static void moved(void)
{
    static const char master[] =
        "BEGIN:VEVENT\r\nUID:swim@example.com\r\nDTSTART:20261208T183000\r\n"
        "DTEND:20261208T193000\r\nRRULE:FREQ=WEEKLY\r\nSUMMARY:Basen\r\nEND:VEVENT\r\n";
    static const char changes[] =
        "BEGIN:VEVENT\r\nUID:swim@example.com\r\nRECURRENCE-ID:20261222T183000\r\n"
        "DTSTART:20261223T190000\r\nDTEND:20261223T200000\r\nSUMMARY:Basen później\r\n"
        "END:VEVENT\r\nBEGIN:VEVENT\r\nUID:swim@example.com\r\n"
        "RECURRENCE-ID:20261229T183000\r\nSTATUS:CANCELLED\r\nDTSTART:20261229T183000\r\n"
        "DTEND:20261229T193000\r\nSUMMARY:Basen\r\nEND:VEVENT\r\n"
        "BEGIN:VEVENT\r\nUID:other@example.com\r\nRECURRENCE-ID:20261229T183000\r\n"
        "DTSTART:20261229T120000\r\nDTEND:20261229T130000\r\nSUMMARY:Obiad\r\nEND:VEVENT\r\n";
    for (int order = 0; order < 2; order++) {
        fresh();
        begin_file();
        add(order ? changes : master);
        add(order ? master : changes);
        end_file("/calendar/calendar.ics");
        open_in("pl");
        keys(OS_KEY_TAB, 2);
        CHECK(stage_picture("moved-pl"));
        stage_close();
    }
}

/* Three years away, where memory no longer holds today. */
static void far_away(void)
{
    /* Looking there leaves the card on the home screen alone. */
    fresh();
    begin_file();
    event(18, "10:00", 60, "Dentysta", "red");
    add("BEGIN:VEVENT\r\nUID:far@example.com\r\nDTSTART:20300110T100000\r\n"
        "DTEND:20300110T110000\r\nSUMMARY:Kongres\r\nEND:VEVENT\r\n");
    end_file("/calendar/calendar.ics");
    open_in("pl");
    keys(OS_KEY_DOWN, 160);
    stage_wait(200);
    stage_close();
    const os_card_t *home = stage_home_card();
    CHECK(home && !strcmp(home->title, "Dentysta"));

    /* A change left open there is still a change on the next day. */
    open_in("pl");
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_type(" 2");
    stage_close();
    stage_time(&(os_time_t){2026, 12, 18, 4, 9, 0, 0, 60});
    open_in("pl");
    keep_own();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(200);
    stage_close();
    CHECK(own_kept(0, 1));
    const char *text = stage_file_text("/calendar/calendar.ics");
    const char *first = strstr(text, "SUMMARY:Kongres");
    CHECK(first && !strncmp(first, "SUMMARY:Kongres 2\r\n", 19));
    CHECK(first && !strstr(first + 1, "SUMMARY:Kongres"));
}

/* --- Writing only on top of the whole file as it is now --- */

static const char dentist[] = "BEGIN:VEVENT\r\nUID:a@example.com\r\nDTSTART:20261217T150000\r\n"
                              "DTEND:20261217T160000\r\nSUMMARY:Aaaa\r\nEND:VEVENT\r\n";
static const char other[] = "BEGIN:VEVENT\r\nUID:b@example.com\r\nDTSTART:20261217T170000\r\n"
                            "DTEND:20261217T180000\r\nSUMMARY:Bbbb\r\nEND:VEVENT\r\n";

/* Aaaa and Bbbb today, then `fillers` events in 2025, which take some steps to read. */
static void own_with(int fillers, bool swapped)
{
    begin_file();
    add(swapped ? other : dentist);
    add(swapped ? dentist : other);
    for (int i = 0; i < fillers; i++) {
        char text[200];
        snprintf(text, sizeof text,
                 "BEGIN:VEVENT\r\nUID:%d@example.com\r\nDTSTART:2025%02d%02dT100000\r\n"
                 "DURATION:PT1H\r\nSUMMARY:Shift %d\r\nEND:VEVENT\r\n",
                 i, 1 + i % 12, 1 + i % 28, i);
        add(text);
    }
    end_file(own);
}

enum { ADD_ONE, CHANGE_ONE, DELETE_ONE };

/* Enter, with time to read the files again first. */
static void enter_late(int delta, int changed)
{
    keep_own();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1500);
    CHECK(own_kept(delta, changed));
}

/* From the month view: a new event, a new title for Aaaa, or Aaaa deleted. */
static void act(int what)
{
    if (what == ADD_ONE) {
        stage_type("jutro 18 basen");
        enter_late(1, 0);
        /* Inside the calendar, before its end. */
        size_t size;
        const char *data = card_file(own, &size);
        CHECK(data && size > 15 && !memcmp(data + size - 15, "END:VCALENDAR\r\n", 15));
        return;
    }
    keys(OS_KEY_TAB, 2);
    stage_press(OS_KEY_ENTER, 0);
    if (what == CHANGE_ONE) {
        stage_press(OS_KEY_ENTER, 0);
        keys(OS_KEY_BACKSPACE, 4);
        stage_type("Cccc");
        enter_late(0, 1);
    } else {
        stage_press(OS_KEY_BACKSPACE, 0);
        stage_press(OS_KEY_RIGHT, 0);
        enter_late(-1, 1);
    }
    const char *text = stage_file_text(own);
    CHECK(text && !strstr(text, "SUMMARY:Aaaa") && strstr(text, "SUMMARY:Bbbb"));
}

static void card_trouble(void)
{
    for (int what = ADD_ONE; what <= DELETE_ONE; what++) {
        /* Opened without the card, which comes back before Enter. */
        fresh();
        own_with(0, false);
        stage_card_in(false);
        open_in("pl");
        stage_card_in(true);
        /* Its events come with the next look at the card. */
        if (what != ADD_ONE)
            stage_wait(2500);
        act(what);
        stage_close();

        /* The card pulled while calendar.ics is read, and put back. */
        fresh();
        own_with(600, false);
        stage_language("pl");
        stage_open(&app_calendar);
        stage_wait(30);
        stage_card_in(false);
        stage_wait(30);
        stage_card_in(true);
        act(what);
        stage_close();

        /* Written elsewhere while the app is open: the same length in another order, or longer. */
        for (int longer = 0; longer < 2; longer++) {
            fresh();
            own_with(0, false);
            open_in("pl");
            stage_wait(2000);
            own_with(longer, true);
            act(what);
            stage_close();
        }

        /* A listing cut short before calendar.ics came. */
        fresh();
        for (int i = 0; i < 40; i++) {
            char path[64];
            snprintf(path, sizeof path, "/calendar/note %d.txt", i);
            stage_file(path, "x");
        }
        own_with(0, false);
        stage_language("pl");
        stage_open(&app_calendar);
        stage_card_in(false);
        stage_wait(30);
        stage_card_in(true);
        act(what);
        stage_close();

        /* calendar.ics as the card spells it. */
        fresh();
        own = "/calendar/Calendar.ics";
        own_with(0, false);
        open_in("pl");
        act(what);
        CHECK(!stage_file_text("/calendar/calendar.ics"));
        stage_close();
        own = "/calendar/calendar.ics";
    }

    /* Without the card it looks again every 2 s: the events come, and the line stays. */
    fresh();
    month_events();
    stage_card_in(false);
    open_in("pl");
    stage_card_in(true);
    stage_wait(2500);
    CHECK(stage_picture("month-pl"));
    stage_close();
    fresh();
    own_with(0, false);
    stage_card_in(false);
    open_in("pl");
    stage_type("jutro 18 ba");
    stage_card_in(true);
    stage_wait(2500);
    stage_type("sen");
    enter(1, 0);
    CHECK(strstr(stage_file_text(own), "SUMMARY:Basen\r\n"));
    stage_close();
}

/* An occurrence with an event of its own has the UID, the title and here even the time of the
 * repeating one. A change of it must never reach the whole series. */
static void one_of_series(void)
{
    static const char series[] =
        "BEGIN:VEVENT\r\nUID:s@example.com\r\nDTSTART:20261217T183000\r\n"
        "DTEND:20261217T193000\r\nRRULE:FREQ=WEEKLY\r\nSUMMARY:Aaaa\r\nEND:VEVENT\r\n";
    static const char single[] =
        "BEGIN:VEVENT\r\nUID:s@example.com\r\nRECURRENCE-ID:20261217T183000\r\n"
        "DTSTART:20261217T183000\r\nDTEND:20261217T193000\r\nLOCATION:Hala\r\n"
        "SUMMARY:Aaaa\r\nEND:VEVENT\r\n";
    enum { SAME_FILE, MOVED_DOWN, GONE, OPENED_AGAIN };
    for (int round = 0; round < 16; round++) {
        bool first = round & 1, change = round & 2;
        int how = round / 4;
        if (how == OPENED_AGAIN && !change)
            continue; /* Only a line is kept, not a question. */
        fresh();
        begin_file();
        add(first ? single : series);
        add(first ? series : single);
        end_file(own);
        open_in("pl");
        keys(OS_KEY_TAB, 2);
        stage_press(OS_KEY_ENTER, 0);
        if (change) {
            stage_press(OS_KEY_ENTER, 0);
            keys(OS_KEY_BACKSPACE, 4);
            stage_type("Cccc");
        } else {
            stage_press(OS_KEY_BACKSPACE, 0);
            stage_press(OS_KEY_RIGHT, 0);
        }
        if (how == MOVED_DOWN || how == GONE) {
            /* Written elsewhere in the meantime. */
            stage_wait(2000);
            begin_file();
            add(other);
            if (how == GONE || !first)
                add(series);
            if (how != GONE)
                add(single);
            if (how != GONE && first)
                add(series);
            end_file(own);
        } else if (how == OPENED_AGAIN) {
            stage_close();
            open_in("pl");
        }
        if (how == GONE)
            enter_late(0, 0);
        else
            enter_late(change ? 0 : -1, 1);
        const char *text = stage_file_text(own);
        CHECK(text && strstr(text, series));
        CHECK(!text || !strstr(text, single));
        stage_close();
    }
}

/* Two events that nothing but their place tells apart: the one in the same place goes, and none
 * once the file has changed. */
static void twins(void)
{
    static const char twin[] = "BEGIN:VEVENT\r\nDTSTART:20261217T150000\r\n"
                               "DTEND:20261217T160000\r\nSUMMARY:Aaaa\r\nEND:VEVENT\r\n";
    for (int changed = 0; changed < 2; changed++) {
        fresh();
        begin_file();
        add(twin);
        add(twin);
        end_file(own);
        open_in("pl");
        keys(OS_KEY_TAB, 2);
        stage_press(OS_KEY_ENTER, 0);
        stage_press(OS_KEY_BACKSPACE, 0);
        stage_press(OS_KEY_RIGHT, 0);
        if (changed) {
            stage_wait(2000);
            begin_file();
            add(other);
            add(twin);
            add(twin);
            end_file(own);
        }
        stage_press(OS_KEY_ENTER, 0);
        stage_wait(1500);
        size_t size;
        const char *data = card_file(own, &size);
        CHECK_EQ(events_in(data, size), changed ? 3 : 1);
        stage_close();
    }
}

/* A swap cut short between its two steps leaves calendar.new as the only copy. */
static void only_new(void)
{
    for (int closed = 0; closed < 2; closed++) {
        fresh();
        own_with(0, false);
        size_t size;
        const char *data = card_file(own, &size);
        stage_bytes("/calendar/calendar.new", data, size);
        os_remove(own);
        /* The card comes back with the app open. */
        stage_card_in(false);
        open_in("pl");
        stage_card_in(true);
        stage_type("jutro 18 basen");
        stage_press(OS_KEY_ENTER, 0);
        if (closed) {
            /* Closed while the change waits for the files. */
            stage_close();
            open_in("pl");
            stage_press(OS_KEY_ENTER, 0);
        }
        stage_wait(1500);
        const char *text = stage_file_text(own);
        CHECK(text && strstr(text, "SUMMARY:Aaaa") && strstr(text, "SUMMARY:Bbbb") &&
              strstr(text, "SUMMARY:Basen"));
        CHECK(!stage_file_text("/calendar/calendar.new"));
        stage_close();
    }
}

/* The steps of a swap, failing on demand, in the order they were taken. */
static char swap_log[64];
static int swap_fail; /* 1: the removal fails, 2: the renames fail. */

static bool fake_remove(const char *path)
{
    (void)path;
    strcat(swap_log, "remove ");
    return swap_fail != 1;
}

static bool fake_rename(const char *from, const char *to)
{
    (void)from;
    (void)to;
    strcat(swap_log, "rename ");
    return swap_fail != 2;
}

static void swaps(void)
{
    static const cal_steps_t steps = {fake_remove, fake_rename};
    static const struct {
        int fail, result;
        const char *log;
    } cases[] = {
        {0, SWAPPED, "remove rename "},
        {1, OLD_KEPT, "remove "},
        {2, NEW_KEPT, "remove rename rename "},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        swap_log[0] = 0;
        swap_fail = cases[i].fail;
        CHECK_EQ(cal_swap(&steps, "/calendar/calendar.new", "/calendar/calendar.ics"),
                 cases[i].result);
        CHECK(!strcmp(swap_log, cases[i].log));
    }
}

/* Numbers from a file at their extremes, under the sanitizers. */
static void follow(void *context, const cal_found_t *found)
{
    int32_t at;
    int *n = context;
    int32_t from = found->event.start / DAY - 400;
    for (int k = 0; k < 20 && cal_next(&found->event, found->exdates, from, &at); k++)
        from = at / DAY - (at % DAY < 0) + 1;
    (*n)++;
}

static void extremes(void)
{
    static const char *const numbers[] = {
        "0",       "1",       "9",          "255",        "256",        "999999",
        "1000000", "9999999", "2147483647", "2147483648", "4294967296", "99999999999",
        "-1",      "",        "1900",       "4000",       "4001",       "0001",
    };
    static const char *const forms[] = {
        "DURATION:P%sW",
        "DURATION:P%sD",
        "DURATION:PT%sH%sM",
        "DURATION:P%sDT%sH",
        "RRULE:FREQ=DAILY;INTERVAL=%s;COUNT=%s",
        "RRULE:FREQ=WEEKLY;BYDAY=%sMO,%sFR",
        "RRULE:FREQ=MONTHLY;BYMONTHDAY=%s;COUNT=%s",
        "RRULE:FREQ=YEARLY;INTERVAL=%s;BYMONTH=%s",
        "DTSTART:%s1231T235959Z",
        "DTEND:%s0101",
        "RRULE:FREQ=DAILY;UNTIL=%s0101T000000Z",
        "EXDATE:%s1231,%s0101",
        "DTSTART;VALUE=DATE:%s0229",
        "DTSTART:%s%sT120000",
        "RECURRENCE-ID:%s0101T%s",
    };
    enum { NUMBERS = sizeof numbers / sizeof *numbers, FORMS = sizeof forms / sizeof *forms };
    char text[2048], line[256];
    int seen = 0;
    uint32_t seed = 7;
    cal_reader_t r = {.found = follow, .context = &seen};
    cal_read_start(&r);
    for (int event = 0; event < 3000; event++) {
        size_t n =
            (size_t)snprintf(text, sizeof text, "BEGIN:VEVENT\r\nDTSTART:20261217T100000\r\n");
        for (int k = 0; k < 4; k++) {
            seed = seed * 1103515245u + 12345u;
            const char *a = numbers[(seed >> 8) % NUMBERS], *b = numbers[(seed >> 16) % NUMBERS];
            snprintf(line, sizeof line, forms[(seed >> 24) % FORMS], a, b);
            n += (size_t)snprintf(text + n, sizeof text - n, "%s\r\n", line);
        }
        n += (size_t)snprintf(text + n, sizeof text - n, "END:VEVENT\r\n");
        cal_read(&r, text, n);
    }
    cal_read_end(&r);
    CHECK(seen > 0);
}

/* A change left open when the app closed applies only to the event it began with. */
static void reopened(void)
{
    static const char a[] = "BEGIN:VEVENT\r\nUID:a@example.com\r\nDTSTART:20261218T100000\r\n"
                            "DTEND:20261218T110000\r\nSUMMARY:Aaaa\r\nEND:VEVENT\r\n";
    static const char b[] = "BEGIN:VEVENT\r\nUID:b@example.com\r\nDTSTART:20261218T120000\r\n"
                            "DTEND:20261218T130000\r\nSUMMARY:Bbbb\r\nEND:VEVENT\r\n";
    static const char d[] = "BEGIN:VEVENT\r\nUID:d@example.com\r\nDTSTART:20261218T100000\r\n"
                            "DTEND:20261218T110000\r\nSUMMARY:Dddd\r\nEND:VEVENT\r\n";
    /* As it was, the two events swapped, and the first one replaced by another. */
    for (int swap = 0; swap < 3; swap++) {
        fresh();
        begin_file();
        add(a);
        add(b);
        end_file("/calendar/calendar.ics");
        open_in("pl");
        keys(OS_KEY_TAB, 2);
        stage_press(OS_KEY_ENTER, 0);
        stage_press(OS_KEY_ENTER, 0);
        keys(OS_KEY_BACKSPACE, 4);
        stage_type("Cccc");
        stage_close();
        /* Meanwhile the file is written elsewhere: the changed event is found by its UID, title
         * and start, wherever it is now, or the line becomes a new event. */
        if (swap) {
            begin_file();
            add(b);
            add(swap == 1 ? a : d);
            end_file("/calendar/calendar.ics");
        }
        open_in("pl");
        CHECK(stage_typing());
        if (!swap) {
            /* Esc goes back to the event, as it was. */
            stage_wait(100);
            stage_press(OS_KEY_ESC, 0);
            CHECK(stage_picture("restored-pl"));
            stage_press(OS_KEY_ENTER, 0);
            keys(OS_KEY_BACKSPACE, 4);
            stage_type("Cccc");
        }
        enter(swap == 2, swap != 2);
        const char *text = stage_file_text("/calendar/calendar.ics");
        CHECK(strstr(text, "SUMMARY:Cccc") && strstr(text, "SUMMARY:Bbbb"));
        CHECK(!strstr(text, "SUMMARY:Aaaa") && (swap == 2) == !!strstr(text, "SUMMARY:Dddd"));
        stage_close();
    }
}

/* --- Every change, with the card failing at any step --- */

/* How a step fails: the card is pulled out, the call fails and does nothing, it does its work and
 * still says it failed, or the card is full from then on. */
enum { NO_FAULT, PULLED, FAILS, DONE_BUT_FAILS, FILLS, FAULT_KINDS };
enum { ANY_CALL, A_RENAME, A_REMOVE };

/* Calls of the kind `call` are counted from 1, and `times` of them fail from `at` on. */
typedef struct {
    int kind, call, at, times, steps;
    bool last; /* The last call is one that failed. */
} fault_t;

static fault_t fault;

static void fail_at(int kind, int call, int at, int times)
{
    fault = (fault_t){kind, call, at, times, 0, false};
}

static uint32_t luck;

static uint32_t roll(uint32_t n)
{
    luck = luck * 1664525u + 1013904223u;
    return (luck >> 8) % n;
}

/* Whether this call fails on its own. A pulled card or a full one fails it through the stage. */
static bool faulty(int call)
{
    fault.last = false;
    if (fault.kind == NO_FAULT || (fault.call && fault.call != call))
        return false;
    int step = ++fault.steps;
    if (step < fault.at || step >= fault.at + fault.times)
        return false;
    if (fault.kind == PULLED)
        stage_card_in(false);
    if (fault.kind == FILLS)
        stage_card_space(0);
    fault.last = fault.kind == FAILS || fault.kind == DONE_BUT_FAILS;
    return fault.last;
}

static bool done_anyway(void)
{
    return fault.kind == DONE_BUT_FAILS;
}

static os_error_t fault_error(void)
{
    return fault.last ? OS_FAILED : os_error();
}

static os_file_t *fault_open(const char *path, os_mode_t mode)
{
    if (!faulty(ANY_CALL))
        return os_open(path, mode);
    if (done_anyway()) {
        os_file_t *f = os_open(path, mode);
        if (f)
            os_close(f);
    }
    return NULL;
}

static cal_t *opened_app;
static bool garbled; /* The bytes a change copies say Aaab where the file says Aaaa. */

static size_t fault_read(os_file_t *f, void *data, size_t size)
{
    size_t got = os_read(f, data, faulty(ANY_CALL) ? size / 2 : size);
    char *bytes = data;
    for (size_t i = 0; garbled && f == opened_app->job.from && i + 12 <= got; i++)
        if (!memcmp(bytes + i, "SUMMARY:Aaaa", 12))
            bytes[i + 11] = 'b';
    return got;
}

static bool fault_write(os_file_t *f, const void *data, size_t size)
{
    if (!faulty(ANY_CALL))
        return os_write(f, data, size);
    os_write(f, data, done_anyway() ? size : size / 2);
    return false;
}

static bool fault_seek(os_file_t *f, uint32_t position)
{
    return !faulty(ANY_CALL) && os_seek(f, position);
}

static bool fault_close(os_file_t *f)
{
    bool failed = faulty(ANY_CALL);
    return os_close(f) && !failed;
}

static os_folder_t *fault_folder_open(const char *path)
{
    return faulty(ANY_CALL) ? NULL : os_folder_open(path);
}

static bool fault_folder_next(os_folder_t *folder, os_entry_t *entry)
{
    return !faulty(ANY_CALL) && os_folder_next(folder, entry);
}

static bool fault_look(const char *path, os_entry_t *entry)
{
    return !faulty(ANY_CALL) && os_look(path, entry);
}

static bool fault_make_folder(const char *path)
{
    if (!faulty(ANY_CALL))
        return os_make_folder(path);
    if (done_anyway())
        os_make_folder(path);
    return false;
}

static bool fault_rename(const char *from, const char *to)
{
    if (!faulty(A_RENAME))
        return os_rename(from, to);
    if (done_anyway())
        os_rename(from, to);
    return false;
}

static bool fault_remove(const char *path)
{
    if (!faulty(A_REMOVE))
        return os_remove(path);
    if (done_anyway())
        os_remove(path);
    return false;
}

static void open_with_faults(void *app, int64_t now)
{
    opened_app = app;
    open(app, now);
}

static const os_app_t with_faults = {SUMIOS_API, sizeof(cal_t), open_with_faults, close, key, draw};

/* A calendar as programs of several kinds write it, made of blocks that the test keeps track of:
 * the head, the events and the tail. */
enum { BLOCKS_MAX = 40, BLOCK_SIZE = 2048 };

typedef struct {
    int count;
    size_t size[BLOCKS_MAX];
    char text[BLOCKS_MAX][BLOCK_SIZE];
} blocks_t;

typedef struct {
    const char *nl;
    char *out;
    size_t n;
} writer_t;

/* One line, folded after 75 bytes. */
static void line_to(writer_t *w, const char *line)
{
    size_t size = strlen(line), at = 0, fold = 75;
    while (size - at > fold) {
        memcpy(w->out + w->n, line + at, fold);
        w->n += fold;
        w->n +=
            (size_t)snprintf(w->out + w->n, BLOCK_SIZE - w->n, "%s%c", w->nl, roll(2) ? ' ' : '\t');
        at += fold;
        fold = 74;
    }
    w->n += (size_t)snprintf(w->out + w->n, BLOCK_SIZE - w->n, "%s%s", line + at, w->nl);
}

static void when_to(writer_t *w, const char *name, int32_t day, int minute, int form)
{
    static const char *const params[] = {"", ";TZID=Europe/Warsaw", ";TZID=\"Custom; zone:1\"",
                                         ";TZID=Nowhere/Unknown", ""};
    char line[160];
    int y, m, d;
    cal_date(day, &y, &m, &d);
    if (minute < 0)
        snprintf(line, sizeof line, "%s;VALUE=DATE:%04d%02d%02d", name, y, m, d);
    else
        snprintf(line, sizeof line, "%s%s:%04d%02d%02dT%02d%02d00%s", name, params[form % 5], y, m,
                 d, minute / 60, minute % 60, form % 5 == 4 ? "Z" : "");
    line_to(w, line);
}

/* An event. The same `look` and `number` of the same width give a block of the same size. */
static size_t event_block(char *out, uint32_t look, int number, int32_t day, int32_t replaces,
                          const char *nl)
{
    static const char *const titles[] = {
        "Basen",
        "Spotkanie zespołu",
        "Kawa\\, ciastka",
        "Lekarz; pokój 12",
        "Dentysta",
        "Urodziny Oli",
        "Przegląd \"auta\"",
        "Bardzo długi tytuł wydarzenia, który ma znacznie więcej niż siedemdziesiąt pięć bajtów "
        "i jeszcze trochę, żeby był złamany kilka razy w pliku zapisanym przez kogoś innego, a "
        "potem jeszcze dłuższy niż wszystko, co aplikacja trzyma w pamięci: dwieście pięćdziesiąt "
        "sześć bajtów i dalej",
    };
    static const char *const rules[] = {
        "RRULE:FREQ=WEEKLY;BYDAY=MO,WE;UNTIL=20270301T000000Z",
        "RRULE:FREQ=DAILY;COUNT=5",
        "RRULE:FREQ=YEARLY",
        "RRULE:FREQ=MONTHLY;BYDAY=-1FR",
        "RRULE:FREQ=WEEKLY;INTERVAL=2;WKST=SU",
    };
    static const char *const others[] = {
        "DTSTAMP:20261201T101010Z",
        "SEQUENCE:3",
        "LOCATION:ul. Długa 5\\, Warszawa",
        "ATTENDEE;CN=\"Nowak, Ewa\";ROLE=REQ-PARTICIPANT;PARTSTAT=ACCEPTED:mailto:ewa@example."
        "com",
        "X-EXAMPLE-CONFERENCE:https://meet.example.com/abc-defg-hij",
        "X-EXAMPLE-BUSYSTATUS:BUSY",
        "X-EXAMPLE-STRUCTURED-LOCATION;VALUE=URI;X-TITLE=\"Dom: tu\":geo:52.1,21.0",
        "X-A-PROPERTY-NAME-LONGER-THAN-FORTY-BYTES-FROM-SOME-PROGRAM:1",
        "DESCRIPTION:Pierwsza linia\\nDruga linia z przecinkiem\\, średnikiem\\; i dalej "
        "tekst, który na pewno nie zmieści się w jednej linii pliku",
        "STATUS:CONFIRMED",
        "COLOR:crimson",
        "CATEGORIES:Praca,Dom",
        "RDATE;VALUE=DATE:20270105,20270112",
        "BEGIN:VALARM\nTRIGGER:-PT10M\nACTION:DISPLAY\nDESCRIPTION:Przypomnienie\nSUMMARY:"
        "Alarm\nEND:VALARM",
    };
    uint32_t saved = luck;
    luck = look;
    char line[600];
    writer_t w = {nl, out, 0};
    line_to(&w, "BEGIN:VEVENT");
    if (roll(10)) {
        snprintf(line, sizeof line, "UID:gen-%03d-%u@example.com", number, look % 1000);
        line_to(&w, line);
    }
    int minute = roll(4) ? (int)roll(24) * 60 + (int)roll(4) * 15 : -1, form = (int)roll(5);
    when_to(&w, "DTSTART", day, minute, form);
    if (replaces != NO_DAY)
        when_to(&w, "RECURRENCE-ID", replaces, minute, form);
    int ends = (int)roll(3);
    if (ends == 0 && minute >= 0)
        when_to(&w, "DTEND", day + (minute + 150 >= DAY), (minute + 150) % DAY, form);
    if (ends == 0 && minute < 0)
        when_to(&w, "DTEND", day + 1 + (int)roll(3), -1, 0);
    if (ends == 1)
        line_to(&w, minute < 0 ? "DURATION:P2D" : "DURATION:PT1H30M");
    if (replaces == NO_DAY && !roll(3)) {
        line_to(&w, rules[roll(5)]);
        if (roll(2))
            when_to(&w, "EXDATE", day + 7, minute, form);
    }
    snprintf(line, sizeof line, "SUMMARY:%s %03d", titles[roll(8)], number);
    line_to(&w, line);
    for (int k = (int)roll(6); k > 0; k--) {
        const char *extra = others[roll(sizeof others / sizeof *others)];
        if (!strchr(extra, '\n')) {
            line_to(&w, extra);
            continue;
        }
        for (const char *from = extra; *from;) {
            const char *end = strchr(from, '\n');
            size_t size = end ? (size_t)(end - from) : strlen(from);
            snprintf(line, sizeof line, "%.*s", (int)size, from);
            line_to(&w, line);
            from += size + (end != NULL);
        }
    }
    line_to(&w, "END:VEVENT");
    luck = saved;
    return w.n;
}

/* The days most events are on, and some that are hard. */
static int32_t some_day(void)
{
    static const int dates[][3] = {
        {2028, 2, 29}, {2026, 12, 28}, {2027, 1, 3},  {2026, 12, 31},
        {2027, 3, 28}, {2026, 10, 25}, {2024, 2, 29}, {2030, 6, 1},
    };
    if (roll(4))
        return cal_day(2026, 12, 17) - 40 + (int32_t)roll(80);
    const int *d = dates[roll(8)];
    return cal_day(d[0], d[1], d[2]);
}

static void make_calendar(blocks_t *b)
{
    static const char *const heads[] = {
        "BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:-//Example//Calendar 1.0//EN\nCALSCALE:"
        "GREGORIAN\nMETHOD:PUBLISH\nX-WR-CALNAME:Rodzina\nX-WR-TIMEZONE:Europe/Warsaw\n",
        "BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:-//Example//Desktop 16.0//EN\nBEGIN:VTIMEZONE\n"
        "TZID:Europe/Warsaw\nBEGIN:STANDARD\nDTSTART:16011028T030000\nRRULE:FREQ=YEARLY;BYDAY="
        "-1SU;BYMONTH=10\nTZOFFSETFROM:+0200\nTZOFFSETTO:+0100\nEND:STANDARD\nBEGIN:DAYLIGHT\n"
        "DTSTART:16010325T020000\nRRULE:FREQ=YEARLY;BYDAY=-1SU;BYMONTH=3\nTZOFFSETFROM:+0100\n"
        "TZOFFSETTO:+0200\nEND:DAYLIGHT\nEND:VTIMEZONE\n",
        "BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:-//Example//Phone 9//EN\n",
    };
    const char *nl = roll(4) ? "\r\n" : "\n";
    bool bom = !roll(6);
    b->count = 0;
    writer_t w = {nl, b->text[0], 0};
    if (bom)
        w.n += (size_t)snprintf(w.out, BLOCK_SIZE, "\xEF\xBB\xBF");
    const char *head = heads[roll(3)];
    for (const char *from = head; *from;) {
        const char *end = strchr(from, '\n');
        char line[200];
        snprintf(line, sizeof line, "%.*s", (int)(end - from), from);
        line_to(&w, line);
        from = end + 1;
    }
    b->size[b->count++] = w.n;
    int events = 2 + (int)roll(20);
    for (int i = 0; i < events && b->count < BLOCKS_MAX - 3; i++) {
        uint32_t look = luck;
        roll(2);
        int32_t day = some_day();
        b->size[b->count] = event_block(b->text[b->count], look, b->count, day, NO_DAY, nl);
        b->count++;
        /* One of the same size, or one that moves a day of this one. */
        if (!roll(4)) {
            b->size[b->count] = event_block(b->text[b->count], look, b->count, day + 1, NO_DAY, nl);
            b->count++;
        } else if (!roll(4)) {
            b->size[b->count] =
                event_block(b->text[b->count], look, b->count - 1, day + 7, day, nl);
            b->count++;
        }
    }
    /* The end of the calendar, with or without its line end, or missing with the last event cut
     * after END:VEVENT. */
    int tail = (int)roll(8);
    if (!tail && roll(2))
        b->size[b->count - 1] -= strlen(nl);
    b->size[b->count] = (size_t)snprintf(b->text[b->count], BLOCK_SIZE, "%s%s",
                                         tail ? "END:VCALENDAR" : "", tail > 1 ? nl : "");
    b->count++;
}

static size_t join(const blocks_t *b, char *out, size_t *at, int block)
{
    size_t n = 0;
    for (int i = 0; i < b->count; i++) {
        if (i == block)
            *at = n;
        memcpy(out + n, b->text[i], b->size[i]);
        n += b->size[i];
    }
    return n;
}

static char earlier[BLOCKS_MAX * BLOCK_SIZE];

static size_t common_start(const char *a, size_t an, const char *b, size_t bn)
{
    size_t n = 0;
    while (n < an && n < bn && a[n] == b[n])
        n++;
    return n;
}

static size_t common_end(const char *a, size_t an, const char *b, size_t bn)
{
    size_t n = 0;
    while (n < an && n < bn && a[an - 1 - n] == b[bn - 1 - n])
        n++;
    return n;
}

static int count_of(const char *data, size_t size, const char *bytes)
{
    int n = 0;
    for (size_t i = 0, k = strlen(bytes); i + k <= size; i++)
        n += !memcmp(data + i, bytes, k);
    return n;
}

/* The block of the event with `bytes` in it, from BEGIN:VEVENT to the end of the line of
 * END:VEVENT. False when there is not exactly one. */
static bool block_with(const char *data, size_t size, const char *bytes, size_t *at, size_t *end)
{
    size_t where = find_from(data, size, 0, bytes, strlen(bytes));
    if (where == SIZE_MAX || find_from(data, size, where + 1, bytes, strlen(bytes)) != SIZE_MAX)
        return false;
    *at = where;
    while (*at > 0 && memcmp(data + *at, "BEGIN:VEVENT", 12))
        (*at)--;
    *end = find_from(data, size, where, "END:VEVENT", 10);
    if (*end == SIZE_MAX)
        return false;
    while (*end < size && data[*end] != '\n')
        (*end)++;
    *end += *end < size;
    return true;
}

static bool replaced_line(const char *line)
{
    static const char *const names[] = {"SUMMARY", "DTSTART", "DTEND", "DURATION",
                                        "RRULE",   "COLOR",   "EXDATE"};
    for (int k = 0; k < 7; k++)
        if (!strncmp(line, names[k], strlen(names[k])))
            return true;
    return false;
}

static void count_found(void *context, const cal_found_t *found)
{
    (void)found;
    (*(int *)context)++;
}

/* Whether the bytes are exactly one event that the app can read. */
static bool one_event(const char *bytes, size_t size)
{
    int n = 0;
    cal_reader_t r = {.found = count_found, .context = &n};
    cal_read_start(&r);
    cal_read(&r, bytes, size);
    cal_read_end(&r);
    return n == 1 && !r.broken;
}

/* Whether `now` is `was` with at most the block [at, at + size) changed as `what` says: gone, in
 * its place a block that keeps every line not replaced, or for a new event one more block in
 * front of END:VCALENDAR or at the end. Every other byte stays. */
static bool only_touched(const char *was, size_t was_size, const char *now, size_t now_size,
                         int what, size_t at, size_t size)
{
    if (now_size == was_size && !memcmp(now, was, was_size))
        return true;
    if (what == NEW) {
        size_t from, end;
        if (!block_with(now, now_size, "SUMMARY:Basen\r\n", &from, &end))
            return false;
        /* What is left without it, and without the line end put in front of it when the last
         * line had none. */
        for (size_t extra = 0; extra <= 2 && extra <= from; extra += 2) {
            size_t cut = from - extra;
            if (now_size - (end - cut) == was_size && !memcmp(now, was, cut) &&
                !memcmp(now + end, was + cut, was_size - cut) &&
                (!extra || !memcmp(now + cut, "\r\n", 2)))
                return one_event(now + from, end - from);
        }
        return false;
    }
    if (common_start(was, was_size, now, now_size) < at ||
        common_end(was, was_size, now, now_size) < was_size - at - size ||
        now_size + size < was_size)
        return false;
    size_t middle = now_size + size - was_size;
    if (what == DELETE)
        return middle == 0;
    /* A changed event is still one event, with every line that was not replaced. */
    const char *m = now + at;
    if (middle < 12 || memcmp(m, "BEGIN:VEVENT", 12) || !one_event(m, middle))
        return false;
    bool skip = false;
    for (size_t from = at; from < at + size;) {
        const char *end = memchr(was + from, '\n', at + size - from);
        size_t line = end ? (size_t)(end - (was + from)) + 1 : at + size - from;
        if (was[from] != ' ' && was[from] != '\t')
            skip = replaced_line(was + from);
        if (!skip && find_from(m, middle, 0, was + from, line) == SIZE_MAX)
            return false;
        from += line;
    }
    return true;
}

static blocks_t blocks;

/* Two events of the same size trade places, or one gets a line more, as a computer might write
 * them while the app is open. The file keeps its time. Returns where `block` is now. */
static int written_elsewhere(blocks_t *b, int block)
{
    static char spare[BLOCK_SIZE];
    int how = (int)roll(3);
    for (int i = 1; how == 0 && i + 1 < b->count - 1; i++) {
        if (b->size[i] != b->size[i + 1] || (block != i && block != i + 1 && roll(2)))
            continue;
        memcpy(spare, b->text[i], b->size[i]);
        memcpy(b->text[i], b->text[i + 1], b->size[i]);
        memcpy(b->text[i + 1], spare, b->size[i]);
        return block == i ? i + 1 : block == i + 1 ? i : block;
    }
    if (how == 1 && b->count > 2) {
        int i = 1 + (int)roll((uint32_t)b->count - 2);
        const char *nl = strchr(b->text[i], '\n');
        size_t first = (size_t)(nl - b->text[i]) + 1, add = strlen("X-EXAMPLE-EDITED:1\r\n");
        memmove(b->text[i] + first + add, b->text[i] + first, b->size[i] - first);
        memcpy(b->text[i] + first, "X-EXAMPLE-EDITED:1\r\n", add);
        b->size[i] += add;
    }
    return block;
}

typedef struct {
    int changes, saved, said_not_but_saved;
} tally_t;

/* A generated calendar, one change made through the app's own functions, and a fault at a random
 * step. After the next start, which repairs a swap cut short, every byte not touched is there. */
static void one_change(uint32_t seed, tally_t *tally)
{
    blocks_t *b = &blocks;
    luck = seed;
    fresh();
    make_calendar(b);
    bool exists = roll(8);
    size_t at = 0;
    if (exists) {
        stage_bytes(own, earlier, join(b, earlier, &at, -1));
        if (!roll(6))
            stage_file("/calendar/calendar.new", "BEGIN:VCAL");
    }
    /* Sometimes the card fails while it is read first, and may come back late. */
    fail_at(roll(4) ? NO_FAULT : 1 + (int)roll(FAULT_KINDS - 1), ANY_CALL, 1 + (int)roll(12), 1);
    stage_language("pl");
    stage_open(&with_faults);
    stage_wait(300);
    stage_card_space(1u << 20);
    if (roll(2))
        stage_card_in(true);

    /* A new event, or a change or deletion of one that was read. */
    cal_t *c = opened_app;
    int mine[EVENTS_MAX], count = 0, chosen = -1, block = -1, what = NEW;
    for (int i = 0; i < c->count; i++)
        if (c->events[i].file == 0)
            mine[count++] = i;
    if (count && roll(4)) {
        chosen = mine[roll((uint32_t)count)];
        what = roll(2) ? CHANGE : DELETE;
        size_t place = 0;
        for (int i = 0; i < b->count; place += b->size[i++])
            block = place == c->events[chosen].at ? i : block;
        /* A reading cut short may end the last event it has before its line end. */
        CHECK(block > 0);
        if (block <= 0) {
            stage_close();
            return;
        }
    }
    if (exists && !roll(3)) {
        block = written_elsewhere(b, block);
        stage_bytes(own, earlier, join(b, earlier, &at, -1));
    }
    size_t was_size = exists ? join(b, earlier, &at, block) : 0;
    fail_at(roll(6) ? 1 + (int)roll(FAULT_KINDS - 1) : NO_FAULT, ANY_CALL, 1 + (int)roll(40), 1);
    if (what == NEW) {
        start_line(c, "jutro 18 basen");
    } else {
        open_details(c, &(seen_t){c->events[chosen].start, (int16_t)chosen});
        c->asking = what == DELETE;
    }
    bool nothing = false;
    if (what == CHANGE) {
        int how = (int)roll(3);
        start_change(c);
        if (how == 0)
            snprintf(c->line + strlen(c->line), sizeof c->line - strlen(c->line), " zmiana");
        if (how == 1)
            c->colour = (uint8_t)((c->colour + 1) % COLOURS);
        if (how == 2)
            snprintf(c->line, sizeof c->line, "jutro 7:15 %.*s",
                     (int)(sizeof c->line - sizeof "jutro 7:15 "), c->title);
        parse(c);
        nothing = !changes(c);
    }
    stage_press(OS_KEY_ENTER, 0);

    /* Closed at once or later, with the card back or not. */
    stage_wait((int)roll(3) * 200);
    if (fault.kind == PULLED && roll(2)) {
        stage_card_in(true);
        stage_wait(2500);
    }
    if (roll(3))
        stage_wait(1500);
    bool done = !c->saving && !c->pending, said_saved = done && c->screen <= NEXT_VIEW,
         said_not = done && c->failed;
    stage_close();
    fail_at(NO_FAULT, ANY_CALL, 0, 0);
    stage_card_in(true);
    stage_card_space(1u << 20);
    stage_open(&with_faults);
    stage_wait(300);
    stage_close();

    size_t size;
    const char *now = card_file(own, &size);
    bool kept = exists ? now && only_touched(earlier, was_size, now, size, what, at,
                                             block > 0 ? b->size[block] : 0)
                       : !now || count_of(now, size, "BEGIN:VEVENT") <= 1;
    bool changed = exists ? !now || size != was_size || memcmp(now, earlier, size) : now != NULL;
    if (!kept)
        printf("seed %u: %s lost what it did not touch\n", seed,
               what == NEW      ? "adding"
               : what == CHANGE ? "a change"
                                : "deleting");
    CHECK(kept);
    CHECK(!card_file("/calendar/calendar.new", &size));
    CHECK(!said_saved || changed || nothing);
    tally->changes++;
    tally->saved += changed;
    tally->said_not_but_saved += changed && said_not;
}

/* With a fixed seed in every run of the tests, and with others for longer by hand. */
static void every_fault(int count, uint32_t seed)
{
    tally_t tally = {0};
    for (int i = 0; i < count; i++)
        one_change(seed + (uint32_t)i * 7919u, &tally);
    if (count > 1000)
        printf("%d changes: %d saved, %d said not saved and were\n", tally.changes, tally.saved,
               tally.said_not_but_saved);
    CHECK(tally.saved > count / 3);
}

/* A new event with the card failing as `kind` says at the given renames or removals. */
static void add_failing(int kind, int call, int at, int times)
{
    fresh();
    own_with(0, false);
    stage_language("pl");
    stage_open(&with_faults);
    stage_wait(200);
    stage_type("jutro 18 basen");
    fail_at(kind, call, at, times);
    keep_own();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1500);
    fail_at(NO_FAULT, ANY_CALL, 0, 0);
}

static void half_done(void)
{
    /* The old file is removed, and the card says it was not: the new one is the only copy. */
    add_failing(DONE_BUT_FAILS, A_REMOVE, 1, 1);
    CHECK(!stage_typing());
    CHECK(own_kept(1, 0));
    CHECK(!stage_file_text("/calendar/calendar.new"));
    stage_close();

    /* Both renames fail: the event is saved in calendar.new, which the next look puts in place.
     * The line is gone, so Enter cannot add it twice. */
    add_failing(FAILS, A_RENAME, 1, 2);
    CHECK(!stage_typing());
    CHECK(own_kept(1, 0));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(500);
    CHECK(own_kept(1, 0));
    stage_close();

    /* And when that look fails too, at the next start. */
    add_failing(FAILS, A_RENAME, 1, 3);
    CHECK(!stage_typing());
    CHECK(!stage_file_text(own) && stage_file_text("/calendar/calendar.new"));
    stage_close();
    open_in("pl");
    CHECK(own_kept(1, 0));
    stage_close();

    /* A rename that worked though the card said it did not. */
    add_failing(DONE_BUT_FAILS, A_RENAME, 1, 1);
    CHECK(!stage_typing());
    CHECK(own_kept(1, 0));
    stage_close();
}

/* The file is written elsewhere with the same size and time: Aaaa and Bbbb trade places, or
 * END:VCALENDAR moves. Only the bytes tell, and the app reads the file again before it writes. */
static void same_size(void)
{
    for (int what = ADD_ONE; what <= DELETE_ONE; what++) {
        fresh();
        own_with(0, false);
        open_in("pl");
        own_with(0, true);
        act(what);
        stage_close();
    }
    fresh();
    own_with(0, false);
    open_in("pl");
    begin_file();
    add(dentist);
    add("END:VCALENDAR\r\n");
    add(other);
    stage_file(own, file);
    stage_type("jutro 18 basen");
    enter_late(1, 0);
    CHECK(strstr(stage_file_text(own), "SUMMARY:Basen\r\nDTSTART:20261218T180000\r\nDTEND:"
                                       "20261218T190000\r\nCOLOR:blue\r\nEND:VEVENT\r\nEND:"
                                       "VCALENDAR\r\nBEGIN:VEVENT\r\nUID:b@"));
    stage_close();
}

static bool into(void *context, const char *bytes, size_t size)
{
    strncat(context, bytes, size);
    return true;
}

/* The block that a change copies is never the event that was read: the change is tried once more
 * after reading the file again, and then refused. */
static void never_the_same(void)
{
    for (int delete = 0; delete < 2; delete ++) {
        fresh();
        own_with(0, false);
        stage_language("pl");
        stage_open(&with_faults);
        stage_wait(200);
        keys(OS_KEY_TAB, 2);
        stage_press(OS_KEY_ENTER, 0);
        garbled = true;
        keep_own();
        if (delete) {
            stage_press(OS_KEY_BACKSPACE, 0);
            stage_press(OS_KEY_RIGHT, 0);
        } else {
            stage_press(OS_KEY_ENTER, 0);
            stage_type(" x");
        }
        stage_press(OS_KEY_ENTER, 0);
        stage_wait(3000);
        garbled = false;
        CHECK(!opened_app->saving && opened_app->failed);
        CHECK(own_kept(0, 0));
        stage_close();
    }
}

typedef struct {
    int count;
    cal_found_t found[BLOCKS_MAX];
} founds_t;

static void keep_found(void *context, const cal_found_t *found)
{
    founds_t *f = context;
    if (f->count < BLOCKS_MAX)
        f->found[f->count++] = *found;
}

static bool same_event(const cal_found_t *a, const cal_found_t *b)
{
    return a->event.size == b->event.size && a->event.start == b->event.start &&
           a->event.uid == b->event.uid && a->event.replaces == b->event.replaces &&
           a->event.title == b->event.title && !memcmp(a->title, b->title, a->event.title);
}

/* An event read alone from its block is the event read in its whole file: the reader carries
 * nothing from one event to the next, nor from the calendar around them. */
static void alone(void)
{
    static founds_t whole, one;
    luck = 5;
    for (int i = 0; i < 300; i++) {
        size_t at = 0, size = (make_calendar(&blocks), join(&blocks, earlier, &at, -1));
        cal_reader_t r = {.found = keep_found, .context = &whole};
        whole.count = 0;
        cal_read_start(&r);
        cal_read(&r, earlier, size);
        cal_read_end(&r);
        for (int k = 0; k < whole.count; k++) {
            const cal_event_t *e = &whole.found[k].event;
            cal_reader_t b = {.found = keep_found, .context = &one};
            one.count = 0;
            cal_read_start(&b);
            cal_read(&b, earlier + e->at, e->size);
            cal_read_end(&b);
            one.found[0].event.at += e->at;
            CHECK(one.count == 1 && same_event(&one.found[0], &whole.found[k]));
        }
    }
}

/* A new time for a repeating event moves the days it leaves out with it. One with a day moved by
 * an event of its own keeps its time, as that event names the old one. */
static void left_out(void)
{
    static const char series[] =
        "BEGIN:VEVENT\r\nUID:swim@example.com\r\nDTSTART;TZID=Europe/Warsaw:20261208T183000\r\n"
        "DTEND;TZID=Europe/Warsaw:20261208T193000\r\nRRULE:FREQ=WEEKLY\r\n"
        "EXDATE;TZID=Europe/Warsaw:20261222T183000\r\nSUMMARY:Basen\r\nX-EXAMPLE:kept\r\n"
        "EXDATE:20261229T173000Z\r\nEND:VEVENT\r\n";
    static const char moved[] =
        "BEGIN:VEVENT\r\nUID:swim@example.com\r\nRECURRENCE-ID:20261215T183000\r\n"
        "DTSTART:20261216T183000\r\nDTEND:20261216T193000\r\nSUMMARY:Basen\r\nEND:VEVENT\r\n";
    for (int with_moved = 0; with_moved < 2; with_moved++) {
        fresh();
        begin_file();
        add(series);
        if (with_moved)
            add(moved);
        end_file(own);
        open_in("pl");
        keys(OS_KEY_TAB, 2);
        stage_press(OS_KEY_ENTER, 0);
        stage_press(OS_KEY_ENTER, 0);
        keys(OS_KEY_BACKSPACE, 60);
        stage_type("9.12.2026 19-20 co tydzień Basen");
        if (with_moved) {
            enter(0, 0);
            CHECK(stage_typing());
            CHECK(stage_picture("moved-days-pl"));
            /* The title alone may change. */
            keys(OS_KEY_BACKSPACE, 60);
            stage_type("8.12.2026 18:30 co tydzień Pływalnia");
            enter(0, 1);
            CHECK(!stage_typing());
        } else {
            enter(0, 1);
            const char *text = stage_file_text(own);
            CHECK(strstr(text, "DTSTART:20261209T190000\r\nDTEND:20261209T200000\r\nEXDATE:"
                               "20261223T190000,20261230T190000\r\nEND:VEVENT"));
            CHECK(!strstr(text, "EXDATE;") && !strstr(text, "EXDATE:20261229") &&
                  strstr(text, "X-EXAMPLE:kept\r\n"));
        }
        stage_close();
    }
}

/* The last event of a file without END:VCALENDAR may end without a line end. */
static void cut_end(void)
{
    static const char last[] = "BEGIN:VEVENT\r\nUID:a@example.com\r\nDTSTART:20261217T150000\r\n"
                               "SUMMARY:Aaaa\r\nEND:VEVENT";
    char out[256] = "";
    cal_rewrite_t w = {.put = into,
                       .context = out,
                       .lines = "SUMMARY:Cccc\r\n",
                       .lines_size = 14,
                       .replace = NEW_TITLE};
    cal_rewrite(&w, last, strlen(last));
    CHECK(cal_rewrite_end(&w));
    CHECK(!strcmp(out, "BEGIN:VEVENT\r\nUID:a@example.com\r\nDTSTART:20261217T150000\r\n"
                       "SUMMARY:Cccc\r\nEND:VEVENT"));
}

/* A file of several megabytes is read in steps, and the app answers meanwhile. */
static void large(void)
{
    enum { EVENTS = 24000 };
    static char big[EVENTS * 160];
    size_t n = 0;
    fresh();
    n += (size_t)snprintf(big, sizeof big, "BEGIN:VCALENDAR\r\n");
    for (int i = 0; i < EVENTS; i++) {
        int32_t day = cal_day(2024, 1, 1) + (i * 7) % 2200;
        int y, m, d;
        cal_date(day, &y, &m, &d);
        n += (size_t)snprintf(
            big + n, sizeof big - n,
            "BEGIN:VEVENT\r\nUID:%d@example.com\r\nDTSTART:%04d%02d%02dT%02d0000\r\n"
            "DURATION:PT1H\r\nSUMMARY:Shift %d\r\nEND:VEVENT\r\n",
            i, y, m, d, 6 + i % 14, i);
    }
    n += (size_t)snprintf(big + n, sizeof big - n, "END:VCALENDAR\r\n");
    stage_bytes("/calendar/shifts.ics", big, n);
    open_in("en");
    unsigned drawn = stage_drawn();
    stage_wait(1000);
    CHECK(stage_drawn() - drawn > 50);
    CHECK(stage_picture("reading"));
    /* Keys work meanwhile. A day chosen gets no marks from half the file. */
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("reading-moved"));
    stage_wait(20000);
    /* Two months on is beyond what memory holds, so the file is read again around it. */
    keys(OS_KEY_DOWN, 9);
    drawn = stage_drawn();
    stage_wait(20000);
    CHECK(stage_drawn() - drawn > 50);
    stage_close();

    /* Closed at once after Enter, a short change is finished, and the card shows it. */
    fresh();
    stage_file("/calendar/calendar.ics", repeating);
    open_in("pl");
    stage_type("dziś 15:30 kawa");
    stage_press(OS_KEY_ENTER, 0);
    stage_close();
    CHECK(strstr(stage_file_text("/calendar/calendar.ics"), "SUMMARY:Kawa\r\n"));
    CHECK(!stage_file_text("/calendar/calendar.new"));
    CHECK(stage_home_card() && !strcmp(stage_home_card()->title, "Dentysta"));

    /* Closed while a long change is copied: the old file stays whole and the line waits. */
    fresh();
    n = (size_t)snprintf(big, sizeof big, "BEGIN:VCALENDAR\r\n");
    for (int i = 0; i < 6000; i++)
        n +=
            (size_t)snprintf(big + n, sizeof big - n,
                             "BEGIN:VEVENT\r\nUID:%d@example.com\r\nDTSTART:2025%02d%02dT100000\r\n"
                             "DURATION:PT1H\r\nSUMMARY:Shift %d\r\nEND:VEVENT\r\n",
                             i, 1 + i % 12, 1 + i % 28, i);
    n += (size_t)snprintf(big + n, sizeof big - n, "END:VCALENDAR\r\n");
    stage_file("/calendar/calendar.ics", big);
    open_in("pl");
    stage_wait(10000);
    stage_type("jutro basen");
    stage_press(OS_KEY_ENTER, 0);
    stage_close();
    size_t size;
    const char *whole = card_file("/calendar/calendar.ics", &size);
    CHECK(whole && size == n && !memcmp(whole, big, n));
    CHECK(!stage_file_text("/calendar/calendar.new"));
    open_in("pl");
    CHECK(stage_typing());
    stage_wait(10000);
    keep_own();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(10000);
    CHECK(own_kept(1, 0));
    CHECK(file_has("/calendar/calendar.ics", "SUMMARY:Basen\r\n"));
    CHECK(file_has("/calendar/calendar.ics", "SUMMARY:Shift 5999\r\n"));
    stage_close();

    /* More events on one day than memory holds: it says so. */
    fresh();
    begin_file();
    for (int i = 0; i < 450; i++) {
        char text[200];
        snprintf(text, sizeof text,
                 "BEGIN:VEVENT\r\nDTSTART:20261201T%02d%02d00\r\nRRULE:FREQ=DAILY\r\n"
                 "SUMMARY:Pill %d\r\nEND:VEVENT\r\n",
                 i / 60 % 24, i % 60, i);
        add(text);
    }
    end_file("/calendar/pills.ics");
    open_in("en");
    stage_wait(500);
    CHECK(stage_picture("crowded"));
    stage_close();
}

/* In Russian a letter starts an event in the views, and the four arrows work in both layouts. */
static void russian_keys(void)
{
    fresh();
    begin_file();
    event(17, "15:00", 90, "Стоматолог", "red");
    end_file("/calendar/calendar.ics");
    stage_language("ru");
    stage_open(&with_faults);
    stage_wait(200);
    const cal_t *c = opened_app;
    int32_t day = c->chosen;
    CHECK(stage_typing());
    stage_press(0x44e, 0); /* ю is Down, */
    CHECK_EQ(c->chosen, day + 7);
    stage_press('.', OS_CYRILLIC); /* and the key of Right types a dot, */
    CHECK_EQ(c->chosen, day + 8);
    stage_press(',', OS_SHIFT | OS_CYRILLIC); /* with Shift a comma. */
    CHECK_EQ(c->chosen, day + 9);
    stage_press(0x431, 0);
    stage_press(0x411, OS_SHIFT);
    stage_press(0x436, 0);
    CHECK_EQ(c->chosen, day);
    stage_press(';', 0); /* The same keys in Latin, right away. */
    CHECK_EQ(c->chosen, day - 7);
    stage_press('.', 0);
    stage_press('/', 0);
    CHECK_EQ(c->chosen, day + 1);
    stage_press(',', 0);
    CHECK_EQ(c->chosen, day);
    CHECK_EQ(c->screen, MONTH_VIEW);

    stage_press(0x432, 0); /* в */
    CHECK_EQ(c->screen, ADD);
    CHECK(!strcmp(c->line, "в") && stage_typing());
    stage_press(0x436, 0); /* A letter again. */
    CHECK(!strcmp(c->line, "вж"));
    stage_press(OS_KEY_TAB, 0);
    CHECK(!stage_typing());
    stage_press(OS_KEY_ESC, 0);
    CHECK(c->screen == MONTH_VIEW && stage_typing());

    stage_press(OS_KEY_ENTER, 0); /* The day, */
    stage_press(0x44e, 0);        /* its event, */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(c->screen == DETAILS && !stage_typing());
    stage_press(OS_KEY_BACKSPACE, 0); /* and the question, with plain arrows. */
    CHECK(c->asking && !stage_typing());
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1500);
    CHECK(c->screen != DETAILS && stage_typing());
    stage_close();
    open_in("pl");
    CHECK(!stage_typing());
    stage_type("w");
    CHECK(stage_typing());
    stage_close();
}

/* --- The parts on their own --- */

/* Today is Thursday 17 December 2026, 14:05. Each line, then what it means: the day, the time and
 * how long, how it repeats, and the title. */
static const char *const grammar[][2] = {
    {"wt 18:30 basen", "2026-12-22 18:30 60 | Basen"},
    {"Wtorek 18:30 basen", "2026-12-22 18:30 60 | Basen"},
    {"basen wt 18:30", "2026-12-22 18:30 60 | Basen"},
    {"18:30 basen", "2026-12-17 18:30 60 | Basen"},
    {"9:00 basen", "2026-12-18 09:00 60 | Basen"},
    {"14:05 kawa", "2026-12-18 14:05 60 | Kawa"},
    {"18 basen", "2026-12-17 18:00 60 | Basen"},
    {"6:30pm dinner", "2026-12-17 18:30 60 | Dinner"},
    {"6pm dinner", "2026-12-17 18:00 60 | Dinner"},
    {"6 pm dinner", "2026-12-17 18:00 60 | Dinner"},
    {"12am", "2026-12-18 00:00 60 | "},
    {"12pm lunch", "2026-12-18 12:00 60 | Lunch"},
    {"18:30-20 basen", "2026-12-17 18:30 90 | Basen"},
    {"18-20 basen", "2026-12-17 18:00 120 | Basen"},
    {"6-8pm party", "2026-12-17 18:00 120 | Party"},
    {"od 18 do 20 basen", "2026-12-17 18:00 120 | Basen"},
    {"18:30–20:00 basen", "2026-12-17 18:30 90 | Basen"},
    {"22-2 impreza", "2026-12-17 22:00 240 | Impreza"},
    {"basen 2h", "2026-12-17 all | Basen 2h"},
    {"basen 18 2h", "2026-12-17 18:00 120 | Basen"},
    {"basen 18 2 h", "2026-12-17 18:00 120 | Basen"},
    {"basen 18 90 min", "2026-12-17 18:00 90 | Basen"},
    {"basen 18 1,5h", "2026-12-17 18:00 90 | Basen"},
    {"basen 18 1.5 h", "2026-12-17 18:00 90 | Basen"},
    {"za 2 h kawa", "2026-12-17 16:05 60 | Kawa"},
    {"kawa za 30 min", "2026-12-17 14:35 60 | Kawa"},
    {"in 2 hours call mom", "2026-12-17 16:05 60 | Call mom"},
    {"za godzinę telefon", "2026-12-17 15:05 60 | Telefon"},
    {"za 3 dni dentysta", "2026-12-20 all | Dentysta"},
    {"za tydzień przegląd", "2026-12-24 all | Przegląd"},
    {"in 2 weeks review", "2026-12-31 all | Review"},
    {"jutro dentysta", "2026-12-18 all | Dentysta"},
    {"jutro 9 dentysta", "2026-12-18 09:00 60 | Dentysta"},
    {"dziś kino 19:30", "2026-12-17 19:30 60 | Kino"},
    {"dzis kino", "2026-12-17 all | Kino"},
    {"today 7pm cinema", "2026-12-17 19:00 60 | Cinema"},
    {"tomorrow lunch", "2026-12-18 all | Lunch"},
    {"pojutrze", "2026-12-19 all | "},
    {"22.12 basen", "2026-12-22 all | Basen"},
    {"22.12. basen", "2026-12-22 all | Basen"},
    {"22.12.2027 basen", "2027-12-22 all | Basen"},
    {"1.01 nowy rok", "2027-01-01 all | Nowy rok"},
    {"10.11 urodziny", "2027-11-10 all | Urodziny"},
    {"22/12 party", "2026-12-22 all | Party"},
    {"24 grudnia wigilia", "2026-12-24 all | Wigilia"},
    {"24 gru wigilia", "2026-12-24 all | Wigilia"},
    {"24 grudzień wigilia", "2026-12-24 all | Wigilia"},
    {"Dec 24 christmas eve", "2026-12-24 all | Christmas eve"},
    {"December 24th christmas eve", "2026-12-24 all | Christmas eve"},
    {"24th Dec party", "2026-12-24 all | Party"},
    {"24 December party", "2026-12-24 all | Party"},
    {"Dec 22, 2027 meeting", "2027-12-22 all | Meeting"},
    {"3 maja 18:00 grill", "2027-05-03 18:00 60 | Grill"},
    {"May 3 grill", "2027-05-03 all | Grill"},
    {"maj 3 grill", "2027-05-03 all | Grill"},
    {"maja 3 grill", "2026-12-17 all | Maja 3 grill"},
    {"kawa z Mają 18", "2026-12-17 18:00 60 | Kawa z Mają"},
    {"29.02 rocznica", "2028-02-29 all | Rocznica"},
    {"31.11 x", "2026-12-17 all | 31.11 x"},
    {"basen 25", "2026-12-17 all | Basen 25"},
    {"kup 100 jaj", "2026-12-17 all | Kup 100 jaj"},
    {"spotkanie 2026", "2026-12-17 all | Spotkanie 2026"},
    {"25:00 x", "2026-12-17 all | 25:00 x"},
    {"18:75 x", "2026-12-17 all | 18:75 x"},
    {"12.30 lunch", "2026-12-18 12:30 60 | Lunch"},
    {"co tydzień basen wt 18:30", "2026-12-22 18:30 60 W1 | Basen"},
    {"basen co tydzien", "2026-12-17 all W1 | Basen"},
    {"every week gym mon 7am", "2026-12-21 07:00 60 W1 | Gym"},
    {"every day 8:00 leki", "2026-12-18 08:00 60 D1 | Leki"},
    {"codziennie 21 leki", "2026-12-17 21:00 60 D1 | Leki"},
    {"daily standup 9:30", "2026-12-18 09:30 60 D1 | Standup"},
    {"co 2 tygodnie sprzątanie", "2026-12-17 all W2 | Sprzątanie"},
    {"every 2 weeks cleaning", "2026-12-17 all W2 | Cleaning"},
    {"co miesiąc czynsz 10.01", "2027-01-10 all M1 | Czynsz"},
    {"monthly rent", "2026-12-17 all M1 | Rent"},
    {"co roku urodziny Oli 3.05", "2027-05-03 all Y1 | Urodziny Oli"},
    {"every year birthday Dec 30", "2026-12-30 all Y1 | Birthday"},
    {"co wtorek basen", "2026-12-22 all W1 | Basen"},
    {"every tuesday 18:30 swim", "2026-12-22 18:30 60 W1 | Swim"},
    {"w każdy piątek 17 piwo", "2026-12-18 17:00 60 W1 | Piwo"},
    {"w piątek kino", "2026-12-18 all | Kino"},
    {"kino w piątek o 20", "2026-12-18 20:00 60 | Kino"},
    {"on friday at 8pm movie", "2026-12-18 20:00 60 | Movie"},
    {"cz 10:00 spotkanie", "2026-12-24 10:00 60 | Spotkanie"},
    {"cz 16 spotkanie", "2026-12-17 16:00 60 | Spotkanie"},
    {"czwartek spotkanie", "2026-12-17 all | Spotkanie"},
    {"ŚRODA zebranie", "2026-12-23 all | Zebranie"},
    {"sroda zebranie", "2026-12-23 all | Zebranie"},
    {"śr 9 zebranie", "2026-12-23 09:00 60 | Zebranie"},
    {"nd obiad u mamy", "2026-12-20 all | Obiad u mamy"},
    {"Kawa w kawiarni", "2026-12-17 all | Kawa w kawiarni"},
    {"co robić", "2026-12-17 all | Co robić"},
    {"basen - wt 18:30", "2026-12-22 18:30 60 | Basen"},
    {"wt, 18:30, basen", "2026-12-22 18:30 60 | Basen"},
    {"ćwiczenia 7", "2026-12-18 07:00 60 | Ćwiczenia"},
    {"łyżwy", "2026-12-17 all | Łyżwy"},
    {"żółw", "2026-12-17 all | Żółw"},
    {"", "2026-12-17 all | "},
    {"18:30", "2026-12-17 18:30 60 | "},
    {"2h", "2026-12-17 all | 2h"},
    {"wt wt basen", "2026-12-22 all | Wt basen"},
    {"18 19 basen", "2026-12-17 18:00 60 | 19 basen"},
    {"basen 18:30 22.12", "2026-12-22 18:30 60 | Basen"},
    {"o 18 basen", "2026-12-17 18:00 60 | Basen"},
    {"at 6:30 pm dinner", "2026-12-17 18:30 60 | Dinner"},
    {"Dinner at Ola's 7pm", "2026-12-17 19:00 60 | Dinner at Ola's"},
    {"13:00 obiad", "2026-12-18 13:00 60 | Obiad"},
    {"23:59 x", "2026-12-17 23:59 60 | X"},
    {"0:30 x", "2026-12-18 00:30 60 | X"},
    {"jutro 6:30pm", "2026-12-18 18:30 60 | "},
    {"BASEN WT 18:30", "2026-12-22 18:30 60 | BASEN"},
    {"Pt 18.12 kino", "2026-12-18 all | Kino"},
    /* A number alone is an hour only at an end of the line, next to what was taken, or after
     * "o", "at", "od" and "from". */
    {"kupić 2 bilety", "2026-12-17 all | Kupić 2 bilety"},
    {"kupić 2 bilety o 18", "2026-12-17 18:00 60 | Kupić 2 bilety"},
    {"impreza 20 osób sob", "2026-12-19 all | Impreza 20 osób"},
    {"obiad w 3 osoby", "2026-12-17 all | Obiad w 3 osoby"},
    {"klasa 3 b zebranie wt 17", "2026-12-22 17:00 60 | Klasa 3 b zebranie"},
    {"kolacja 19 u Oli", "2026-12-17 all | Kolacja 19 u Oli"},
    {"kolacja o 19 u Oli", "2026-12-17 19:00 60 | Kolacja u Oli"},
    {"zebranie 17 wt", "2026-12-22 17:00 60 | Zebranie"},
    {"17 wt zebranie", "2026-12-22 17:00 60 | Zebranie"},
    {"wt, 17, zebranie", "2026-12-22 17:00 60 | Zebranie"},
    {"party at 9", "2026-12-18 09:00 60 | Party"},
    {"meet 4 friends at 6pm", "2026-12-17 18:00 60 | Meet 4 friends"},
    {"zebranie 18:30 sala 4", "2026-12-17 18:30 60 | Zebranie sala 4"},
    {"18:00 bieg 100 m", "2026-12-17 18:00 60 | Bieg 100 m"},
    {"bieg 18 30 min", "2026-12-17 18:00 30 | Bieg"},
    {"Dinner, Ola, Kasia; 7pm", "2026-12-17 19:00 60 | Dinner, Ola, Kasia"},
    /* Russian, from the days to what repeats. Case and the dots of ё do not count. */
    {"сегодня ужин", "2026-12-17 all | Ужин"},
    {"завтра в 15:00 встреча с Аней", "2026-12-18 15:00 60 | Встреча с Аней"},
    {"послезавтра", "2026-12-19 all | "},
    {"ПЯТНИЦА КИНО", "2026-12-18 all | КИНО"},
    {"кино в пятницу", "2026-12-18 all | Кино"},
    {"вт 18:30 бассейн", "2026-12-22 18:30 60 | Бассейн"},
    {"во вторник в 18 бассейн", "2026-12-22 18:00 60 | Бассейн"},
    {"обед в воскресенье у мамы", "2026-12-20 all | Обед у мамы"},
    {"ёлка 24 дек", "2026-12-24 all | Ёлка"},
    {"24 декабря ёлка", "2026-12-24 all | Ёлка"},
    {"5 мая 2027 г. обед", "2027-05-05 all | Обед"},
    {"5 мая 2027 года обед", "2027-05-05 all | Обед"},
    {"поездка 5.05.2027 г.", "2027-05-05 all | Поездка"},
    {"5-го мая шашлыки", "2027-05-05 all | Шашлыки"},
    {"8 марта цветы", "2027-03-08 all | Цветы"},
    {"отпуск с 5 января", "2027-01-05 all | Отпуск"},
    {"запись к врачу на завтра", "2026-12-18 all | Запись к врачу"},
    {"встреча в 3 часа", "2026-12-18 03:00 60 | Встреча"},
    {"встреча в 3 часа дня", "2026-12-17 15:00 60 | Встреча"},
    {"встреча в 3 часа 20 минут", "2026-12-18 03:20 60 | Встреча"},
    {"созвон в 15 ч", "2026-12-17 15:00 60 | Созвон"},
    {"завтра в 2 дня обед", "2026-12-18 14:00 60 | Обед"},
    {"завтра в 12 дня обед", "2026-12-18 12:00 60 | Обед"},
    {"ужин в 7 вечера", "2026-12-17 19:00 60 | Ужин"},
    {"ужин 7:30 вечера", "2026-12-17 19:30 60 | Ужин"},
    {"поезд завтра в 12 ночи", "2026-12-18 00:00 60 | Поезд"},
    {"завтра в 10 утра бег", "2026-12-18 10:00 60 | Бег"},
    {"быть дома к 18:00", "2026-12-17 18:00 60 | Быть дома"},
    {"завтра с 10 до 12 уборка", "2026-12-18 10:00 120 | Уборка"},
    {"завтра с 10:30 до 12 уборка", "2026-12-18 10:30 90 | Уборка"},
    {"завтра с 2 до 4 дня уборка", "2026-12-18 14:00 120 | Уборка"},
    {"завтра с 10 до 2 дня уборка", "2026-12-18 10:00 240 | Уборка"},
    {"завтра с 3 часов до 5 часов сон", "2026-12-18 03:00 120 | Сон"},
    {"вечеринка с 6 до 9 вечера", "2026-12-17 18:00 180 | Вечеринка"},
    {"завтра 10-12 уборка", "2026-12-18 10:00 120 | Уборка"},
    {"встреча в 16:00 на 2 часа", "2026-12-17 16:00 120 | Встреча"},
    {"встреча в 16:00 на час", "2026-12-17 16:00 60 | Встреча"},
    {"встреча в 16:00 на полчаса", "2026-12-17 16:00 30 | Встреча"},
    {"встреча в 16:00 на 1,5 часа", "2026-12-17 16:00 90 | Встреча"},
    {"бег 18 30 мин", "2026-12-17 18:00 30 | Бег"},
    {"снять зал на 2 часа", "2026-12-17 all | Снять зал на 2 часа"},
    {"через 2 дня отчёт", "2026-12-19 all | Отчёт"},
    {"через неделю отчёт", "2026-12-24 all | Отчёт"},
    {"через час чай", "2026-12-17 15:05 60 | Чай"},
    {"чай через 20 минут", "2026-12-17 14:25 60 | Чай"},
    {"чай через полчаса", "2026-12-17 14:35 60 | Чай"},
    {"каждый день в 21 лекарство", "2026-12-17 21:00 60 D1 | Лекарство"},
    {"ежедневно в 9:30 планёрка", "2026-12-18 09:30 60 D1 | Планёрка"},
    {"каждую неделю уборка", "2026-12-17 all W1 | Уборка"},
    {"каждые 2 недели уборка", "2026-12-17 all W2 | Уборка"},
    {"каждые 3 дня полив", "2026-12-17 all D3 | Полив"},
    {"раз в неделю уборка", "2026-12-17 all W1 | Уборка"},
    {"лекарство раз в 2 дня", "2026-12-17 all D2 | Лекарство"},
    {"каждый месяц аренда 10.01", "2027-01-10 all M1 | Аренда"},
    {"каждый год 3 мая день рождения Оли", "2027-05-03 all Y1 | День рождения Оли"},
    {"каждую пятницу в 17 футбол", "2026-12-18 17:00 60 W1 | Футбол"},
    {"йога по вторникам в 19:00", "2026-12-22 19:00 60 W1 | Йога"},
    {"йога по вт", "2026-12-22 all W1 | Йога"},
    {"работа с пн по пт", "2026-12-21 all | Работа по пт"},
    /* Small words and numbers that belong to the title. */
    {"поход в кино", "2026-12-17 all | Поход в кино"},
    {"собрание в 5 кабинете", "2026-12-17 all | Собрание в 5 кабинете"},
    {"завтра в 5 кабинете собрание", "2026-12-18 all | В 5 кабинете собрание"},
    {"собрание в 5-м классе", "2026-12-17 all | Собрание в 5-м классе"},
    {"собрание в 3 подъезде в 19", "2026-12-17 19:00 60 | Собрание в 3 подъезде"},
    {"завтра с 3 друзьями в кино", "2026-12-18 all | С 3 друзьями в кино"},
    {"обед в 13 с Олей", "2026-12-18 13:00 60 | Обед с Олей"},
    {"в 15 созвон", "2026-12-17 15:00 60 | Созвон"},
    {"в 2 раза больше воды", "2026-12-17 all | В 2 раза больше воды"},
    {"купить 2 билета", "2026-12-17 all | Купить 2 билета"},
    {"купить 2 билета в 18:00", "2026-12-17 18:00 60 | Купить 2 билета"},
    {"зал на 20 человек", "2026-12-17 all | Зал на 20 человек"},
    {"по дороге купить хлеб", "2026-12-17 all | По дороге купить хлеб"},
    {"подарок на день рождения", "2026-12-17 all | Подарок на день рождения"},
    {"командировка на 2 дня", "2026-12-17 all | Командировка на 2 дня"},
    {"3 раза в день", "2026-12-17 all | 3 раза в день"},
    {"раз два три", "2026-12-17 all | Раз два три"},
};

/* The same on a device in French, */
static const char *const french[][2] = {
    {"demain 10h dentiste", "2026-12-18 10:00 60 | Dentiste"},
    {"mar 18h30 piscine", "2026-12-22 18:30 60 | Piscine"},
    {"piscine mar 18h30", "2026-12-22 18:30 60 | Piscine"},
    {"mar piscine", "2026-12-22 all | Piscine"},
    {"mar 18 piscine", "2026-12-22 18:00 60 | Piscine"},
    {"mar 22 piscine", "2026-12-22 all | Piscine"},
    {"mar. 18 h 30 piscine", "2026-12-22 18:30 60 | Piscine"},
    {"le 22 janvier à 9h", "2027-01-22 09:00 60 | "},
    {"dentiste le 22 janvier à 9h", "2027-01-22 09:00 60 | Dentiste"},
    {"22 janv. 2028 dentiste", "2028-01-22 all | Dentiste"},
    {"1er mai", "2027-05-01 all | "},
    {"1ER MAI 2028 défilé", "2028-05-01 all | Défilé"},
    {"5 mars bilan", "2027-03-05 all | Bilan"},
    {"15 août fête", "2027-08-15 all | Fête"},
    {"jeudi 14h-16h", "2026-12-24 14:00 120 | "},
    {"jeudi 14h-16h réunion", "2026-12-24 14:00 120 | Réunion"},
    {"réunion de 14h à 16h", "2026-12-18 14:00 120 | Réunion"},
    {"réunion lundi de 14h30 a 16h", "2026-12-21 14:30 90 | Réunion"},
    {"réunion 14 à 16h", "2026-12-18 14:00 120 | Réunion"},
    {"garde de 2h à 4h", "2026-12-18 02:00 120 | Garde"},
    {"cours de 10h à midi", "2026-12-18 10:00 120 | Cours"},
    {"travail 9h jusqu’à 17h", "2026-12-18 09:00 480 | Travail"},
    {"dans 2 jours", "2026-12-19 all | "},
    {"dans 2h thé", "2026-12-17 16:05 60 | Thé"},
    {"thé dans une heure", "2026-12-17 15:05 60 | Thé"},
    {"thé dans une demi-heure", "2026-12-17 14:35 60 | Thé"},
    {"thé dans 1h30", "2026-12-17 15:35 60 | Thé"},
    {"dans une semaine bilan", "2026-12-24 all | Bilan"},
    {"tous les jours", "2026-12-17 all D1 | "},
    {"tous les jours 21h médicament", "2026-12-17 21:00 60 D1 | Médicament"},
    {"chaque soir 9h médicament", "2026-12-17 21:00 60 D1 | Médicament"},
    {"toutes les 2 semaines ménage", "2026-12-17 all W2 | Ménage"},
    {"tous les mois loyer 5 janvier", "2027-01-05 all M1 | Loyer"},
    {"anniversaire de Léa 3 mai chaque année", "2027-05-03 all Y1 | Anniversaire de Léa"},
    {"chaque lundi yoga", "2026-12-21 all W1 | Yoga"},
    {"tous les lundis yoga 19h", "2026-12-21 19:00 60 W1 | Yoga"},
    {"yoga les mardis à 19h", "2026-12-22 19:00 60 W1 | Yoga"},
    {"tous les mar yoga", "2026-12-22 all W1 | Yoga"},
    {"après-demain", "2026-12-19 all | "},
    {"apres demain train", "2026-12-19 all | Train"},
    {"aujourd’hui 18h course", "2026-12-17 18:00 60 | Course"},
    {"aujourd'hui course", "2026-12-17 all | Course"},
    {"aujourdhui course", "2026-12-17 all | Course"},
    {"ce soir", "2026-12-17 all | "},
    {"ce soir 20h ciné", "2026-12-17 20:00 60 | Ciné"},
    {"ciné ce soir à 8h", "2026-12-17 20:00 60 | Ciné"},
    {"cet après-midi à 3h thé", "2026-12-17 15:00 60 | Thé"},
    {"ce samedi 20h fête", "2026-12-19 20:00 60 | Fête"},
    {"demain soir 8h dîner", "2026-12-18 20:00 60 | Dîner"},
    {"demain soir dîner", "2026-12-18 all | Soir dîner"},
    {"lundi matin 9h train", "2026-12-21 09:00 60 | Train"},
    {"midi", "2026-12-18 12:00 60 | "},
    {"demain midi resto", "2026-12-18 12:00 60 | Resto"},
    {"resto lundi à midi", "2026-12-21 12:00 60 | Resto"},
    {"8h du matin", "2026-12-18 08:00 60 | "},
    {"2h du matin train", "2026-12-18 02:00 60 | Train"},
    {"train à 5h", "2026-12-18 05:00 60 | Train"},
    {"3h de l'après-midi thé", "2026-12-17 15:00 60 | Thé"},
    {"9h et demie dentiste", "2026-12-18 09:30 60 | Dentiste"},
    {"demain à 18 heures piscine", "2026-12-18 18:00 60 | Piscine"},
    {"lundi prochain dentiste", "2026-12-21 all | Dentiste"},
    /* An "h" is an hour, a length when there is one already or when it is short. */
    {"piscine 18h 2h", "2026-12-17 18:00 120 | Piscine"},
    {"piscine 18h pendant 2h", "2026-12-17 18:00 120 | Piscine"},
    {"piscine 8h pendant 10h", "2026-12-18 08:00 600 | Piscine"},
    {"piscine 18h 45 min", "2026-12-17 18:00 45 | Piscine"},
    {"film de 2h demain à 20h", "2026-12-18 20:00 120 | Film"},
    {"réunion 1h30 demain 14h", "2026-12-18 14:00 90 | Réunion"},
    {"réunion 2h à 14h30", "2026-12-17 14:30 120 | Réunion"},
    {"réunion 2h", "2026-12-17 all | Réunion 2h"},
    {"dîner 20h 12 personnes", "2026-12-17 20:00 60 | Dîner 12 personnes"},
    {"travail 9h 8h", "2026-12-18 09:00 480 | Travail"},
    {"réunion entre 14h et 16h", "2026-12-18 14:00 120 | Réunion"},
    {"train 0h45", "2026-12-18 00:45 60 | Train"},
    /* A day and a number are a date when the calendar agrees. */
    {"mardi 22 dentiste", "2026-12-22 all | Dentiste"},
    {"mardi 22 à 9h dentiste", "2026-12-22 09:00 60 | Dentiste"},
    {"mardi 5 dentiste", "2027-01-05 all | Dentiste"},
    {"mardi 18 piscine", "2026-12-22 18:00 60 | Piscine"},
    {"le 22 dentiste", "2026-12-22 all | Dentiste"},
    {"dentiste le 5 à 9h", "2027-01-05 09:00 60 | Dentiste"},
    /* The short names, also the shortest, which the calendar shows. */
    {"lun 9h bus", "2026-12-21 09:00 60 | Bus"},
    {"mer 9h bus", "2026-12-23 09:00 60 | Bus"},
    {"jeu 9h bus", "2026-12-24 09:00 60 | Bus"},
    {"ven 9h bus", "2026-12-18 09:00 60 | Bus"},
    {"sam à 9h bus", "2026-12-19 09:00 60 | Bus"},
    {"dim de 9h à 10h bus", "2026-12-20 09:00 60 | Bus"},
    {"bus 9h sam", "2026-12-19 09:00 60 | Bus"},
    {"ma 22 déc. dentiste", "2026-12-22 all | Dentiste"},
    {"ma 18h30 piscine", "2026-12-22 18:30 60 | Piscine"},
    {"24 mar fête", "2027-03-24 all | Fête"},
    /* Small words and numbers that belong to the title. */
    {"aller à la mer", "2026-12-17 all | Aller à la mer"},
    {"jeu de rôle 20h", "2026-12-17 20:00 60 | Jeu de rôle"},
    {"20h jeu vidéo", "2026-12-17 20:00 60 | Jeu vidéo"},
    {"mon anniversaire samedi", "2026-12-19 all | Mon anniversaire"},
    {"appeler ma mère demain", "2026-12-18 all | Appeler ma mère"},
    {"rappeler Sam demain", "2026-12-18 all | Rappeler Sam"},
    {"je pars en Espagne dimanche", "2026-12-20 all | Je pars en Espagne"},
    {"acheter 2 billets à 5 euros", "2026-12-17 all | Acheter 2 billets à 5 euros"},
    {"cours du soir 18h", "2026-12-17 18:00 60 | Cours du soir"},
    {"rdv 3e étage demain 9h", "2026-12-18 09:00 60 | Rdv 3e étage"},
    {"anniversaire 5 ans d’Hugo samedi", "2026-12-19 all | Anniversaire 5 ans d’Hugo"},
    {"petit pt déj 8h", "2026-12-18 08:00 60 | Petit pt déj"},
    {"MAJ 22h serveur", "2026-12-17 22:00 60 | MAJ serveur"},
    {"tous mes amis samedi", "2026-12-19 all | Tous mes amis"},
    {"après le travail 18h", "2026-12-17 18:00 60 | Après le travail"},
    {"voir le 3 pièces à louer", "2026-12-17 all | Voir le 3 pièces à louer"},
    {"dans la salle 5 9h", "2026-12-18 09:00 60 | Dans la salle 5"},
    {"table pour 4 samedi 20h", "2026-12-19 20:00 60 | Table pour 4"},
    {"vacances du 5 au 8 janvier", "2027-01-08 all | Vacances du 5"},
    {"samedi 10h piscine, 14h ciné", "2026-12-19 10:00 60 | Piscine, 14h ciné"},
    {"toutes les 8 heures médicament", "2026-12-17 all | Toutes les 8 heures médicament"},
    {"la mer à 18h", "2026-12-17 18:00 60 | La mer"},
    {"piscine pendant 2h", "2026-12-17 all | Piscine pendant 2h"},
};

/* and in Spanish. */
static const char *const spanish[][2] = {
    {"mañana 10:00 dentista", "2026-12-18 10:00 60 | Dentista"},
    {"manana 10h dentista", "2026-12-18 10:00 60 | Dentista"},
    {"mañana por la mañana", "2026-12-18 all | Por la mañana"},
    {"mañana por la mañana dentista", "2026-12-18 all | Por la mañana dentista"},
    {"mañana por la mañana a las 9 dentista", "2026-12-18 09:00 60 | Dentista"},
    {"mañana a las 9 de la mañana dentista", "2026-12-18 09:00 60 | Dentista"},
    {"dentista a las 9 de la mañana", "2026-12-18 09:00 60 | Dentista"},
    {"yoga cada mañana a las 8", "2026-12-18 08:00 60 D1 | Yoga"},
    {"esta mañana dentista", "2026-12-17 all | Dentista"},
    {"mar 18:30 piscina", "2026-12-22 18:30 60 | Piscina"},
    {"mar piscina 18:30", "2026-12-22 18:30 60 | Piscina"},
    {"el 22 de enero a las 9", "2027-01-22 09:00 60 | "},
    {"el 22 de enero a las 9 dentista", "2027-01-22 09:00 60 | Dentista"},
    {"22 de enero de 2027", "2027-01-22 all | "},
    {"dentista 22 de enero de 2028", "2028-01-22 all | Dentista"},
    {"vuelo 22 de enero de Madrid", "2027-01-22 all | Vuelo de Madrid"},
    {"5 enero 2028 bus", "2028-01-05 all | Bus"},
    {"24 mar fiesta", "2027-03-24 all | Fiesta"},
    {"3 mayo fiesta", "2027-05-03 all | Fiesta"},
    {"de 14 a 16", "2026-12-18 14:00 120 | "},
    {"clase de 14 a 16", "2026-12-18 14:00 120 | Clase"},
    {"clase de las 14 a las 16", "2026-12-18 14:00 120 | Clase"},
    {"clase desde las 9:30 hasta las 11", "2026-12-18 09:30 90 | Clase"},
    {"clase de 6 a 8 de la tarde", "2026-12-17 18:00 120 | Clase"},
    {"esta tarde de 6 a 8 clase", "2026-12-17 18:00 120 | Clase"},
    {"en 2 días", "2026-12-19 all | "},
    {"dentro de 2 días examen", "2026-12-19 all | Examen"},
    {"té en 2 horas", "2026-12-17 16:05 60 | Té"},
    {"té en una hora", "2026-12-17 15:05 60 | Té"},
    {"té en media hora", "2026-12-17 14:35 60 | Té"},
    {"cada día", "2026-12-17 all D1 | "},
    {"todos los días 21:00 pastilla", "2026-12-17 21:00 60 D1 | Pastilla"},
    {"cada 2 semanas limpieza", "2026-12-17 all W2 | Limpieza"},
    {"todas las semanas limpieza", "2026-12-17 all W1 | Limpieza"},
    {"todos los meses alquiler 5 de enero", "2027-01-05 all M1 | Alquiler"},
    {"cada año 3 de mayo cumpleaños de Ana", "2027-05-03 all Y1 | Cumpleaños de Ana"},
    {"todos los lunes yoga", "2026-12-21 all W1 | Yoga"},
    {"cada lunes yoga a las 19", "2026-12-21 19:00 60 W1 | Yoga"},
    {"los sábados yoga", "2026-12-19 all W1 | Yoga"},
    {"los lunes yoga 19:00", "2026-12-21 19:00 60 W1 | Yoga"},
    {"pasado mañana examen", "2026-12-19 all | Examen"},
    {"a las 6 de la tarde", "2026-12-17 18:00 60 | "},
    {"cena mañana a las 9 de la noche", "2026-12-18 21:00 60 | Cena"},
    {"vuelo a la 1 de la noche", "2026-12-18 01:00 60 | Vuelo"},
    {"comida a la 1 de la tarde", "2026-12-18 13:00 60 | Comida"},
    {"dentista a las 9 y media", "2026-12-18 09:30 60 | Dentista"},
    {"hoy", "2026-12-17 all | "},
    {"hoy a las 18 cine", "2026-12-17 18:00 60 | Cine"},
    {"mediodía", "2026-12-18 12:00 60 | "},
    {"comida el viernes al mediodía", "2026-12-18 12:00 60 | Comida"},
    {"esta tarde a las 6 cine", "2026-12-17 18:00 60 | Cine"},
    {"mañana por la tarde a las 6 cine", "2026-12-18 18:00 60 | Cine"},
    {"sábado noche 10:30 fiesta", "2026-12-19 22:30 60 | Fiesta"},
    {"cena 21:30 h", "2026-12-17 21:30 60 | Cena"},
    {"cena a las 9 pm", "2026-12-17 21:00 60 | Cena"},
    {"cena a las 21 horas", "2026-12-17 21:00 60 | Cena"},
    {"cena el próximo viernes", "2026-12-18 all | Cena"},
    {"este viernes cena", "2026-12-18 all | Cena"},
    {"cena el viernes que viene", "2026-12-18 all | Cena"},
    {"reunión 2 horas a las 14:30", "2026-12-17 14:30 120 | Reunión"},
    {"piscina a las 18 durante 2h", "2026-12-17 18:00 120 | Piscina"},
    {"martes 22 dentista", "2026-12-22 all | Dentista"},
    {"martes 18 piscina", "2026-12-22 18:00 60 | Piscina"},
    {"dentista el 5", "2027-01-05 all | Dentista"},
    {"el día 22 a las 9 dentista", "2026-12-22 09:00 60 | Dentista"},
    {"reunión entre las 2 y las 4 de la tarde", "2026-12-18 14:00 120 | Reunión"},
    {"vuelo a las 5 de la madrugada", "2026-12-18 05:00 60 | Vuelo"},
    {"comida a las 12 de la mañana", "2026-12-18 12:00 60 | Comida"},
    {"lun 9:00 bus", "2026-12-21 09:00 60 | Bus"},
    {"mié 9:00 bus", "2026-12-23 09:00 60 | Bus"},
    {"jue 9:00 bus", "2026-12-24 09:00 60 | Bus"},
    {"vie 9:00 bus", "2026-12-18 09:00 60 | Bus"},
    {"sáb 9:00 bus", "2026-12-19 09:00 60 | Bus"},
    {"dom 9:00 bus", "2026-12-20 09:00 60 | Bus"},
    {"do 20 dic bus", "2026-12-20 all | Bus"},
    /* Small words and numbers that belong to the title. */
    {"paseo por el mar", "2026-12-17 all | Paseo por el mar"},
    {"fotos de la mañana", "2026-12-17 all | Fotos de la mañana"},
    {"cita con el Sr. López mañana", "2026-12-18 all | Cita con el Sr. López"},
    {"comprar 2 o 3 entradas", "2026-12-17 all | Comprar 2 o 3 entradas"},
    {"pon la lavadora 18:00", "2026-12-17 18:00 60 | Pon la lavadora"},
    {"vuelo a Santo Domingo el viernes", "2026-12-18 all | Vuelo a Santo Domingo"},
    {"vuelo a Madrid a las 7", "2026-12-18 07:00 60 | Vuelo a Madrid"},
    {"cumple de mi madre mañana", "2026-12-18 all | Cumple de mi madre"},
    {"cena para 4 el sábado", "2026-12-19 all | Cena para 4"},
    {"carrera a 5 euros", "2026-12-17 all | Carrera a 5 euros"},
    {"viaje 5 días", "2026-12-17 all | Viaje 5 días"},
};

/* The calendar in German. */
static const char *const german[][2] = {
    {"heute 18 Uhr kino", "2026-12-17 18:00 60 | Kino"},
    {"morgen um 9:15 Uhr zahnarzt", "2026-12-18 09:15 60 | Zahnarzt"},
    {"übermorgen 12:00 Kaffee", "2026-12-19 12:00 60 | Kaffee"},
    {"uebermorgen 12 Uhr kaffee", "2026-12-19 12:00 60 | Kaffee"},
    {"HEUTE 18.05 Uhr essen", "2026-12-17 18:05 60 | Essen"},
    {"heute Abend um 8 kino", "2026-12-17 20:00 60 | Kino"},
    {"jeden Morgen um 7 joggen", "2026-12-18 07:00 60 D1 | Joggen"},
    {"heute Morgen um 7 joggen", "2026-12-17 07:00 60 | Joggen"},
    {"abends um 7 lesen", "2026-12-17 19:00 60 | Lesen"},
    {"um 8 Uhr abends kino", "2026-12-17 20:00 60 | Kino"},
    {"Kino am Abend um 8", "2026-12-17 20:00 60 | Kino"},
    {"Kino am Fr", "2026-12-18 all | Kino"},
    {"Kino Fr um 20 Uhr", "2026-12-18 20:00 60 | Kino"},
    {"morgen früh um 7 zug", "2026-12-18 07:00 60 | Zug"},
    {"morgen um halb 9 Kaffee", "2026-12-18 08:30 60 | Kaffee"},
    {"heute Abend um halb 9 kino", "2026-12-17 20:30 60 | Kino"},
    {"heute Mitternacht", "2026-12-17 00:00 60 | "},
    {"Mittag essen", "2026-12-18 12:00 60 | Essen"},
    {"am Montag um 8 Uhr büro", "2026-12-21 08:00 60 | Büro"},
    {"Frühstück am Dienstag", "2026-12-22 all | Frühstück"},
    {"nächsten Mittwoch fahrrad", "2026-12-23 all | Fahrrad"},
    {"am kommenden Donnerstag um 7 Uhr flug", "2026-12-24 07:00 60 | Flug"},
    {"abendessen am Freitag", "2026-12-18 all | Abendessen"},
    {"Samstag um 13 Uhr mittagessen", "2026-12-19 13:00 60 | Mittagessen"},
    {"Sonntag 19:45 bus", "2026-12-20 19:45 60 | Bus"},
    {"Mo 10 Uhr yoga", "2026-12-21 10:00 60 | Yoga"},
    {"Di 10:30 yoga", "2026-12-22 10:30 60 | Yoga"},
    {"Mi 10:30 yoga", "2026-12-23 10:30 60 | Yoga"},
    {"Do 10:30 yoga", "2026-12-24 10:30 60 | Yoga"},
    {"Fr. 10:30 yoga", "2026-12-18 10:30 60 | Yoga"},
    {"Sa 10:30 yoga", "2026-12-19 10:30 60 | Yoga"},
    {"So 10:30 yoga", "2026-12-20 10:30 60 | Yoga"},
    {"Dienstag, 22. Dezember 2026 um 15 Uhr büro", "2026-12-22 15:00 60 | Büro"},
    {"am 5. März 2027 um 18:30 Uhr yoga", "2027-03-05 18:30 60 | Yoga"},
    {"am 1. Maerz 2028 um 9 Uhr zug", "2028-03-01 09:00 60 | Zug"},
    {"am 2. Okt. 2027 urlaub", "2027-10-02 all | Urlaub"},
    {"am 20.12. um 14 Uhr bus", "2026-12-20 14:00 60 | Bus"},
    {"konzert am 22.", "2026-12-22 all | Konzert"},
    {"von 9 bis 11 Uhr büro", "2026-12-18 09:00 120 | Büro"},
    {"zwischen 14:30 und 15:45 Uhr bus", "2026-12-17 14:30 75 | Bus"},
    {"heute von 23 Uhr bis 1 Uhr zug", "2026-12-17 23:00 120 | Zug"},
    {"in 25 Minuten tee", "2026-12-17 14:30 60 | Tee"},
    {"in einer Stunde anrufen", "2026-12-17 15:05 60 | Anrufen"},
    {"in einer halben Stunde tee", "2026-12-17 14:35 60 | Tee"},
    {"in einem Tag prüfung", "2026-12-18 all | Prüfung"},
    {"in 2 Wochen urlaub", "2026-12-31 all | Urlaub"},
    {"um 18 Uhr für 2 Stunden yoga", "2026-12-17 18:00 120 | Yoga"},
    {"18:00 1,5 Stunden üben", "2026-12-17 18:00 90 | Üben"},
    {"18:00 1 Std 30 Minuten üben", "2026-12-17 18:00 90 | Üben"},
    {"jeden Tag 7 Uhr wecker", "2026-12-18 07:00 60 D1 | Wecker"},
    {"jeden Montag 19 Uhr yoga", "2026-12-21 19:00 60 W1 | Yoga"},
    {"dienstags um 19 Uhr yoga", "2026-12-22 19:00 60 W1 | Yoga"},
    {"alle 2 Wochen putzen", "2026-12-17 all W2 | Putzen"},
    {"jede Woche putzen", "2026-12-17 all W1 | Putzen"},
    {"jedes Jahr am 1. Mai feiern", "2027-05-01 all Y1 | Feiern"},
    {"täglich um 21 Uhr lernen", "2026-12-17 21:00 60 D1 | Lernen"},
    {"woechentlich um 21 Uhr lernen", "2026-12-17 21:00 60 W1 | Lernen"},
    {"ankunft 9am", "2026-12-18 09:00 60 | Ankunft"},
    {"12:30 am Sonntag essen", "2026-12-20 12:30 60 | Essen"},
    {"Termin am Bahnhof morgen", "2026-12-18 all | Termin am Bahnhof"},
    {"Karten für 4 am Samstag", "2026-12-19 all | Karten für 4"},
    {"mit 2 Freunden essen", "2026-12-17 all | Mit 2 Freunden essen"},
    {"Reise 5 Tage", "2026-12-17 all | Reise 5 Tage"},
    {"17. März 18 Uhr Treffen am See", "2027-03-17 18:00 60 | Treffen am See"},
};

/* On an English device, words that are surely French, Spanish or German count. Ambiguous ones
 * keep their English or Polish meaning unless the line itself gives the language. */
static const char *const elsewhere[][2] = {
    {"morgen um 9 Uhr zahnarzt", "2026-12-18 09:00 60 | Zahnarzt"},
    {"So um 8 Uhr joggen", "2026-12-20 08:00 60 | Joggen"},
    {"am 3. Oktober feier", "2027-10-03 all | Feier"},
    {"so 9:00 basen", "2026-12-19 09:00 60 | Basen"},
    {"call Mo 5pm", "2026-12-17 17:00 60 | Call Mo"},
    {"tag 5 photos", "2026-12-17 all | Tag 5 photos"},
    {"demain à 9h dentiste", "2026-12-18 09:00 60 | Dentiste"},
    {"à 9h dentiste lundi", "2026-12-21 09:00 60 | Dentiste"},
    {"le 22 janvier à 9h", "2027-01-22 09:00 60 | "},
    {"tous les 2 jours pilule", "2026-12-17 all D2 | Pilule"},
    {"mar 18h30 piscine", "2026-12-22 18:30 60 | Piscine"},
    {"mar 18:30 piscina", "2026-12-22 18:30 60 | Piscina"},
    {"MAJ 22h30 serveur", "2026-12-17 22:30 60 | MAJ serveur"},
    {"mañana a las 9 dentista", "2026-12-18 09:00 60 | Dentista"},
    {"22 de enero de 2028", "2028-01-22 all | "},
    {"todos los lunes", "2026-12-21 all W1 | "},
    {"Mar 18 party", "2027-03-18 all | Party"},
    {"party 18 Mar", "2027-03-18 all | Party"},
    {"Mar 18, 6:30pm party", "2027-03-18 18:30 60 | Party"},
    {"trip to Mars", "2026-12-17 all | Trip to Mars"},
    {"buy 5 mars bars", "2026-12-17 all | Buy 5 mars bars"},
    {"call Sam 5pm", "2026-12-17 17:00 60 | Call Sam"},
    {"call Al 5pm", "2026-12-17 17:00 60 | Call Al"},
    {"book a 2h call at 5pm", "2026-12-17 17:00 120 | Book a call"},
    {"run a 5 km race", "2026-12-17 all | Run a 5 km race"},
    {"buy midi cable 5pm", "2026-12-17 17:00 60 | Buy midi cable"},
    {"flight to Santo Domingo 5pm", "2026-12-17 17:00 60 | Flight to Santo Domingo"},
    {"las 18:00 spacer", "2026-12-17 18:00 60 | Las spacer"},
    {"dom 18:00 sprzątanie", "2026-12-17 18:00 60 | Dom sprzątanie"},
    {"sam w domu 18", "2026-12-17 18:00 60 | Sam w domu"},
    {"basen 2h", "2026-12-17 all | Basen 2h"},
    {"10h basen", "2026-12-17 all | 10h basen"},
};

/* Polish and English lines on a device in French and in Spanish. A short word that is a day of the
 * device's language is that day, and stays in the title everywhere else. */
static const char *const foreign[][3] = {
    {"basen a potem sauna 18:30", "2026-12-17 18:30 60 | Basen a potem sauna",
     "2026-12-17 18:30 60 | Basen a potem sauna"},
    {"book a table 7pm", "2026-12-17 19:00 60 | Book a table",
     "2026-12-17 19:00 60 | Book a table"},
    {"buy a gift 20 Dec", "2026-12-20 all | Buy a gift", "2026-12-20 all | Buy a gift"},
    {"a 18:30 basen", "2026-12-17 18:30 60 | Basen", "2026-12-17 18:30 60 | Basen"},
    {"5 mar dentysta", "2027-03-05 all | Dentysta", "2027-03-05 all | Dentysta"},
    {"dentist 5 Mar", "2027-03-05 all | Dentist", "2027-03-05 all | Dentist"},
    {"dentist Mar 5", "2027-01-05 all | Dentist", "2027-01-05 all | Dentist"},
    {"Mar Adentro film 20:00", "2026-12-22 20:00 60 | Adentro film",
     "2026-12-22 20:00 60 | Adentro film"},
    {"Del Mar trip 20.12", "2026-12-20 all | Del Mar trip", "2026-12-20 all | Del Mar trip"},
    {"18:00 sam w domu", "2026-12-17 18:00 60 | Sam w domu", "2026-12-17 18:00 60 | Sam w domu"},
    {"sam w domu 18:00", "2026-12-19 18:00 60 | W domu", "2026-12-17 18:00 60 | Sam w domu"},
    {"basen sam 18:30", "2026-12-19 18:30 60 | Basen", "2026-12-17 18:30 60 | Basen sam"},
    {"lunch with Sam 12:30", "2026-12-19 12:30 60 | Lunch with",
     "2026-12-18 12:30 60 | Lunch with Sam"},
    {"urodziny Sam 20.12", "2026-12-20 all | Urodziny", "2026-12-20 all | Urodziny Sam"},
    {"dim sum 18:30", "2026-12-20 18:30 60 | Sum", "2026-12-17 18:30 60 | Dim sum"},
    {"dom 18:00 sprzątanie", "2026-12-17 18:00 60 | Dom sprzątanie",
     "2026-12-20 18:00 60 | Sprzątanie"},
    {"media społecznościowe 10:00", "2026-12-18 10:00 60 | Media społecznościowe",
     "2026-12-18 10:00 60 | Media społecznościowe"},
    {"social media post 9am", "2026-12-18 09:00 60 | Social media post",
     "2026-12-18 09:00 60 | Social media post"},
    {"media plan 10", "2026-12-18 10:00 60 | Media plan", "2026-12-18 10:00 60 | Media plan"},
    {"plan y 10:00", "2026-12-18 10:00 60 | Plan y", "2026-12-18 10:00 60 | Plan y"},
    {"Y combinator call 5pm", "2026-12-17 17:00 60 | Y combinator call",
     "2026-12-17 17:00 60 | Y combinator call"},
    {"basen o 18 y sauna", "2026-12-17 18:00 60 | Basen y sauna",
     "2026-12-17 all | Basen o 18 y sauna"},
};

static void describe(const cal_line_t *l, char *out, size_t size)
{
    int y = 0, m = 0, d = 0;
    char when[32], rule[8] = "";
    if (l->day != NO_DAY)
        cal_date(l->day, &y, &m, &d);
    if (l->minute < 0)
        snprintf(when, sizeof when, "all");
    else
        snprintf(when, sizeof when, "%02d:%02d %d", l->minute / 60, l->minute % 60, l->length);
    static const char letters[] = "?DWMY";
    if (l->freq)
        snprintf(rule, sizeof rule, " %c%d", letters[l->freq], l->interval);
    snprintf(out, size, "%04d-%02d-%02d %s%s | %s", y, m, d, when, rule, l->title);
}

/* Whether `line` means `want`, on that Thursday. */
static void means(const char *typed, const char *want)
{
    cal_line_t line;
    char got[256];
    cal_parse(typed, cal_day(2026, 12, 17), 14 * 60 + 5, &line);
    describe(&line, got, sizeof got);
    if (strcmp(got, want)) {
        printf("%s: \"%s\" is \"%s\", want \"%s\"\n", os_language(), typed, got, want);
        test_failures++;
    }
}

/* A language of the device takes away only the words that are something else in it. */
static void other_devices(void)
{
    static const struct {
        const char *language, *words;
    } devices[] = {{"pl", ""}, {"ru", ""}, {"fr", " pt mon nd maj "}, {"es", " śr o do "},
                   {"de", " do "}};
    for (size_t l = 0; l < sizeof devices / sizeof *devices; l++) {
        stage_language(devices[l].language);
        for (size_t i = 0; i < sizeof grammar / sizeof *grammar; i++) {
            char line[TYPED_MAX], word[TYPED_MAX + 2];
            bool taken = false;
            snprintf(line, sizeof line, "%s", grammar[i][0]);
            for (char *w = strtok(line, " "); w; w = strtok(NULL, " ")) {
                snprintf(word, sizeof word, " %s ", w);
                if (*w >= 'A' && *w <= 'Z')
                    word[1] = (char)(*w + 32);
                taken |= strstr(devices[l].words, word) != NULL;
            }
            if (!taken)
                means(grammar[i][0], grammar[i][1]);
        }
    }
}

static void grammar_lines(void)
{
    cal_line_t line;
    int32_t today = cal_day(2026, 12, 17);
    stage_language("en");
    for (size_t i = 0; i < sizeof grammar / sizeof *grammar; i++)
        means(grammar[i][0], grammar[i][1]);
    for (size_t i = 0; i < sizeof elsewhere / sizeof *elsewhere; i++)
        means(elsewhere[i][0], elsewhere[i][1]);
    other_devices();
    stage_language("fr");
    for (size_t i = 0; i < sizeof french / sizeof *french; i++)
        means(french[i][0], french[i][1]);
    for (size_t i = 0; i < sizeof foreign / sizeof *foreign; i++)
        means(foreign[i][0], foreign[i][1]);
    stage_language("es");
    for (size_t i = 0; i < sizeof spanish / sizeof *spanish; i++)
        means(spanish[i][0], spanish[i][1]);
    for (size_t i = 0; i < sizeof foreign / sizeof *foreign; i++)
        means(foreign[i][0], foreign[i][2]);
    stage_language("de");
    for (size_t i = 0; i < sizeof german / sizeof *german; i++)
        means(german[i][0], german[i][1]);
    stage_language("en");
    /* Without the clock only a date with its year says which day. */
    cal_parse("22.12.2027 basen", NO_DAY, 0, &line);
    CHECK(!line.needs_clock && line.day == cal_day(2027, 12, 22));
    cal_parse("wt basen", NO_DAY, 0, &line);
    CHECK(line.needs_clock && line.day == NO_DAY);
    stage_language("fr");
    cal_parse("le 22 dentiste", NO_DAY, 0, &line);
    CHECK(line.needs_clock && line.day == NO_DAY && !strcmp(line.title, "Dentiste"));
    cal_parse("mardi 22 dentiste", NO_DAY, 0, &line);
    CHECK(line.needs_clock && line.day == NO_DAY);
    stage_language("en");
    /* More words than the line has room for: the last ones stay in the title together. */
    char many[TYPED_MAX + 1] = "";
    for (int i = 0; i < 70; i++)
        strcat(many, i ? " a" : "A");
    strcat(many, " z");
    cal_parse(many, today, 0, &line);
    CHECK(!strcmp(line.title, many));
}

/* Small words, days and numbers in any order, under the sanitizers: whatever they mean, it is an
 * event that can be. */
static void any_order(void)
{
    static const char *const words[] = {
        "a", "à", "las", "la", "de", "du", "le", "el", "les", "los", "por", "pour", "entre", "y",
        "et", "ce", "esta", "mar", "ma", "jeu", "sam", "do", "lunes", "lundi", "soir", "tarde",
        "noche", "matin", "madrugada", "mañana", "midi", "1", "2", "5", "7", "12", "22", "31",
        "2028", "h", "horas", "min", "días", "media", "demie", "une", "dans", "en", "dentro",
        "tous", "cada", "mai", "enero", "après", "l", "que", "viene", "-", "'", ".", ":", "/", ",",
        "er", "x", "pm", "jusqu", "santo", "domingo", "на", "um", "Uhr", "am", "halb", "So",
        "heute", "März", "morgen", "zwischen", "und", "alle", "Tag", "montags"};
    static const char *const spoken[] = {"en", "fr", "es", "de"};
    stage_random(11);
    for (int round = 0; round < 60000; round++) {
        char typed[TYPED_MAX + 1] = "";
        cal_line_t l;
        stage_language(spoken[round % (sizeof spoken / sizeof *spoken)]);
        for (int n = 1 + os_random() % 9; n > 0; n--) {
            strcat(typed, words[os_random() % (sizeof words / sizeof *words)]);
            strcat(typed, os_random() % 3 ? " " : "");
        }
        cal_parse(typed, cal_day(2026, 12, 17), (int)(os_random() % DAY), &l);
        if (l.minute < -1 || l.minute >= DAY || l.length < 1 || l.length > DAY ||
            l.day < cal_day(1900, 1, 1) || l.day > cal_day(4000, 12, 31) ||
            strlen(l.title) > strlen(typed)) {
            printf("\"%s\" is at %d for %d\n", typed, l.minute, (int)l.length);
            test_failures++;
        }
    }
    stage_language("en");
}

/* Says what a line of the app itself was read as, when it is not the event it was written for. */
static void reads(const char *typed, const cal_line_t *l, int32_t day, int minute, int length,
                  int freq, int interval)
{
    if (l->day == day && l->minute == minute && l->length == length && l->freq == freq &&
        l->interval == interval && !strcmp(l->title, "Basen"))
        return;
    char got[256];
    describe(l, got, sizeof got);
    printf("%s: \"%s\" is read back as \"%s\"\n", os_language(), typed, got);
    test_failures++;
}

/* The same for the text of the app `part` before `rest`, on that Thursday. */
static void reads_part(const char *part, const char *rest, int32_t day, int minute, int length)
{
    char line[160];
    cal_line_t l;
    snprintf(line, sizeof line, "%s %s", part, rest);
    cal_parse(line, cal_day(2026, 12, 17), 14 * 60 + 5, &l);
    reads(line, &l, day, minute, length, ONCE, 1);
}

/* Whatever the app writes in a language it reads back in it, with nothing left in the title: the
 * line of an event being changed, that of a day chosen in the month, and the texts on its screens
 * for days, lengths and how far away something is. */
static void round_trips(void)
{
    static const char *const spoken[] = {"en", "pl", "ru", "fr", "es", "de"};
    cal_t *c = calloc(1, sizeof *c);
    char part[64];
    c->today = cal_day(2026, 12, 17);
    c->minute = 14 * 60 + 5;
    c->clock = true;
    strcpy(c->title, "Basen");
    for (size_t i = 0; i < sizeof spoken / sizeof *spoken; i++) {
        const char *in = spoken[i];
        bool extended = i > 2; /* Also reads the short days and "1 h 30 min". */
        stage_language(in);
        for (int ahead = 0; ahead < 400; ahead++) {
            int32_t day = c->today + ahead;
            int freq = ahead % 5, interval = freq ? ahead / 5 % 32 + 1 : 1;
            int minute = 1080 + ahead % 60, length = ahead % 7 ? ahead % 7 * 25 : 60;
            c->opened = (cal_event_t){.start = day * DAY + minute,
                                      .length = length,
                                      .freq = (uint8_t)freq,
                                      .interval = (uint8_t)interval};
            start_change(c);
            reads(c->line, &c->parsed, day, minute, length, freq, interval);
            c->opened.flags = ALL_DAY;
            c->opened.length = DAY;
            start_change(c);
            reads(c->line, &c->parsed, day, -1, DAY, freq, interval);

            day_words(c, day, part, sizeof part);
            reads_part(part, "Basen 18:00", day, 1080, 60);
            long_date(c, day, part, sizeof part, 1000);
            reads_part(part, "Basen", day, -1, DAY);
            short_date(c, day, part, sizeof part);
            if (extended && ahead < 300) /* It has no year. */
                reads_part(part, "18:00 Basen", day, 1080, 60);
        }
        for (int n = 1; n < 6 * 60; n++) {
            length_text(n, part, sizeof part);
            if (extended || n < 60 || n % 60 == 0) {
                strcat(part, " Basen");
                reads_part("18:00", part, c->today, 1080, n);
            }
            int32_t then = c->minute + n;
            text_in_minutes(in, part, sizeof part, n);
            reads_part(part, "Basen", c->today + then / DAY, then % DAY, 60);
            then = c->minute + n * 60;
            text_in_hours(in, part, sizeof part, n);
            reads_part(part, "Basen", c->today + then / DAY, then % DAY, 60);
            text_in_days(in, part, sizeof part, n);
            reads_part(part, "Basen", c->today + n, -1, DAY);
        }
    }
    free(c);
    stage_language("en");
}

static void count_events(void *context, const cal_found_t *found)
{
    (void)found;
    (*(int *)context)++;
}

static void reader(void)
{
    int count = 0, more = 0;
    cal_reader_t r = {.found = count_events, .context = &count};
    /* The same file read in pieces of every size gives the same events. */
    for (size_t piece = 1; piece < 40; piece += 3) {
        int before = count;
        cal_read_start(&r);
        for (size_t at = 0; at < sizeof repeating - 1; at += piece) {
            size_t left = sizeof repeating - 1 - at;
            cal_read(&r, repeating + at, left < piece ? left : piece);
        }
        cal_read_end(&r);
        CHECK_EQ(count - before, 2);
        CHECK_EQ(r.end, strstr(repeating, "END:VCALENDAR") - repeating);
    }
    /* Random bytes, and the file cut anywhere, under the sanitizers. */
    stage_random(7);
    for (int round = 0; round < 3000; round++) {
        char noise[300];
        size_t size = os_random() % sizeof noise;
        if (round % 2) {
            size = os_random() % (sizeof repeating - 1);
            memcpy(noise, repeating + os_random() % (sizeof repeating - 1 - size / 2), size / 2);
            size /= 2;
        } else {
            for (size_t i = 0; i < size; i++)
                noise[i] = "BEGIN:VEVENT\r\nDTSTART;RRULE=:FREQ=WEEKLY;COUNT=99;BYDAY=\\,\" 0123T"
                    [os_random() % 64];
        }
        cal_read_start(&r);
        cal_read(&r, noise, size);
        cal_read_end(&r);
        cal_line_t line;
        noise[size < TYPED_MAX ? size : TYPED_MAX] = 0;
        cal_parse(noise, (int32_t)(os_random() % 30000), (int)(os_random() % DAY), &line);
        more += line.title[0] != 0;
    }
    CHECK(more > 0);
}

static cal_found_t kept[8];
static int kept_count;

static void keep(void *context, const cal_found_t *found)
{
    (void)context;
    if (kept_count < 8)
        kept[kept_count++] = *found;
}

/* Days on which an event happens, from `from` on. */
static int days_of(const cal_found_t *f, int32_t from, int32_t *out, int max)
{
    int n = 0;
    int32_t at;
    for (; n < max && cal_next(&f->event, f->exdates, from, &at); n++) {
        out[n] = at / DAY;
        from = out[n] + 1;
    }
    return n;
}

/* What a file says, as RFC 5545 means it. */
static void meaning(void)
{
    static const char text[] =
        "BEGIN:VCALENDAR\r\nBEGIN:VTIMEZONE\r\nTZID:Europe/Warsaw\r\nBEGIN:STANDARD\r\n"
        "DTSTART:19701025T030000\r\nRRULE:FREQ=YEARLY\r\nEND:STANDARD\r\nEND:VTIMEZONE\r\n"
        "BEGIN:VEVENT\r\nDTSTART;TZID=Europe/Warsaw:20261222T183000\r\nSUMMARY:Ba\r\n sen\\, du"
        "\xc5\xbc\r\n\ty\\nbasen\r\nRRULE:FREQ=WEEKLY;BYDAY=TU,TH;COUNT=4\r\n"
        "EXDATE:20261224T183000,20261229T183000\r\nBEGIN:VALARM\r\nDURATION:PT5M\r\n"
        "SUMMARY:alarm\r\nEND:VALARM\r\nCOLOR:tomato\r\nEND:VEVENT\r\n"
        "BEGIN:VEVENT\nDTSTART;VALUE=DATE:20261224\nDTEND;VALUE=DATE:20261227\n"
        "SUMMARY:Święta\nEND:VEVENT\n"
        "BEGIN:VEVENT\nDTSTART:20261217T140000Z\nDURATION:P1DT2H\nSUMMARY:utc\n"
        "RRULE:FREQ=MONTHLY;BYDAY=2TU\nCOLOR:#8833AA\nEND:VEVENT\n"
        "BEGIN:VEVENT\nDTSTART:20250131T090000\nSUMMARY:rent\n"
        "RRULE:FREQ=MONTHLY;INTERVAL=2;UNTIL=20251231T235959Z\nEND:VEVENT\n"
        "END:VCALENDAR\r\n";
    cal_reader_t r = {.found = keep};
    int32_t days[8];
    kept_count = 0;
    cal_read_start(&r);
    cal_read(&r, text, sizeof text - 1);
    cal_read_end(&r);
    CHECK_EQ(kept_count, 4);
    /* Folded, escaped, and the alarm inside does not count. */
    CHECK(!strcmp(kept[0].title, "Basen, duży basen") && kept[0].colour == 1);
    CHECK_EQ(kept[0].event.length, 0);
    CHECK_EQ(days_of(&kept[0], 0, days, 8), 2);
    CHECK(days[0] == cal_day(2026, 12, 22) && days[1] == cal_day(2026, 12, 31));
    /* Three whole days. */
    CHECK(kept[1].event.flags & ALL_DAY && kept[1].event.length == 3 * DAY);
    /* UTC becomes local time, and a rule this calendar does not know shows the first day. */
    CHECK_EQ(kept[2].event.start % DAY, 15 * 60);
    CHECK(kept[2].event.flags & ODD_RULE && kept[2].event.length == DAY + 120);
    CHECK_EQ(days_of(&kept[2], 0, days, 8), 1);
    CHECK_EQ(kept[2].colour, 4);
    /* Every second month, only where the 31st exists, until the end of the year. */
    CHECK_EQ(days_of(&kept[3], 0, days, 8), 4);
    CHECK(days[1] == cal_day(2025, 3, 31) && days[3] == cal_day(2025, 7, 31));
}

/* Occurrences of rules, against days counted by hand. */
static void rules(void)
{
    cal_event_t e = {.start = cal_day(2025, 1, 31) * DAY + 600,
                     .until = INT32_MAX,
                     .interval = 1,
                     .freq = MONTHLY};
    int32_t at, want[] = {cal_day(2025, 1, 31), cal_day(2025, 3, 31), cal_day(2025, 5, 31)};
    int32_t from = 0;
    for (int i = 0; i < 3; i++) {
        CHECK(cal_next(&e, NULL, from, &at) && at / DAY == want[i]);
        from = at / DAY + 1;
    }
    e = (cal_event_t){
        .start = cal_day(2024, 2, 29) * DAY, .until = INT32_MAX, .interval = 1, .freq = YEARLY};
    CHECK(cal_next(&e, NULL, cal_day(2024, 3, 1), &at) && at / DAY == cal_day(2028, 2, 29));
    e = (cal_event_t){.start = cal_day(2026, 12, 1) * DAY,
                      .until = INT32_MAX,
                      .interval = 2,
                      .freq = WEEKLY,
                      .days = 1 | 4};
    int32_t ex[] = {cal_day(2026, 12, 14)};
    e.exdates = 1;
    CHECK(cal_next(&e, ex, cal_day(2026, 12, 3), &at) && at / DAY == cal_day(2026, 12, 16));
    CHECK(cal_next(&e, ex, cal_day(2026, 12, 17), &at) && at / DAY == cal_day(2026, 12, 28));
    e = (cal_event_t){
        .start = cal_day(1990, 1, 1) * DAY, .until = INT32_MAX, .interval = 3, .freq = DAILY};
    CHECK(cal_next(&e, NULL, cal_day(2026, 12, 17), &at) && (at / DAY - e.start / DAY) % 3 == 0);
    CHECK(at / DAY - cal_day(2026, 12, 17) < 3);
    /* UTC becomes the time in Warsaw of that day, in summer and in winter, on both sides of each
     * change of the clocks. */
    static const int32_t utc[][6] = {
        {2026, 7, 1, 10, 0, 120}, {2026, 12, 17, 10, 0, 60},  {2027, 3, 28, 0, 59, 60},
        {2027, 3, 28, 1, 0, 120}, {2026, 10, 25, 0, 59, 120}, {2026, 10, 25, 1, 0, 60},
    };
    for (size_t i = 0; i < sizeof utc / sizeof *utc; i++) {
        int32_t m = cal_day(utc[i][0], utc[i][1], utc[i][2]) * DAY + utc[i][3] * 60 + utc[i][4];
        CHECK_EQ(cal_from_utc(m), m + utc[i][5]);
    }
    char out[128];
    out[cal_line(out, sizeof out, "SUMMARY", "a;b,c\\", true)] = 0;
    CHECK(!strcmp(out, "SUMMARY:a\\;b\\,c\\\\\r\n"));
    CHECK_EQ(cal_line(out, 10, "SUMMARY", "too long", false), 0);
}

/* Every notice is read whole: none is wider than the room it is drawn in. */
static void widths(void)
{
    static const struct {
        text_t id;
        os_font_t font;
        int room;
    } fixed[] = {
        {TEXT_NO_CARD, OS_FONT_12_BOLD, GFX_W - 24},
        {TEXT_UNREADABLE, OS_FONT_12_BOLD, GFX_W - 24},
        {TEXT_SET_THE_TIME, OS_FONT_12_BOLD, GFX_W - 24},
        {TEXT_TOO_MANY, OS_FONT_12_BOLD, GFX_W - 24},
        {TEXT_ODD_RULE, OS_FONT_14, 198},
        {TEXT_DELETE_QUESTION, OS_FONT_15_BOLD, 216},
        {TEXT_DELETE_ALL_QUESTION, OS_FONT_15_BOLD, 216},
        {TEXT_KEEP, OS_FONT_12_BOLD, 90},
        {TEXT_DELETE_IT, OS_FONT_12_BOLD, 90},
        {TEXT_NOT_DELETED, OS_FONT_12_BOLD, 216},
        {TEXT_CHANGE_HINT, OS_FONT_12, 216},
        {TEXT_NOT_SAVED_CARD, OS_FONT_14, 198},
        {TEXT_NOT_SAVED_FULL, OS_FONT_14, 198},
        {TEXT_NOT_SAVED, OS_FONT_14, 198},
        {TEXT_SET_THE_TIME, OS_FONT_14, 198},
        {TEXT_MOVED_DAYS, OS_FONT_14, 198},
        {TEXT_NOTHING_PLANNED, OS_FONT_15, GFX_W - 24},
        {TEXT_TYPE_TO_ADD, OS_FONT_14, GFX_W - 24},
    };
    static const char *const spoken[] = {"en", "pl", "ru", "fr", "es", "de"};
    char line[96];
    for (size_t l = 0; l < sizeof spoken / sizeof *spoken; l++) {
        const char *lang = spoken[l];
        for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
            const char *t = text_in(lang, fixed[i].id);
            int w = gfx_text_width(os_font(fixed[i].font), t, strlen(t), 0);
            if (w > fixed[i].room)
                printf("too wide (%d > %d): %s\n", w, fixed[i].room, t);
            CHECK(w <= fixed[i].room);
        }
        static const int counts[] = {1, 2, 5, 21, 22, 99};
        for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
            const gfx_font_t *font = os_font(OS_FONT_12_BOLD);
            text_broken(lang, line, sizeof line, counts[i]);
            CHECK(gfx_text_width(font, line, strlen(line), 0) <= GFX_W - 24);
            text_too_many_files(lang, line, sizeof line, 8);
            CHECK(gfx_text_width(font, line, strlen(line), 0) <= GFX_W - 24);
        }
    }
}

/* The same screens in the languages that have no scenes of their own. */
static void other_languages(void)
{
    for (int i = 0; i < LANGUAGES; i++) {
        const char *in = languages[i];
        fresh();
        month_events();
        open_in(in);
        CHECK(pictured("month", in));
        stage_press(OS_KEY_TAB, 0);
        CHECK(pictured("days", in));
        stage_press(OS_KEY_TAB, 0);
        CHECK(pictured("upcoming", in));
        stage_close();

        fresh();
        stage_file("/calendar/calendar.ics", repeating);
        open_in(in);
        keys(OS_KEY_TAB, 2);
        stage_press(OS_KEY_DOWN, 0);
        stage_press(OS_KEY_ENTER, 0);
        CHECK(pictured("details", in));
        stage_press(OS_KEY_ENTER, 0);
        CHECK(pictured("change", in));
        stage_press(OS_KEY_ESC, 0);
        stage_press(OS_KEY_BACKSPACE, 0);
        CHECK(pictured("delete-all", in));
        stage_press(OS_KEY_RIGHT, 0);
        stage_card_in(false);
        enter(0, 0);
        CHECK(pictured("not-deleted", in));
        stage_card_in(true);
        stage_close();

        fresh();
        stage_card_in(false);
        open_in(in);
        CHECK(pictured("no-card", in));
        stage_type("24.12 18:30-20 lunch");
        CHECK(pictured("add", in));
        enter(0, 0);
        CHECK(pictured("not-saved", in));
        stage_card_in(true);
        stage_close();

        fresh();
        stage_file("/calendar/calendar.ics",
                   "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nSUMMARY:No start\r\n"
                   "END:VEVENT\r\nBEGIN:VEVENT\r\nDTSTART:2026");
        open_in(in);
        CHECK(pictured("broken", in));
        stage_close();
    }
}

int main(int argc, char **argv)
{
    /* A number of changes and a seed run the test of faults alone, for longer. */
    if (argc > 2) {
        every_fault(atoi(argv[1]), (uint32_t)strtoul(argv[2], NULL, 10));
        TEST_END();
    }
    widths();
    grammar_lines();
    any_order();
    round_trips();
    reader();
    meaning();
    rules();
    approved();
    views();
    russian_keys();
    changing();
    adding();
    card();
    reminders();
    trouble();
    moved();
    far_away();
    reopened();
    card_trouble();
    one_of_series();
    twins();
    only_new();
    swaps();
    extremes();
    large();
    every_fault(300, 1);
    half_done();
    same_size();
    cut_end();
    never_the_same();
    other_languages();
    left_out();
    alone();
    TEST_END();
}
