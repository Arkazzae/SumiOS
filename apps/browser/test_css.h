/* Pages in their own colours: what the sheets mean, and how they arrive. */
#pragma once

static lay_t lay; /* Like the one of the app, for pages that are laid out without it. */
static web_page_t dressed;
static uint8_t reel[200][CSS_TAPE];
static int reels;

static bool turn_reel(void *context)
{
    css_t *c = context;
    if (reels >= (int)(sizeof reel / sizeof *reel))
        return false;
    if (c->replay)
        memcpy(c->tape, reel[reels++], CSS_TAPE);
    else
        memcpy(reel[reels++], c->tape, CSS_TAPE);
    return true;
}

static void feed_page(const char *page, int step, bool fitting)
{
    html_start(&lay.html, &dressed);
    lay.html.css = &lay.css;
    lay.html.fitting = fitting;
    css_page(&lay.css, INK, PAPER, LINK);
    for (int i = 0, n = (int)strlen(page); i < n; i += step)
        html_feed(&lay.html, page + i, n - i < step ? n - i : step);
}

/* Lay out a page with an external sheet, in pieces of `step` bytes. Like the app it reads the
 * sheet twice for the variables and then for the rules, and the page twice. */
static finish_t wear(const char *css, const char *page, int step)
{
    css_t *c = &lay.css;
    release(&dressed.file);
    dressed = (web_page_t){.file = os_open("", OS_TEMP), .url = "https://site.example/"};
    memset(&lay, 0, sizeof lay);
    memset(lay.html.desk.map, 0xff, CSS_MAP);
    c->turn = turn_reel;
    c->context = c;
    reels = 0;
    c->map = lay.html.desk.map;
    c->pool = lay.html.desk.pool;
    c->words = (int)(sizeof lay.html.desk.pool / sizeof *c->pool);
    for (int round = VARIABLES; round <= RULES; round++) {
        css_sheet(c);
        c->keep = round == RULES;
        for (int i = 0, n = (int)strlen(css); i < n; i += step)
            css_feed(c, css + i, n - i < step ? n - i : step);
    }
    feed_page(page, step, true);
    CHECK(c->used + 2 * c->vars <= c->words);
    c->show = c->hidden / 4 > lay.html.shown;
    int tape = reels * CSS_TAPE + c->taped;
    css_rewind(c);
    reels = 0;
    feed_page(page, step, false);
    /* Both times the page had the same tags. */
    CHECK((reels - 1) * CSS_TAPE + c->taped == tape && !c->broken);
    return html_finish(&lay.html);
}

/* The same. Returns the rows. */
static const web_row_t *dress_up(const char *css, const char *page, int step)
{
    static web_row_t rows[40];
    CHECK_EQ(wear(css, page, step), HTML_DONE);
    memset(rows, 0, sizeof rows);
    for (int i = 0; i < dressed.count && i < 40; i++)
        CHECK(read_rows(&dressed, i, 1, &rows[i]));
    return rows;
}

/* The look of the first words of a page with one paragraph. */
static css_look_t look_of(const char *css, const char *page)
{
    const web_row_t *row = dress_up(css, page, 7);
    return lay.css.looks[row->look];
}

static unsigned ink_of(const char *css)
{
    return look_of(css, "<p class='a b' id=c>x</p>").raw;
}

