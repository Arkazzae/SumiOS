#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calendar.h"
#include "gfx/text.h"
#include "stage/stage.h"
#include "test.h"
#include "text.h"

extern const os_app_t app_calendar;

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

    /* Deleting asks once. Esc keeps the event, Enter deletes it. */
    fresh();
    stage_file("/calendar/calendar.ics", repeating);
    open_in("pl");
    keys(OS_KEY_TAB, 2);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("delete-pl"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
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
    CHECK(home && home->alert && !strcmp(home->alert, "Za 10 min: Dentysta"));
    /* Ten minutes before 15:00 is 45 minutes from 14:05 and the seconds that passed. */
    int64_t left = home ? home->end - stage_now() : 0;
    CHECK(left > 44 * 60 * 1000000LL && left <= 45 * 60 * 1000000LL);

    /* At 14:55 the card stays until the end of the event, without an alert. */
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

/* --- When something is missing --- */

static void trouble(void)
{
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
    cal_read_start(&r, 60);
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

static void grammar_lines(void)
{
    cal_line_t line;
    char got[256];
    int32_t today = cal_day(2026, 12, 17);
    for (size_t i = 0; i < sizeof grammar / sizeof *grammar; i++) {
        cal_parse(grammar[i][0], today, 14 * 60 + 5, &line);
        describe(&line, got, sizeof got);
        if (strcmp(got, grammar[i][1])) {
            printf("\"%s\" is \"%s\", want \"%s\"\n", grammar[i][0], got, grammar[i][1]);
            test_failures++;
        }
    }
    /* Without the clock only a date with its year says which day. */
    cal_parse("22.12.2027 basen", NO_DAY, 0, &line);
    CHECK(!line.needs_clock && line.day == cal_day(2027, 12, 22));
    cal_parse("wt basen", NO_DAY, 0, &line);
    CHECK(line.needs_clock && line.day == NO_DAY);
    /* More words than the line has room for: the last ones stay in the title together. */
    char many[TYPED_MAX + 1] = "";
    for (int i = 0; i < 70; i++)
        strcat(many, i ? " a" : "A");
    strcat(many, " z");
    cal_parse(many, today, 0, &line);
    CHECK(!strcmp(line.title, many));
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
        cal_read_start(&r, 60);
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
        cal_read_start(&r, (int)(os_random() % 1500) - 720);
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
    cal_read_start(&r, 60);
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
    CHECK_EQ(cal_from_utc(600, 60), 660);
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
        {TEXT_DELETE_HINT, OS_FONT_12, 216},
        {TEXT_NOT_DELETED, OS_FONT_12_BOLD, 216},
        {TEXT_CHANGE_HINT, OS_FONT_12, 216},
        {TEXT_NOT_SAVED_CARD, OS_FONT_14, 198},
        {TEXT_NOT_SAVED_FULL, OS_FONT_14, 198},
        {TEXT_NOT_SAVED, OS_FONT_14, 198},
        {TEXT_SET_THE_TIME, OS_FONT_14, 198},
        {TEXT_NOTHING_PLANNED, OS_FONT_15, GFX_W - 24},
        {TEXT_TYPE_TO_ADD, OS_FONT_14, GFX_W - 24},
    };
    static const char *const languages[] = {"en", "pl"};
    char line[96];
    for (size_t l = 0; l < 2; l++) {
        const char *lang = languages[l];
        for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
            const char *t = text_in(lang, fixed[i].id);
            int w = gfx_text_width(os_font(fixed[i].font), t, strlen(t), 0);
            if (w > fixed[i].room)
                printf("too wide (%d > %d): %s\n", w, fixed[i].room, t);
            CHECK(w <= fixed[i].room);
        }
        static const int counts[] = {1, 2, 5, 22, 99};
        for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
            const gfx_font_t *font = os_font(OS_FONT_12_BOLD);
            text_broken(lang, line, sizeof line, counts[i]);
            CHECK(gfx_text_width(font, line, strlen(line), 0) <= GFX_W - 24);
            text_too_many_files(lang, line, sizeof line, 8);
            CHECK(gfx_text_width(font, line, strlen(line), 0) <= GFX_W - 24);
        }
    }
}

int main(void)
{
    widths();
    grammar_lines();
    reader();
    meaning();
    rules();
    approved();
    views();
    changing();
    adding();
    card();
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
    TEST_END();
}
