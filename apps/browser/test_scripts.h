/* Pages with scripts: what is fetched, what goes to the table that runs them, and what comes back.
 */

/* Waits for the scripts and the page after them. The browser is at another place then. */
static void runs(void)
{
    for (int i = 0; i < 400 && stage_app() != &app_scripts; i++)
        stage_wait(10);
    CHECK(stage_app() == &app_scripts);
    for (int i = 0; i < 4000 && stage_app() == &app_scripts; i++)
        stage_wait(10);
    CHECK(stage_app() == &observed);
    mind = stage_state();
    for (int i = 0; i < 400 && mind->mode != READ_VIEW; i++)
        stage_wait(10);
    CHECK_EQ(mind->mode, READ_VIEW);
}

static void waits_for(const char *start)
{
    for (int i = 0; i < 50 && !starts(sent(), start); i++)
        stage_wait(10);
    CHECK(starts(sent(), start));
}

/* Answers what is asked for, which has to be `url`. */
static void gives(const char *url, const char *type, const char *text)
{
    waits_for(url);
    CHECK(!strcmp(sent(), url));
    stage_http_text(200, type, text);
}

/* A script that puts a paragraph at the end of the page, and one that asks for another script. */
#define ADDS(text)                                                                                 \
    "console.log('adds', 1); var p = document.createElement('p'); p.textContent = '" text "'; "    \
    "document.body.appendChild(p);"
#define ASKS(src)                                                                                  \
    "var s = document.createElement('script'); s.src = '" src "'; document.head.appendChild(s);"

/* A page that is empty without its scripts gets them without being asked. */
static void scripts_alone(void)
{
    fresh();
    stage_type("szlaki.example/app/");
    stage_http_text(200, "text/html",
                    "<title>Szlaki</title><div id=root></div><script src=/a.js></script>"
                    "<script async src='https://www.googletagmanager.com/gtag/js?id=G-1'></script>"
                    "<script nomodule src=stary.js></script><script src='b.js?v=2'></script>");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(mind->now.frame && mind->now.named == 2 && mind->now.run == WITH_SCRIPTS);
    CHECK(stage_picture("scripts-come"));
    gives("https://szlaki.example/a.js", "text/javascript",
          "document.getElementById('root').innerHTML = "
          "'<h1>Zima na szlaku</h1><p>Pierwszy skrypt</p>';");
    gives("https://szlaki.example/app/b.js?v=2", "",
          ADDS("Drugi skrypt dopisał te słowa na końcu strony."));
    runs();
    CHECK(!strcmp(mind->now.title, "Szlaki") && mind->depth == 1);
    CHECK(!strcmp(mind->row[0].text, "Zima na szlaku"));
    CHECK(!strcmp(mind->row[1].text, "Pierwszy skrypt"));
    CHECK(mind->now.run == SCRIPTS_RAN && !mind->now.scripted);
    CHECK(stage_picture("scripts-ran"));
    press(OS_KEY_ESC);
    CHECK(mind->mode == HOME_VIEW && !mind->depth);
}

static const char camp[] =
    "<title>Obóz</title><link rel=stylesheet href=/night.css><h1>Obóz nad Wartą</h1><p>Zapisy na "
    "letni obóz żeglarski ruszają w marcu, a miejsc jest tyle co zwykle.</p><form action=/f><input "
    "name=q></form><img src=/moon.jpg alt=Przystań width=120 height=80><script src=/camp.js>"
    "</script>";

static void open_camp(void)
{
    fresh();
    stage_type("camp.example");
    stage_http_cookies("id=7; Path=/\n");
    stage_http_text(200, "text/html", camp);
    press(OS_KEY_ENTER);
    gives("https://camp.example/night.css", "text/css", "body{background:#0d1b2a;color:#dfe7ef}");
    for (int i = 0; i < 100 && strcmp(sent(), "https://camp.example/moon.jpg"); i++)
        stage_wait(10);
    give_moon();
    stage_wait(600);
    CHECK(mind->now.worn && mind->picture[0].state == PHOTO && mind->job == IDLE);
}

/* Any other page runs them for the key J. What came with it is not asked for again, and the pages
 * behind it and the cookies are still there. */