static void css_colours(void)
{
    unsigned red = rgb(0xff0000), plain = rgb(INK);
    CHECK_EQ(ink_of("p{color:red}"), red);
    CHECK_EQ(ink_of("p{color:#f00}"), red);
    CHECK_EQ(ink_of("p{color:#FF0000ff}"), red);
    CHECK_EQ(ink_of("p{color:rgb(255,0,0)}"), red);
    CHECK_EQ(ink_of("p{color:rgb(100% 0% 0% / 1)}"), red);
    CHECK_EQ(ink_of("p{color:hsl(0, 100%, 50%)}"), red);
    CHECK_EQ(ink_of("p{color:hsl(360deg 100% 50%)}"), red);
    CHECK_EQ(ink_of("p{COLOR : Red !important ; }"), red);
    CHECK_EQ(ink_of("p{color:light-dark(red, blue)}"), red);
    CHECK_EQ(ink_of("p{color:#ff00}"), plain);
    CHECK_EQ(ink_of("p{color:#ff000}"), plain);
    CHECK_EQ(ink_of("p{color:reddish}"), plain);
    CHECK_EQ(ink_of("p{color:rgb(255,0)}"), plain);
    CHECK_EQ(ink_of("p{color:}"), plain);
    CHECK_EQ(ink_of("p{colour:red}"), plain);
    CHECK_EQ(look_of("p{background:url(a;b}c.png) #ff0000 no-repeat}", "<p>x</p>").paper, red);
    CHECK_EQ(look_of("p{background-color:rgba(255,0,0,0)}", "<p>x</p>").paper, rgb(PAPER));
    /* Variables, also ones that hold the inside of a colour or come later. */
    CHECK_EQ(ink_of(":root{--a:#f00}p{color:var(--a)}"), red);
    CHECK_EQ(ink_of("p{color:var(--a)}:root{--a:var(--b);--b:red}"), red);
    CHECK_EQ(ink_of("p{color:var(--none, red)}"), red);
    CHECK_EQ(ink_of("p{color:var(--none, var(--more, rgb(255 0 0)))}"), red);
    CHECK_EQ(ink_of(":root{--a:255 0 0}p{color:rgb(var(--a) / 100%)}"), red);
    CHECK_EQ(ink_of(":root{--a:var(--a)}p{color:var(--a)}"), plain);
}

static void css_cascade(void)
{
    unsigned red = rgb(0xff0000), blue = rgb(0x0000ff), plain = rgb(INK);
    CHECK_EQ(ink_of("p{color:blue}p{color:red}"), red);
    CHECK_EQ(ink_of(".a{color:red}p{color:blue}"), red);
    CHECK_EQ(ink_of("#c{color:red}.a.b{color:blue}"), red);
    CHECK_EQ(ink_of("p{color:red!important}#c{color:blue}"), red);
    CHECK_EQ(ink_of("p.a.b#c{color:red}"), red);
    CHECK_EQ(ink_of("p.x{color:red}"), plain);
    CHECK_EQ(ink_of("h1,.a , h2{color:red}"), red);
    CHECK_EQ(ink_of("body p{color:red}"), red);
    CHECK_EQ(ink_of("html>body>p{color:red}"), red);
    CHECK_EQ(ink_of("html > p{color:red}"), plain);
    CHECK_EQ(ink_of("div p{color:red}"), plain);
    CHECK_EQ(ink_of("*{color:red}"), red);
    /* What is not understood takes only its own rule along. */
    CHECK_EQ(ink_of("p:hover{color:blue}p::before{color:blue}p[id]{color:blue}h1+p{color:blue}"),
             plain);
    CHECK_EQ(ink_of("p:hover, .a{color:red}"), red);
    CHECK_EQ(ink_of("p:is(.a, .b){color:blue}p{color:red}"), red);
    CHECK_EQ(ink_of("/* p{ */p/**/{color/**/:red/*}*/}"), red);
    CHECK_EQ(ink_of("p{content:'}';color:red}"), red);
    CHECK_EQ(ink_of("p{content:\"\\\"}\";color:red}"), red);
    CHECK_EQ(ink_of("}p{color:red}"), red);
    CHECK_EQ(ink_of("<!-- p{color:red} -->"), red);
    CHECK_EQ(ink_of("p{color:red"), plain);
    CHECK_EQ(ink_of("@charset 'utf-8';p{color:red}"), red);
    CHECK_EQ(ink_of("@font-face{font-family:x}p{color:red}"), red);
    CHECK_EQ(ink_of("@media print{p{color:blue}}"), plain);
    CHECK_EQ(ink_of("@media (max-width:600px){p{color:blue}}"), plain);
    CHECK_EQ(ink_of("@media (prefers-color-scheme:dark){p{color:blue}}p{color:red}"), red);
    CHECK_EQ(ink_of("@media screen{p{color:red}}"), red);
    CHECK_EQ(ink_of("@layer base{@media all{p{color:red}}}"), red);
    CHECK_EQ(ink_of("@supports (x:y){p{color:blue}}p{color:red}"), red);
    /* A tag has the last word, but for !important. */
    CHECK_EQ(look_of("p{color:blue}", "<p style='color:red'>x</p>").raw, red);
    CHECK_EQ(look_of("p{color:blue!important}", "<p style='color:red'>x</p>").raw, blue);
    CHECK_EQ(look_of("", "<font color=red>x</font>").raw, red);
    CHECK_EQ(look_of("", "<font color=ff0000>x</font>").raw, red);
    CHECK_EQ(look_of("font{color:blue}", "<font color=red>x</font>").raw, blue);
    CHECK_EQ(look_of("", "<body bgcolor=#0000ff text=red>x").raw, red);
    CHECK_EQ(look_of("", "<body bgcolor=#0000ff text=red>x").paper, blue);
    CHECK_EQ(look_of("", "<body link=red><a href=/>x</a>").raw, red);
    /* In a sheet of the page itself, and after a tag that was not closed. */
    CHECK_EQ(look_of("", "<style>p{color:red}</style><p>x").raw, red);
    CHECK_EQ(look_of("", "<style media=print>p{color:red}</style><p>x").raw, plain);
    CHECK_EQ(look_of("li{color:red}", "<ul><li><li></ul>x").raw, plain);
    CHECK_EQ(look_of("li li{color:red}", "<ul><li><li>x</ul>").raw, plain);
}

