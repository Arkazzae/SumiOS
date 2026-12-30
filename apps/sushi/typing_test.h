/* The tests of the keyboard and of the random numbers. */

/* --- The computer --- */

typedef struct {
    char text[20000]; /* What a computer with a Polish layout got. */
    size_t n;
    int presses, releases, doubles, wrong;
    bool down;
} got_t;

/* Reads the reports as a computer does. Its table is its own, not the app's. */
static void listen(got_t *g)
{
    static const char low[] = "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\#;'`,./";
    static const char high[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\n\x1b\b\t _+{}|~:\"~<>?";
    static const char from[] = "acelnosxzACELNOSXZ";
    static const char *const to[] = {"ą", "ć", "ę", "ł", "ń", "ó", "ś", "ź", "ż",
                                     "Ą", "Ć", "Ę", "Ł", "Ń", "Ó", "Ś", "Ź", "Ż"};
    uint8_t r[8];
    while (stage_hid_next(r)) {
        int others = r[1] | r[3] | r[4] | r[5] | r[6] | r[7];
        if (others || (r[0] & ~(2 | 64)))
            g->wrong++;
        if (!r[0] && !r[2]) {
            g->releases++;
            g->down = false;
            continue;
        }
        g->presses++;
        g->doubles += g->down; /* A second key without the release of the first. */
        g->down = true;
        if (r[2] < 4 || r[2] - 4 >= (int)sizeof low - 1) {
            g->wrong++;
            continue;
        }
        char c = (r[0] & 2 ? high : low)[r[2] - 4], one[2] = {c, 0};
        const char *add = one, *at = r[0] & 64 ? strchr(from, c) : NULL;
        if (r[0] & 64 && !at)
            g->wrong++;
        if (at)
            add = to[at - from];
        size_t k = strlen(add);
        if (g->n + k < sizeof g->text) {
            memcpy(g->text + g->n, add, k);
            g->n += k;
        }
        g->text[g->n] = 0;
    }
}

static void quiet(got_t *g)
{
    listen(g);
    memset(g, 0, sizeof *g);
}

/* --- To the screen --- */

/* A file with `text` is on the plate, and the screen for typing it is open. */
static void to_typing_in(const os_app_t *app, const char *language, const char *text)
{
    begin(language);
    stage_close();
    stage_open(app);
    stage_sushi(true);
    stage_hid_ways(true, true);
    stage_hid_refuse(0);
    stage_peer("");
    stage_file("/a.txt", text);
    down(3);
    enter();
    enter();
    for (int i = 0; i < 3; i++)
        press(OS_KEY_RIGHT);
    enter();
    down(1);
    press(OS_KEY_ENTER);
}

static void to_typing(const char *language, const char *text)
{
    to_typing_in(&device, language, text);
}

static const char *all_signs(void)
{
    static char t[400];
    int n = 0;
    for (int c = ' '; c < 127; c++)
        t[n++] = (char)c;
    snprintf(t + n, sizeof t - (size_t)n, "\n\tąćęłńóśźżĄĆĘŁŃÓŚŹŻ\r\nend\ra");
    return t;
}

static bool got_all(const got_t *g)
{
    static char want[400];
    size_t n = 0;
    for (const char *p = all_signs(); *p; p++) /* Every line end is one Enter. */
        if (*p != '\r')
            want[n++] = *p;
        else if (p[1] != '\n')
            want[n++] = '\n';
    want[n] = 0;
    if (strcmp(g->text, want))
        printf("typed \"%s\"\n", g->text);
    return !strcmp(g->text, want);
}

static got_t got;

/* The queue has room for any number of reports in each picture, so that a key is often still down
 * when the next one is refused, or when Esc comes. */
static void test_slow_queue(void)
{
    uint32_t r = 3;
    for (int turn = 0; turn < 60; turn++) {
        room_left = 1000000;
        to_typing("en", all_signs());
        stage_peer("Laptop");
        stage_wait(100);
        quiet(&got);
        room_left = 0;
        press(OS_KEY_ENTER);
        int stop = turn < 20 ? 100000 : turn - 15;
        for (int i = 0; i < 2000; i++) {
            r = r * 1664525 + 1013904223;
            room_left = (int)(r >> 24) % 5;
            if (i == stop) {
                room_left = 0;
                press(OS_KEY_ESC);
                stage_wait(200); /* The release does not get through yet. */
            }
            stage_wait(17);
        }
        listen(&got);
        CHECK(!got.down);
        CHECK_EQ(got.presses, got.releases);
        CHECK_EQ(got.doubles + got.wrong, 0);
        if (stop == 100000)
            CHECK(got_all(&got));
        else
            CHECK(got.n < 100 && !memcmp(got.text, all_signs(), got.n));
        stage_close();
    }
    room_left = 1000000;
}

/* Every character arrives once and in order, and every key comes up, also while the queue refuses
 * reports at random. */
static void test_every_sign(void)
{
    uint32_t r = 7;
    for (int turn = 0; turn < 40; turn++) {
        to_typing("en", all_signs());
        if (turn % 2)
            press(OS_KEY_RIGHT); /* USB. */
        stage_peer("Laptop");
        stage_wait(100);
        quiet(&got);
        press(OS_KEY_ENTER);
        for (int i = 0; i < 1500; i++) {
            if (turn > 1) {
                r = r * 1664525 + 1013904223;
                stage_hid_refuse((int)(r >> 24) % (turn % 5 + 2));
            }
            stage_wait(17);
            listen(&got);
            CHECK(got.presses - got.releases == got.down);
        }
        CHECK(got_all(&got));
        CHECK_EQ(got.doubles + got.wrong, 0);
        CHECK_EQ(got.releases, got.presses);
        CHECK(!got.down);
        stage_hid_refuse(0);
        press(OS_KEY_ENTER); /* Back to the menu, nothing more is typed. */
        stage_wait(500);
        listen(&got);
        CHECK(got_all(&got));
        stage_close();
    }
}

/* Nothing is typed before Enter on the screen that shows a computer. */
static void test_only_enter(void)
{
    static const unsigned others[] = {' ', 'a', OS_KEY_UP, OS_KEY_DOWN, OS_KEY_TAB, OS_KEY_BACKSPACE,
                                      OS_KEY_RIGHT, OS_KEY_LEFT};
    to_typing("en", "secret");
    quiet(&got);
    press(OS_KEY_ENTER);
    stage_wait(3000);
    press(OS_KEY_ENTER); /* There is no computer. */
    stage_peer("Laptop");
    stage_wait(3000); /* It is here now, but that Enter was not for it. */
    for (size_t i = 0; i < sizeof others / sizeof *others; i++) {
        press(others[i]);
        stage_wait(300);
    }
    listen(&got);
    CHECK_EQ(got.presses, 0);
    press(OS_KEY_ENTER);
    stage_wait(1000);
    listen(&got);
    CHECK(!strcmp(got.text, "secret"));
    /* And once: a held Enter does not begin again. */
    stage_close();
    to_typing("en", "abc");
    stage_peer("Laptop");
    stage_wait(200);
    quiet(&got);
    stage_hold(OS_KEY_ENTER, 4000);
    stage_wait(500);
    listen(&got);
    CHECK(!strcmp(got.text, "abc"));
    stage_close();
}

static char long_text[3000];

static void in_the_middle(const char *language)
{
    memset(long_text, 'a', sizeof long_text - 1);
    for (size_t i = 0; i < sizeof long_text - 1; i++)
        long_text[i] = (char)('a' + i % 26);
    to_typing(language, long_text);
    stage_peer("Laptop");
    stage_wait(200);
    quiet(&got);
    press(OS_KEY_ENTER);
    stage_wait(1000);
}

static bool let_go_of(void)
{
    os_hid_t state;
    os_hid_state(&state);
    return state.failed;
}

/* What was typed is the beginning, and no key is down. */
static void check_stopped(void)
{
    listen(&got);
    size_t n = got.n;
    CHECK(n > 5 && n < sizeof long_text - 5 && !memcmp(got.text, long_text, n));
    CHECK(!got.down);
    CHECK_EQ(got.presses, got.releases);
    CHECK_EQ(got.doubles + got.wrong, 0);
    stage_wait(3000);
    listen(&got);
    CHECK_EQ(got.n, n);
}

/* What comes in front of the app, such as the lock, takes its pictures and its keys. */
static bool covered;

static int64_t draw_if_seen(void *app, gfx_surface_t *s, int64_t now)
{
    return covered ? now + 100000 : app_sushi.draw(app, s, now);
}

static void test_stops(void)
{
    in_the_middle("en");
    stage_press(OS_KEY_ESC, 0);
    listen(&got);
    size_t at_once = got.n;
    check_stopped();
    CHECK_EQ(got.n, at_once); /* Not one more after Esc. */
    CHECK(stage_is_open());
    stage_close();

    /* A refused release is sent again. */
    in_the_middle("en");
    for (int i = 0; i < 7; i++) {
        stage_hid_refuse(i + 1);
        stage_wait(17);
    }
    stage_hid_refuse(3);
    esc();
    stage_wait(300);
    check_stopped();
    stage_close();

    /* The app closes, by itself or by the system. */
    in_the_middle("en");
    stage_close();
    listen(&got);
    CHECK(!got.down && got.presses == got.releases);

    /* The computer goes, and comes back. Nothing goes on by itself. */
    in_the_middle("en");
    stage_peer("");
    stage_wait(300);
    stage_peer("Laptop");
    stage_wait(300);
    check_stopped();
    press(OS_KEY_ENTER); /* Ready again, */
    listen(&got);
    size_t n = got.n;
    CHECK(n < 2000);
    memset(&got, 0, sizeof got);
    press(OS_KEY_ENTER); /* and from the beginning. */
    stage_wait(500);
    listen(&got);
    CHECK(got.n > 5 && !memcmp(got.text, long_text, got.n));
    stage_close();

    /* A queue that takes nothing any more is a lost connection. */
    in_the_middle("en");
    stage_hid_refuse(100000);
    stage_wait(4000);
    stage_hid_refuse(0);
    stage_wait(100);
    check_stopped();
    stage_close();

    /* No picture for more than a second: something was in front. */
    os_app_t seen = app_sushi;
    seen.draw = draw_if_seen;
    in_the_middle("en");
    stage_close();
    begin("en");
    stage_close();
    stage_file("/a.txt", long_text);
    stage_open(&seen);
    down(3);
    enter();
    enter();
    for (int i = 0; i < 3; i++)
        press(OS_KEY_RIGHT);
    enter();
    down(1);
    press(OS_KEY_ENTER);
    stage_peer("Laptop");
    stage_wait(200);
    quiet(&got);
    press(OS_KEY_ENTER);
    stage_wait(1000);
    covered = true;
    stage_wait(700); /* That long is only a slow moment. */
    covered = false;
    stage_wait(300);
    listen(&got);
    size_t before = got.n;
    stage_wait(500);
    listen(&got);
    CHECK(got.n > before);
    covered = true;
    stage_wait(1500);
    covered = false;
    stage_wait(100);
    check_stopped();
    char says[80];
    text_typed_of("en", says, sizeof says, (int)got.n, (int)sizeof long_text - 1);
    CHECK(strstr(says, " of 2999"));
    CHECK(stage_picture("typing-covered"));

    /* The lock closes the connection too, also with a key held down. The text is still there, and
     * Enter opens the connection again. */
    press(OS_KEY_ENTER);
    stage_wait(200);
    for (int turn = 0; turn < 8; turn++) {
        if (turn == 4) { /* The same over USB. */
            press(OS_KEY_RIGHT);
            stage_wait(300);
        }
        quiet(&got);
        press(OS_KEY_ENTER);
        stage_wait(1000);
        listen(&got);
        if (turn & 2) { /* The next letter goes down, and stays. */
            const uint8_t held[8] = {0, 0, (uint8_t)(4 + got.n % 26)};
            CHECK(!got.down && os_hid_send(1, held, 8));
        }
        covered = true;
        os_hid(OS_HID_OFF);
        stage_wait(turn % 2 ? 1500 : 300);
        covered = false;
        stage_wait(300);
        check_stopped();
        CHECK(let_go_of());
        press(OS_KEY_ENTER);
        stage_wait(400);
        CHECK(!let_go_of());
        listen(&got);
        CHECK(got.n < 1000);
    }
    for (int quick = 0; quick < 2; quick++) { /* Before anything is typed: open again without a key. */
        covered = true;
        os_hid(OS_HID_OFF);
        stage_wait(quick ? 600 : 1500);
        covered = false;
        stage_wait(400);
        CHECK(!let_go_of());
        listen(&got);
        CHECK(got.n < 1000);
    }
    stage_close();
}

/* The computer needs a moment for the last report, so the app does not let it go before. */
static void test_last_report(void)
{
    for (int way = 0; way < 4; way++) {
        to_typing("en", "abc");
        if (way & 1)
            press(OS_KEY_RIGHT);
        stage_peer("Laptop");
        stage_wait(300);
        quiet(&got);
        press(OS_KEY_ENTER);
        for (int i = 0; i < 100 && got.releases < 3; i++) {
            stage_wait(10);
            listen(&got);
        }
        CHECK(!strcmp(got.text, "abc") && !got.down);
        press(OS_KEY_ESC);
        press(way & 2 ? (way & 1 ? OS_KEY_LEFT : OS_KEY_RIGHT) : OS_KEY_ESC); /* The other way, or leaves. */
        CHECK(!let_go_of());
        int looks = 0;
        for (; looks < 40 && inside->now - inside->moving < 80000; looks++) {
            CHECK(!let_go_of());
            stage_wait(5);
        }
        CHECK(looks > 2 && looks < 40); /* 40: the app has stopped drawing. */
        stage_wait(300);
        CHECK_EQ(let_go_of(), !(way & 2));
        listen(&got);
        CHECK(!strcmp(got.text, "abc") && !got.down);
        stage_close();
    }
}

/* USB is still closing after the last time: another try, and no words about it. */
static void test_usb_again(void)
{
    to_typing("en", "abc");
    stage_wait(300);
    stage_peer("Laptop");
    stage_hid_ways(true, false);
    press(OS_KEY_RIGHT);
    for (int i = 0; i < 200 && !let_go_of(); i++)
        stage_wait(5);
    CHECK(let_go_of());
    stage_hid_ways(true, true);
    stage_wait(200);
    CHECK(!let_go_of());
    quiet(&got);
    press(OS_KEY_ENTER);
    stage_wait(500);
    listen(&got);
    CHECK(!strcmp(got.text, "abc"));
    stage_close();
    /* The Portal has the port, and lets it go later. Enter tries again and types nothing. */
    to_typing("en", "abc");
    stage_peer("Laptop");
    stage_hid_ways(true, false);
    press(OS_KEY_RIGHT);
    stage_wait(1000);
    CHECK(let_go_of());
    stage_hid_ways(true, true);
    stage_wait(1000);
    CHECK(let_go_of()); /* It does not ask all the time. */
    quiet(&got);
    press(OS_KEY_ENTER);
    stage_wait(500);
    CHECK(!let_go_of());
    listen(&got);
    CHECK_EQ(got.presses, 0);
    stage_close();
}

/* What a US keyboard cannot type is named before anything is sent. */
static void test_cannot(void)
{
    to_typing("pl", "abc é");
    stage_peer("Laptop");
    stage_wait(1500);
    quiet(&got);
    CHECK(stage_picture("typing-cannot-pl"));
    press(OS_KEY_ENTER);
    stage_wait(1000);
    listen(&got);
    CHECK_EQ(got.presses, 0);
    stage_close();
    /* U+F701 is no arrow. */
    to_typing("en", "a\xef\x9c\x81");
    stage_peer("Laptop");
    stage_wait(200);
    press(OS_KEY_ENTER);
    stage_wait(500);
    listen(&got);
    CHECK_EQ(got.presses, 0);
    stage_close();
}

/* --- Screens --- */

static void test_typing_screens(const char *language, int which)
{
    tongue = which;
    to_typing(language, "Zażółć gęślą jaźń o 18:00, stolik 7 przy oknie");
    stage_wait(1000);
    shot("typing-quiet", PL);
    stage_wait(500);
    shot("typing-none", EN | PL | RU);
    press(OS_KEY_RIGHT);
    stage_wait(1500);
    shot("typing-usb", EN | PL | RU);
    stage_peer("Laptop");
    stage_wait(300);
    shot("typing-ready", EN | PL | RU);
    press(OS_KEY_ENTER);
    stage_wait(200);
    shot("typing", EN | PL | RU);
    stage_wait(3000);
    shot("typing-done", EN | PL | RU);
    enter();
    shot("typed", PL);
    press(OS_KEY_ENTER);
    press(OS_KEY_LEFT);
    press(OS_KEY_ENTER);
    stage_wait(100);
    esc();
    shot("typing-stopped", EN | PL | RU);
    press(OS_KEY_ENTER);
    press(OS_KEY_ENTER);
    stage_wait(100);
    stage_peer("");
    stage_wait(100);
    shot("typing-lost", EN | PL | RU);
    esc();
    stage_hid_ways(false, false);
    press(OS_KEY_ENTER);
    stage_wait(400);
    shot("typing-no-bluetooth", EN | PL | RU);
    press(OS_KEY_RIGHT);
    stage_wait(400);
    shot("typing-no-usb", EN | PL | RU);
    esc();
    stage_sushi(false); /* The system from before. */
    press(OS_KEY_ENTER);
    stage_wait(400);
    shot("typing-newer", EN | PL | RU);
    esc();
    stage_sushi(true);
    stage_hid_ways(true, true);
    stage_close();
    begin(language);
    stage_random(5);
    down(1);
    enter();
    shot("makes", EN | PL | RU);
    down(3);
    stage_wait(300);
    shot("makes-more", EN | PL | RU);
    stage_close();
}

/* A computer that has a name. */
static void test_name(void)
{
    tongue = PL;
    to_typing_in(&app_sushi, "pl", "stolik 7 przy oknie");
    stage_peer("Laptop");
    stage_wait(400);
    shot("typing-ready-name", PL);
    stage_close();
}

/* The way that was chosen is there the next time. */
static void test_way(void)
{
    to_typing("en", "abc");
    press(OS_KEY_RIGHT);
    stage_wait(1500);
    CHECK(stage_picture("way-usb"));
    restart();
    down(3);
    enter();
    enter();
    for (int i = 0; i < 3; i++)
        press(OS_KEY_RIGHT);
    enter();
    down(1);
    enter();
    stage_wait(1500);
    CHECK(stage_picture("way-usb"));
    stage_close();
}

/* --- Out of nothing --- */

static void test_random(void)
{
    char first[80], second[80];
    begin("en");
    stage_random(1);
    down(1);
    enter();
    enter(); /* A UUID, version 4. */
    strcpy(first, served());
    CHECK_EQ(strlen(first), 36);
    CHECK(first[14] == '4' && strchr("89ab", first[19]));
    CHECK_EQ(strspn(first, "0123456789abcdef-"), 36);
    esc();
    /* The password: Space gives another, and what is on the belt is what is taken. */
    down(1);
    enter();
    down(1);
    press(' ');
    enter();
    strcpy(first, served());
    CHECK_EQ(strlen(first), make_info[PASSWORD].sizes[make_info[PASSWORD].usual]);
    esc();
    CHECK_EQ(files_in("/sushi/history"), 2);
    CHECK(stage_file_text("/sushi/history/000002.txt") &&
          strstr(stage_file_text("/sushi/history/000002.txt"), first));
    down(1);
    enter();
    down(1);
    press(OS_KEY_RIGHT);
    enter();
    strcpy(second, served());
    CHECK_EQ(strlen(second), make_info[PASSWORD].sizes[make_info[PASSWORD].usual + 1]);
    CHECK(strcmp(first, second));
    esc();
    /* A system that has no such numbers gives nothing, and never the weak ones. */
    int files = files_in("/sushi/history");
    stage_sushi(false);
    stage_time(&(os_time_t){.year = 2026, .month = 12, .day = 17, .hour = 14});
    down(1);
    enter();
    for (int i = 0; i < 6; i++) {
        enter();
        press(' ');
        press(OS_KEY_DOWN);
    }
    stage_wait(300);
    CHECK(stage_picture("makes-newer"));
    esc();
    esc();
    CHECK(!stage_is_open());
    CHECK_EQ(files_in("/sushi/history"), files);
    stage_sushi(true);
}

static void test_system(void)
{
    test_typing_screens("pl", PL);
    test_typing_screens("en", EN);
    test_typing_screens("ru", RU);
    test_way();
    test_name();
    test_every_sign();
    test_slow_queue();
    test_only_enter();
    test_stops();
    test_last_report();
    test_usb_again();
    test_cannot();
    test_random();
}