static void scripts_asked(void)
{
    open_camp();
    CHECK(mind->now.scripted && mind->now.run == AS_IT_CAME && !mind->now.frame);
    CHECK_EQ(mind->jar.used ? 1 : 0, 1);
    /* A second press takes it back. */
    press('j');
    CHECK_EQ(mind->now.run, WITH_SCRIPTS);
    CHECK(!strcmp(sent(), "https://camp.example/camp.js"));
    press('j');
    CHECK(mind->now.run == AS_IT_CAME && mind->job == IDLE);
    press('j');
    jar_t before = mind->jar;
    int asked = streams;
    gives("https://camp.example/camp.js", "text/javascript", ADDS("Zostały dwa miejsca."));
    runs();
    stage_wait(600);
    CHECK_EQ(streams, asked);
    CHECK(!memcmp(&before, &mind->jar, sizeof before));
    CHECK(mind->now.worn && mind->now.arrived == 1 && mind->picture[0].state == PHOTO);
    CHECK(mind->now.run == SCRIPTS_RAN && mind->depth == 1);
    web_row_t last = {0};
    CHECK(read_rows(&mind->now, mind->now.count - 1, 1, &last));
    CHECK(!strcmp(last.text, "Zostały dwa miejsca."));
    /* They ran, so the key does nothing more. */
    press('j');
    CHECK_EQ(mind->now.run, SCRIPTS_RAN);
    /* A page over it, and back. */
    stage_type("n");
    stage_type("szlaki.example");
    stage_http_text(200, "text/html",
                    "<p>Inna strona, która ma dość słów, żeby "
                    "czytać ją bez skryptu.<script>x</script>");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->depth, 2);
    press('j');
    runs();
    CHECK(mind->depth == 2 && !strcmp(mind->now.url, "https://szlaki.example"));
    press(OS_KEY_ESC);
    CHECK(mind->depth == 1 && !strcmp(mind->now.title, "Obóz"));
    CHECK(mind->now.run == SCRIPTS_RAN && mind->now.worn);
}

/* A script that others ask for comes before the next time. A page that stays empty is left alone
 * after the third. */
static void scripts_more(void)
{
    fresh();
    stage_type("szlaki.example");
    stage_http_text(200, "text/html", "<div id=root></div><script src=/a.js></script>");
    press(OS_KEY_ENTER);
    gives("https://szlaki.example/a.js", "", ASKS("/b.js"));
    runs();
    CHECK(mind->now.named == 2 && mind->now.asked == 1 && mind->now.run == WITH_SCRIPTS);
    gives("https://szlaki.example/b.js", "", ADDS("Ten tekst jest z drugiego skryptu na stronie."));
    runs();
    CHECK(mind->now.run == SCRIPTS_RAN && strstr(mind->row[0].text, "Ten tekst"));

    fresh();
    stage_type("szlaki.example");
    stage_http_text(200, "text/html", "<div id=root></div><script src=/1.js></script>");
    press(OS_KEY_ENTER);
    gives("https://szlaki.example/1.js", "", ASKS("/2.js"));
    runs();
    gives("https://szlaki.example/2.js", "", ASKS("/3.js"));
    runs();
    gives("https://szlaki.example/3.js", "", ASKS("/4.js"));
    runs();
    stage_wait(600);
    CHECK(mind->mode == READ_VIEW && mind->now.run == SCRIPTS_RAN && mind->now.rounds == ROUNDS);
    CHECK(mind->now.named == 4 && mind->now.asked == 3);
    CHECK(!strcmp(mind->row[0].text, T(SCRIPTS)));
}

/* What a script asks for comes before the page runs again, with the same chance and the same time.
 * Only the site of the page gets its cookies, and a script hears of a status such as 404. */