/* Whatever two colours a page asks for, its words can be read. */
static void css_readable_words(void)
{
    char css[80];
    int poor = 0, lost = 0;
    for (unsigned i = 0; i < 4096; i++) {
        unsigned ink = i * 2654435761u >> 8, paper = (i + 77) * 2246822519u >> 8;
        snprintf(css, sizeof css, "p{color:#%06x;background:#%06x}", ink, paper);
        css_look_t look = look_of(css, "<p>x</p>");
        poor += css_contrast(look.ink, look.paper) < 4.5f;
        lost += look.paper != rgb(paper);
    }
    CHECK_EQ(poor, 0);
    CHECK_EQ(lost, 0);
}

static void css_boxes(void)
{
    const web_row_t *row;
    row = dress_up("i{display:none}u{visibility:hidden}",
                   "a<i>b<b>c</b></i><u>d</u><p hidden>e</p>f", 1);
    CHECK_EQ(dressed.count, 1);
    CHECK(!strcmp(row[0].text, "af"));
    row = dress_up("li{display:inline}", "<ul><li>one<li>two<li>three</ul>", 1);
    CHECK(!strcmp(row[0].text, "one  two  three") && !row[0].bullet);
    row = dress_up("ul{display:flex}", "<ul><li><a href=/1>one</a><li><a href=/2>two</a></ul>", 1);
    CHECK(!strcmp(row[0].text, "one  two") && row[0].spans == 2);
    row = dress_up("ul{list-style:none}", "<ul><li>one<li>two</ul><ol><li>three</ol>", 1);
    CHECK_EQ(dressed.count, 3);
    CHECK(!row[0].bullet && !row[0].item && !row[1].bullet && row[2].bullet);
    row =
        dress_up("p{text-align:right}", "<p>a</p><center>b</center><div align=center>c</div>d", 1);
    CHECK(row[0].align == 2 && row[1].align == 1 && row[2].align == 1 && !row[3].align);
    row = dress_up("p{white-space:pre}", "<p>a\n  b</p>", 1);
    CHECK_EQ(dressed.count, 2);
    CHECK(!strcmp(row[1].text, "b"));
    row = dress_up("p{border-bottom:1px solid}", "<p>a</p>b", 1);
    CHECK(!row[0].ruled && row[1].ruled);
    /* A page that hides itself whole is not empty. */
    dress_up("body{display:none}html{visibility:hidden}", "<body>x", 1);
    CHECK_EQ(dressed.count, 1);
    /* The same page in any pieces. */
    const char *css = "p{color:red}b{background:#ff0}", *page = "<p>one <b>two</b> <a href=x>3</a>";
    web_row_t whole = *dress_up(css, page, 4096);
    for (int step = 1; step < 9; step++)
        CHECK(!memcmp(&whole, dress_up(css, page, step), sizeof whole));
}

/* More of everything than there is room for. */
static void css_limits(void)
{
    static char css[70000], page[40000];
    size_t n = 0;
    for (int i = 0; i < 900; i++)
        n += (size_t)snprintf(css + n, sizeof css - n,
                              ".a .b%d .c .d .e{color:#%03x;background:#123}:root{--v%d:#%03x}", i,
                              i, i, i);
    dress_up(css, "<p class='a'>x", 512);
    CHECK_EQ(dressed.count, 1);
    /* Each tag has a style of its own, more than the tape knows by heart. */
    n = 0;
    for (int i = 0; i < 1000; i++)
        n += (size_t)snprintf(css + n, sizeof css - n, ".b%d{color:#%03x}", i, i);
    n = 0;
    for (int i = 0; i < 39; i++)
        n += (size_t)snprintf(page + n, sizeof page - n,
                              "<p class=b%d>x<p class=b%d>x<p class=b%d>x", i * 20, i * 20 + 7,
                              i * 20);
    const web_row_t *row = dress_up(css, page, 512);
    CHECK_EQ(lay.css.knows, CSS_KNOWN);
    for (int i = 0; i < 15; i++) {
        unsigned v = (unsigned)(i / 3 * 20 + (i % 3 == 1 ? 7 : 0));
        CHECK_EQ(lay.css.looks[row[i].look].raw, rgb((v >> 4 << 8 | (v & 15)) * 0x11));
    }
    n = 0;
    for (int i = 0; i < 1500; i++)
        n += (size_t)snprintf(page + n, sizeof page - n, "<div class=c%d>", i % 7);
    strcpy(page + n, "deep");
    for (int i = 0; i < 1500; i++)
        strcat(page, "</div>");
    strcat(page, "<p>after</p>");
    row = dress_up(".c1{color:red}p{color:blue}", page, 512);
    CHECK(!strcmp(row[0].text, "deep") && !strcmp(row[1].text, "after"));
    CHECK_EQ(lay.css.looks[row[1].look].raw, rgb(0x0000ff));
    CHECK(lay.css.deep <= 3 && !lay.css.over);
    /* More looks than the table holds. */
    n = 0;
    for (int i = 0; i < 200; i++)
        n += (size_t)snprintf(page + n, sizeof page - n, "<p style='color:#%02x0'>w</p>", i);
    dress_up("", page, 512);
    CHECK_EQ(dressed.count, 200);
    /* A page made to take for ever goes on without its rules. */
    n = 0;
    for (int i = 0; i < 80; i++)
        n +=
            (size_t)snprintf(css + n, sizeof css - n, ".z.y.x.w.v.u.t.s.r.q .none%d{color:red}", i);
    n = (size_t)snprintf(page, sizeof page,
                         "<div class='a b c d e f g h i j k l m q r s t u v w x "
                         "y z'><div><div><div>");
    while (n < 28000)
        n += (size_t)snprintf(page + n, sizeof page - n, "<i>a</i>");
    dress_up(css, page, 512);
    CHECK(dressed.count > 50 && lay.css.work < 2 * (uint32_t)CSS_WORK);
}