static void scripts_data(void)
{
    open_camp();
    press('j');
    gives("https://camp.example/camp.js", "text/javascript",
          "let says = t => { var p = document.createElement('p'); p.textContent = t; "
          "document.body.appendChild(p) };"
          "async function camp() { let r = await fetch('/dane?t=' + Date.now() + '&r=' + "
          "Math.random()), d = await r.json(); says(d.wolne + ' wolne miejsca, ' + r.status);"
          "r = await fetch('https://pogoda.example/dzis'); says(r.status + ' ' + r.ok + ' ' + "
          "await r.text());"
          "try { await fetch('https://www.google-analytics.com/g') } catch (e) { says(e.name) } }"
          "camp();");
    runs();
    CHECK(mind->now.run == WITH_SCRIPTS && mind->now.rounds == 1 && mind->now.named == 2);
    waits_for("https://camp.example/dane?t=");
    CHECK(strstr(sent(), "&r=0.") && strstr(stage_http_sent(NULL)->headers, "id=7"));
    stage_http_text(200, "application/json; charset=utf-8", "{\"wolne\": 2}");
    runs();
    CHECK(mind->now.run == WITH_SCRIPTS && mind->now.rounds == 2 && mind->now.named == 3);
    waits_for("https://pogoda.example/dzis");
    CHECK(!*stage_http_sent(NULL)->headers);
    int before = streams;
    stage_http_text(404, "text/html", "nie ma");
    runs();
    stage_wait(600);
    CHECK_EQ(streams, before);
    CHECK(mind->now.run == SCRIPTS_RAN && mind->now.rounds == 3 && mind->now.worn);
    static const char *const says[] = {"2 wolne miejsca, 200", "404 false nie ma", "TypeError"};
    for (int i = 0; i < 3; i++) {
        web_row_t row = {0};
        CHECK(read_rows(&mind->now, mind->now.count - 3 + i, 1, &row));
        CHECK(!strcmp(row.text, says[i]));
    }

    /* The third time is the last one, and then a request fails. So does one without an answer. */
    open_camp();
    press('j');
    gives("https://camp.example/camp.js", "text/javascript",
          "(async () => { let i = 1; try { for (;; i++) await fetch('/' + i) } catch (e) { "
          "var p = document.createElement('p'); p.textContent = 'Koniec na ' + i; "
          "document.body.appendChild(p) } })()");
    runs();
    gives("https://camp.example/1", "", "");
    runs();
    gives("https://camp.example/2", "", "x");
    runs();
    stage_wait(600);
    web_row_t last = {0};
    CHECK(mind->now.run == SCRIPTS_RAN && mind->now.rounds == ROUNDS);
    CHECK(read_rows(&mind->now, mind->now.count - 1, 1, &last));
    CHECK(!strcmp(last.text, "Koniec na 3"));
}

/* Opens the camp and asks for its scripts, which come as `text`. */
static void camp_runs(int status, const char *type, const char *text)
{
    open_camp();
    press('j');
    CHECK(!strcmp(sent(), "https://camp.example/camp.js"));
    if (status)
        stage_http_text(status, type, text);
}

static void still_there(const char *notice)
{
    CHECK_EQ(mind->mode, notice ? NOTICE_VIEW : READ_VIEW);
    CHECK(!notice || mind->notice == notice);
    if (notice)
        press(OS_KEY_ESC);
    CHECK(mind->mode == READ_VIEW && mind->depth == 1 && mind->now.worn);
    CHECK(!strcmp(mind->now.title, "Obóz") && mind->picture[0].state == PHOTO);
    CHECK_EQ(mind->now.run, SCRIPTS_RAN);
    press(OS_KEY_DOWN);
    CHECK_EQ(mind->mode, READ_VIEW);
}

/* Whatever goes wrong, the page is there as it came. */
static void scripts_fail(void)
{
    static const char more[] = ADDS("Zostały dwa miejsca.");
    /* No such script, a page in its place, one that is too long: the others run without it. */
    camp_runs(404, "text/html", "missing");
    runs();
    stage_wait(600);
    CHECK(mind->now.run == SCRIPTS_RAN && mind->now.worn);
    camp_runs(200, "text/html", more);
    runs();
    web_row_t last = {0};
    CHECK(read_rows(&mind->now, mind->now.count - 1, 1, &last) && !strstr(last.text, "dwa"));
    /* No network for a while. */
    camp_runs(0, NULL, NULL);
    stage_http(0, "", NULL, OS_OFFLINE);
    stage_wait(300);
    CHECK(mind->mode == READ_VIEW && mind->now.still && mind->now.run == WITH_SCRIPTS);
    CHECK_EQ(mind->job, IDLE);
    /* No memory, or the Portal has it. */
    for (int portal = 0; portal < 2; portal++) {
        camp_runs(0, NULL, NULL);
        stage_room(portal ? STAGE_PORTAL : STAGE_NO_ROOM);
        stage_http_text(200, "", more);
        stage_wait(600);
        stage_room(STAGE_ROOM);
        mind = stage_state();
        still_there(T(NO_SCRIPTS));
    }
    /* Flash is full, so the script is not there. */
    stage_flash(0, 0);
    camp_runs(200, "", more);
    runs();
    CHECK_EQ(mind->now.run, SCRIPTS_RAN);
    stage_flash(2 << 20, 2 << 20);
    stage_flash_fails(true);
    camp_runs(200, "", more);
    runs();
    CHECK_EQ(mind->now.run, SCRIPTS_RAN);
    stage_flash_fails(false);
    /* Esc while they run, and while their page is laid out. */
    camp_runs(200, "", more);
    for (int i = 0; i < 400 && stage_app() != &app_scripts; i++)
        stage_wait(10);
    stage_wait(20);
    stage_press(OS_KEY_ESC, 0);
    for (int i = 0; i < 40 && stage_app() == &app_scripts; i++)
        stage_wait(10);
    mind = stage_state();
    stage_wait(100);
    still_there(NULL);
}