/* Let a page that is open get its sheets and its look, but not its pictures. */
static void get_dressed(void)
{
    for (int i = 0; i < 400 && mind->mode == READ_VIEW && undressed(mind); i++)
        stage_wait(20);
    stage_wait(20);
}

static const char shop[] =
    "<title>Harbour</title><link rel=stylesheet href='/main.css'>"
    "<link rel=stylesheet media=print href='/print.css'><link rel=icon href='/icon.png'>"
    "<div class=top><a href='/'>Harbour news</a></div><ul class=menu><li><a href='/new'>New</a>"
    "<li><a href='/old'>Old</a><li><a href='/all'>All</a></ul>"
    "<p class=story><a class=title href='/ferry'>The ferry runs again from Monday</a> "
    "<span class=tag>travel</span><p class=by>41 points by <a href='/u/ola'>ola</a> 3 hours ago";
static const char shop_css[] =
    "@import '/more.css';body{background:#f4f8f2}.top{background:#1e6b52;color:#fff}.top a{color:"
    "#fff;font-weight:bold;text-decoration:none}.menu li{display:inline}.title{color:#123;text-"
    "decoration:none;font-weight:700}.by,.by a{color:#777;font-size:80%}";

static void css_arrives(void)
{
    fresh();
    stage_type("harbour.example");
    stage_http_text(200, "text/html", shop);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(sent(), "https://harbour.example/main.css"));
    CHECK_EQ(mind->job, SHEET);
    CHECK_EQ(current(mind)->sheets, 1);
    /* Somebody reads before the sheet is there. */
    press(OS_KEY_DOWN);
    press(OS_KEY_DOWN);
    CHECK(!strcmp(mind->target, "https://harbour.example/new"));
    CHECK_EQ(current(mind)->count, 7);
    stage_http_text(200, "text/css", shop_css);
    stage_wait(300);
    CHECK(!strcmp(sent(), "https://harbour.example/more.css"));
    stage_http_text(200, "text/css", ".tag{background:#fd6;padding:0 4px}");
    get_dressed();
    CHECK(current(mind)->worn);
    CHECK_EQ(current(mind)->arrived, 2);
    CHECK_EQ(current(mind)->count, 5);
    CHECK(!strcmp(mind->target, "https://harbour.example/new"));
    CHECK(stage_picture("colours-link"));
    press(OS_KEY_UP);
    press(OS_KEY_UP);
    CHECK(stage_picture("colours-bar"));
    /* The plain look is kept beside it, and is remembered for the next page. */
    uint32_t end = current(mind)->end;
    press('c');
    get_dressed();
    CHECK(!current(mind)->worn && mind->plain);
    CHECK_EQ(current(mind)->count, 7);
    CHECK(stage_picture("colours-off"));
    end = current(mind)->end > end ? current(mind)->end : end;
    for (int i = 0; i < 6; i++) {
        press('c');
        get_dressed();
        CHECK_EQ(current(mind)->worn, i % 2 == 0);
    }
    CHECK_EQ(current(mind)->end, end);
    stage_close();
    begin();
    CHECK(mind->plain);
    stage_type("harbour.example");
    stage_http_text(200, "text/html", shop);
    press(OS_KEY_ENTER);
    stage_wait(300);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(sent(), "https://harbour.example")); /* No sheet that nobody wants. */
    CHECK(!current(mind)->worn);
    press('c');
    CHECK(!mind->plain);
    CHECK(!strcmp(sent(), "https://harbour.example/main.css"));
    stage_http_text(200, "text/css", shop_css + strlen("@import '/more.css';"));
    get_dressed();
    CHECK(stage_picture("colours"));
    stage_close();
    begin();
    CHECK(!mind->plain);
}

/* Sheets that move, are missing or never come leave a page that can be read. */
static void css_trouble(void)
{
    static const char page[] = "<link rel=stylesheet href='/a.css'><link rel=stylesheet href='/b'>"
                               "<p class=x>Text</p><a href='/next'>Next</a>";
    css_look_t look[CSS_LOOKS];
    fresh();
    stage_type("moved.example");
    stage_http_text(200, "text/html", page);
    press(OS_KEY_ENTER);
    stage_http_text(302, "text/html", "https://cdn.example/a.css");
    stage_wait(60);
    CHECK(!strcmp(sent(), "https://cdn.example/a.css"));
    stage_http_text(200, "text/css; charset=utf-8", ".x{color:red}");
    stage_wait(60);
    CHECK(!strcmp(sent(), "https://moved.example/b"));
    stage_http_text(404, "text/html", ".x{color:blue}");
    get_dressed();
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK_EQ(current(mind)->got, 2);
    CHECK_EQ(current(mind)->arrived, 1);
    CHECK(current(mind)->worn && looks_read(current(mind), look));
    CHECK_EQ(look[mind->row[0].look].raw, rgb(0xff0000));

    /* An answer that is no sheet, and a move to an address that is not safe. */
    press('r');
    stage_http_text(200, "text/html", page);
    stage_wait(200);
    stage_http_text(200, "text/html", ".x{color:blue}");
    stage_wait(60);
    stage_http_text(302, "text/html", "http://cdn.example/a.css");
    get_dressed();
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK_EQ(current(mind)->arrived, 0);
    CHECK(!current(mind)->worn); /* Nothing is left of its style. */

    /* Leave while the sheet is on its way, by a link, by Esc and to the address. */
    press('r');
    stage_http_text(200, "text/html", page);
    stage_wait(200);
    CHECK_EQ(mind->job, SHEET);
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    stage_http_text(200, "text/html", page);
    stage_wait(200);
    CHECK_EQ(mind->depth, 2);
    CHECK_EQ(mind->job, SHEET);
    press(OS_KEY_ESC);
    CHECK_EQ(mind->depth, 1);
    CHECK_EQ(mind->job, SHEET);
    press('n');
    CHECK_EQ(mind->mode, HOME_VIEW);
    CHECK_EQ(mind->job, IDLE);
    stage_type("other.example");
    stage_http_text(200, "text/html", "<p>Other</p>");
    press(OS_KEY_ENTER);
    stage_wait(200);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(mind->row[0].text, "Other"));
    CHECK(!current(mind)->styled && !current(mind)->worn);
    /* A key without a use here changes nothing for other pages either. */
    press('c');
    CHECK(!mind->plain);

    /* Without a connection the page stays as it is, without an alarm, and asks again later. */
    press('n');
    stage_type("moved.example");
    stage_http_text(200, "text/html", page);
    press(OS_KEY_ENTER);
    stage_services(false);
    stage_http(0, "", NULL, OS_OFFLINE);
    get_dressed();
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(mind->row[0].text, "Text"));
    CHECK(current(mind)->still && mind->due == OS_NEVER);
    stage_services(true);
    press(OS_KEY_RIGHT);
    stage_wait(300);
    CHECK_EQ(mind->job, SHEET);
    /* A server that stays silent does not keep anybody waiting. */
    stage_wait(16000);
    CHECK(current(mind)->got >= 1);
}

static const char night[] =
    "<title>Night</title><link rel=stylesheet href='/night.css'><nav class=top><a href='/'>Trails"
    "</a> <a href='/map'>Map</a></nav><div class=promo>Buy a lamp<img src=/lamp.jpg alt=Lamp></div>"
    "<h1>Night walk</h1><figure><img src=/moon.jpg width=150 height=200 alt=Moon><figcaption>The "
    "moon over the <a href='/ridge'>ridge</a>, an hour after dusk</figcaption></figure>"
    "<p>We go <b class=hot>without</b> lamps.</p><img class=map src=/map.png alt='The map' "
    "width=300 height=200><p>One</p><p>Two</p><p>Three</p><p>Four</p><p>Five</p><p>Six</p>";
static const char night_css[] =
    "body{background:#102a43;color:#d9e2ec}a{color:#f0b429}.top{background:#243b53}.promo{display:"
    "none}figure{background:#243b53}h1{text-align:center}.hot{color:#ff9b85}";

static const web_picture_t *picture_called(const char *url)
{
    for (int i = 0; i < current(mind)->pictures; i++)
        if (mind->picture[i].name == hash(url, strlen(url), HASH_START))
            return &mind->picture[i];
    return NULL;
}

/* Pictures that are there stay when the page gets another look, and so does the place. */
static void css_and_pictures(void)
{
    const char *moon = "https://trails.example/moon.jpg", *map = "https://trails.example/map.png";
    fresh();
    stage_type("trails.example");
    stage_http_text(200, "text/html", night);
    press(OS_KEY_ENTER);
    CHECK(!strcmp(sent(), "https://trails.example/night.css"));
    /* Somebody who wants no colours does not wait for them. */
    press('c');
    CHECK(mind->plain && !current(mind)->worn);
    stage_wait(100);
    CHECK(!strcmp(sent(), "https://trails.example/lamp.jpg"));
    stage_http_text(404, "", "");
    stage_wait(100);
    CHECK(!strcmp(sent(), moon));
    give_moon();
    stage_wait(1000);
    press(OS_KEY_RIGHT);
    press(OS_KEY_RIGHT);
    CHECK(!strcmp(sent(), map));
    stage_http(200, "image/png", mountain_png, sizeof mountain_png);
    stage_wait(1000);
    const web_picture_t *v = picture_called(map);
    CHECK(v && v->state == DRAWING && v->paper == rgb(PAPER));
    CHECK_EQ(picture_called(moon)->state, PHOTO);
    CHECK_EQ(current(mind)->pictures, 3);
    CHECK_EQ(mind->job, IDLE);
    press(OS_KEY_LEFT);
    press(OS_KEY_LEFT);
    while (strcmp(mind->target, "https://trails.example/ridge") && current(mind)->top < 20)
        press(OS_KEY_TAB);
    int place = 0;
    for (int i = 0; i < mind->visible; i++)
        place =
            mind->row[i].spans > 1 && mind->row[i].span[1].link == current(mind)->link ? i : place;
    uint32_t spent = current(mind)->spent;

    /* With the colours and without the lamp that they hide. */
    press('c');
    CHECK(!strcmp(sent(), "https://trails.example/night.css"));
    stage_http_text(200, "text/css", night_css);
    get_dressed();
    stage_wait(1000);
    CHECK(current(mind)->worn);
    CHECK_EQ(current(mind)->pictures, 2);
    CHECK(!picture_called("https://trails.example/lamp.jpg"));
    CHECK_EQ(picture_called(moon)->state, PHOTO);
    v = picture_called(map);
    CHECK(v->state == DRAWING && v->paper == rgb(0x102a43)); /* Mixed again, without asking. */
    CHECK(!strcmp(sent(), "https://trails.example/night.css"));
    CHECK_EQ(current(mind)->spent, spent);
    CHECK(!strcmp(mind->target, "https://trails.example/ridge"));
    CHECK(mind->row[place].spans > 1 && mind->row[place].span[1].link == current(mind)->link);
    CHECK(stage_picture("colours-photo"));
    press(OS_KEY_RIGHT);
    press(OS_KEY_UP);
    while (mind->row[0].picture != 2 && current(mind)->top < 20)
        press(OS_KEY_DOWN);
    CHECK(stage_picture("colours-map"));
    /* Back and forth, with the drawing on the paper of each look. */
    int top = current(mind)->top;
    press('c');
    get_dressed();
    stage_wait(1000);
    CHECK(!current(mind)->worn);
    v = picture_called(map);
    CHECK(v->state == DRAWING && v->paper == rgb(PAPER));
    CHECK_EQ(mind->row[0].picture, 3);
    press('c');
    get_dressed();
    stage_wait(1000);
    CHECK(current(mind)->worn && picture_called(map)->paper == rgb(0x102a43));
    CHECK_EQ(current(mind)->top, top);
    CHECK(!strcmp(sent(), "https://trails.example/night.css"));
    /* From the page alone to the whole screen and back. */
    stage_services(false);
    CHECK(!strcmp(mind->target, map));
    press(OS_KEY_ENTER);
    stage_wait(1000);
    CHECK(current(mind)->image);
    press(OS_KEY_ESC);
    CHECK(current(mind)->worn && picture_called(map)->state == DRAWING);
    stage_services(true);
}

/* The layout of pictures and captions under the style of a page. */
static void css_figures(void)
{
    const web_row_t *row;
    /* The caption beside a narrow picture, in its own look. */
    row = dress_up("figure{background:#00f;color:#fff}figcaption{color:#ff0}",
                   "<figure><img src=a.jpg width=90 height=120><figcaption>In the <a href=/s>snow"
                   "</a> of a long winter</figcaption></figure><p>Text</p>",
                   1);
    CHECK(row[0].picture == 1 && row[0].left && !strncmp(row[0].text, "In the snow", 11));
    CHECK_EQ(row[0].ground, rgb(0x0000ff));
    CHECK_EQ(lay.css.looks[row[0].look].raw, rgb(0xffff00));
    CHECK_EQ(lay.css.looks[row[0].look].face, CSS_NOTE_FACE);
    CHECK_EQ(lay.html.table[0].paper, rgb(0x0000ff));
    CHECK_EQ(row[SHOWN_ROWS - 1].ground, rgb(0x0000ff));
    CHECK(!strcmp(row[dressed.count - 1].text, "Text"));
    CHECK_EQ(row[dressed.count - 1].ground, rgb(PAPER));
    /* A description that waits has the look of the place where the picture is. */
    row = dress_up("div{color:#00f}img{background:#fff}",
                   "<div><a href=/x><img src=a.webp alt=Boat></a></div><p>Text", 1);
    CHECK(!strcmp(row[0].text, "Boat") && row[0].spans == 1);
    CHECK_EQ(lay.css.looks[row[0].tone[0]].paper, rgb(0xffffff));
    dress_up("",
             "<div style='background:#00f'><img src=a.jpg alt=Boat style='background:#fff'>"
             "</div><p>Text",
             1);
    CHECK_EQ(lay.html.table[0].paper, rgb(0xffffff));
    /* What is hidden takes no room, also not for its picture, and does not leave its marks. */
    row = dress_up(".x{display:none}",
                   "<a href=/y>One</a><div class=x><a href=/z><img src=a.jpg "
                   "alt=B></a><h1>C</h1><ul><li>D</ul></div><p>Two",
                   1);
    CHECK(dressed.count == 2 && !dressed.pictures && !strcmp(row[1].text, "Two"));
    CHECK(!row[1].spans && !row[1].item);
    /* A page that its scripts build gets what it says about itself, and no colours. */
    html_start(&lay.html, &dressed);
    lay.html.css = &lay.css;
    css_page(&lay.css, INK, PAPER, LINK);
    const char *app = "<title>App</title><meta name=description content=Words><script>x</script>"
                      "<div id=root></div>";
    html_feed(&lay.html, app, (int)strlen(app));
    CHECK_EQ(html_finish(&lay.html), HTML_BUILT);
}

static void site_colours(void)
{
    css_colours();
    css_cascade();
    css_readable_words();
    css_boxes();
    css_limits();
    css_figures();
    release(&dressed.file);
    css_arrives();
    css_trouble();
    css_and_pictures();
}
