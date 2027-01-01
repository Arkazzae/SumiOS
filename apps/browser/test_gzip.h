/* Pages and sheets that come compressed, and what a broken or a hostile server can send. */

static uint8_t zipped[OS_RESPONSE_MAX];
static size_t zipped_bits;

static void put_bits(unsigned value, int n)
{
    for (int i = 0; i < n; i++, zipped_bits++) {
        if (zipped_bits / 8 >= sizeof zipped)
            abort();
        if (!(zipped_bits & 7))
            zipped[zipped_bits / 8] = 0;
        zipped[zipped_bits / 8] |= (uint8_t)((value >> i & 1) << (zipped_bits & 7));
    }
}

static void put_code(unsigned code, int n)
{
    for (int i = n; i--;)
        put_bits(code >> i, 1);
}

static void put_symbol(int s)
{
    if (s < 144)
        put_code(0x30 + (unsigned)s, 8);
    else if (s < 256)
        put_code(0x190 + (unsigned)s - 144, 9);
    else if (s < 280)
        put_code((unsigned)s - 256, 7);
    else
        put_code(0xc0 + (unsigned)s - 280, 8);
}

/* The data as literals, and what repeats within a window of bytes as copies of 3, 10 or 258. The
 * head has the fields that `flags` names. Gives the size. */
static int gzip(const char *text, size_t size, unsigned flags)
{
    static const uint8_t extra[] = {5, 0, 'A', 'p', 1, 0, 7};
    zipped_bits = 0;
    put_bits(0x8b1f, 16);
    put_bits(8 | flags << 8, 16);
    for (int i = 0; i < 6; i++)
        put_bits(i == 5 ? 3 : 0, 8);
    for (size_t i = 0; flags & 4 && i < sizeof extra; i++)
        put_bits(extra[i], 8);
    for (const char *p = "strona.html"; flags & 8; p++) {
        put_bits((uint8_t)*p, 8);
        if (!*p)
            break;
    }
    for (const char *p = "Uwaga"; flags & 16; p++) {
        put_bits((uint8_t)*p, 8);
        if (!*p)
            break;
    }
    if (flags & 2)
        put_bits(crc_32(0, zipped, zipped_bits / 8) & 0xffff, 16);
    put_bits(1 | 1 << 1, 3);
    for (size_t i = 0; i < size;) {
        static const struct {
            int length, symbol, extra;
        } copy[] = {{258, 285, 0}, {10, 264, 0}, {3, 257, 0}};
        int found = 0;
        for (int k = 0; k < 3 && !found; k++)
            for (int d = 1; d <= 4 && !found; d++)
                if (i >= (size_t)d && size - i >= (size_t)copy[k].length &&
                    !memcmp(text + i, text + i - d, (size_t)copy[k].length)) {
                    found = copy[k].length;
                    put_symbol(copy[k].symbol);
                    put_code((unsigned)d - 1, 5);
                }
        if (!found)
            put_symbol((uint8_t)text[i]);
        i += found ? (size_t)found : 1;
    }
    put_symbol(256);
    zipped_bits = (zipped_bits + 7) & ~(size_t)7;
    uint32_t sum = crc_32(0, (const uint8_t *)text, size);
    put_bits(sum & 0xffff, 16);
    put_bits(sum >> 16, 16);
    put_bits(size & 0xffff, 16);
    put_bits((unsigned)(size >> 16), 16);
    return (int)(zipped_bits / 8);
}

static void give_zipped(const char *type, const char *text)
{
    stage_http(200, type, zipped, gzip(text, strlen(text), 0));
}

/* What is open, to compare it with the same page that comes another way. */
typedef struct {
    web_page_t page;
    web_row_t row[64];
    web_picture_t picture[PICTURES];
} opened_t;

static void note(opened_t *o)
{
    memset(o, 0, sizeof *o);
    CHECK_EQ(mind->mode, READ_VIEW);
    if (mind->mode != READ_VIEW)
        return;
    o->page = *current(mind);
    CHECK(o->page.count <= 64 && read_rows(&o->page, 0, o->page.count, o->row));
    memcpy(o->picture, mind->picture, sizeof o->picture);
}

static void same(const opened_t *a, const opened_t *b)
{
    CHECK(a->page.count && a->page.count == b->page.count && a->page.body == b->page.body);
    CHECK(!strcmp(a->page.title, b->page.title) && a->page.pictures == b->page.pictures);
    CHECK(a->page.worn == b->page.worn && a->page.arrived == b->page.arrived);
    CHECK(!memcmp(a->row, b->row, sizeof a->row));
    CHECK(!memcmp(a->picture, b->picture, a->page.pictures * sizeof *a->picture));
}

static void asks(const char *url)
{
    fresh();
    stage_type(url);
    stage_press(OS_KEY_ENTER, 0);
}

/* A page, a text and results look the same as without it. */
static void gzip_pages(void)
{
    static const char results[] =
        "[{\"url\":\"https://owls.example/\",\"title\":[{\"value\":\"Owls "
        "at night\"}]}]";
    static const struct {
        const char *url, *type, *text;
    } given[] = {{"szlaki.example/dzien/1", "text/html; charset=utf-8", article},
                 {"szlaki.example/a.txt", "text/plain", "One  two\n\n   three <b>\nfour"},
                 {"owls", "application/json", results}};
    static opened_t plain, packed;
    for (int i = 0; i < 3; i++) {
        asks(given[i].url);
        CHECK_EQ(stage_http_sent(NULL)->flags, OS_HTTP_GZIP | OS_HTTP_COOKIES);
        stage_http_text(200, given[i].type, given[i].text);
        stage_wait(120);
        note(&plain);
        /* One byte at a time, so the first one comes alone, and then as usual. */
        for (int piece = 0; piece < 2; piece++) {
            crumbs = piece ? 0 : 1;
            asks(given[i].url);
            give_zipped(given[i].type, given[i].text);
            for (int k = 0; k < 2000 && mind->mode != READ_VIEW; k++)
                stage_wait(10);
            crumbs = 0;
            note(&packed);
            same(&plain, &packed);
        }
    }
    /* Pictures are packed already. */
    asks(given[0].url);
    give_zipped(given[0].type, given[0].text);
    stage_wait(120);
    CHECK(strstr(sent(), "widok.jpg") && !stage_http_sent(NULL)->flags);
    give_moon();
    stage_wait(1000);
    CHECK_EQ(mind->picture[0].state, PHOTO);
    /* A server may compress one all the same, and one that is open alone is taken that way. */
    asks("szlaki.example/widok.png");
    stage_http(200, "image/png", zipped, gzip((const char *)mountain_png, sizeof mountain_png, 0));
    stage_wait(1000);
    CHECK(mind->mode == READ_VIEW && current(mind)->image);
    asks("szlaki.example/widok.svg");
    give_zipped("image/svg+xml", "<svg/>");
    stage_wait(120);
    CHECK(mind->mode == NOTICE_VIEW && mind->notice == T(UNSUPPORTED));
}

/* A compressed page is read once for its names and its styles, and any other twice. That gives the
 * same looks, also when the page has more rules than there is room for. */
static void gzip_styles(void)
{
    static char page[20000];
    static opened_t way[2];
    static uint16_t screen[2][GFX_W * GFX_H];
    for (int kind = 0; kind < 4; kind++) {
        size_t n = (size_t)sprintf(page, "<head><style>:root{--t:#b00}.no,.no i{display:none}");
        for (int i = 0; i < (kind == 1 ? 5000 : 20); i++)
            n += (size_t)sprintf(page + n, kind == 1 ? "q," : ":root{--v%d:#%06x}", i, i);
        sprintf(page + n,
                "q{color:#123}.box a{color:#0a5}.late{background:#fd6;color:var(--t)}</style>"
                "%s<body><p class=no>Hidden<p class=box>One <a href=/a>two</a>"
                "<p class=late>Three<style>p{text-align:center}</style><p>Four",
                kind == 3 ? "<link rel=stylesheet href=/s.css>" : "");
        for (int i = 0; i < 2; i++) {
            asks("styl.example");
            mind->plain = kind == 2;
            if (i)
                give_zipped("text/html", page);
            else
                stage_http_text(200, "text/html", page);
            for (int k = 0; k < 2000 && mind->mode != READ_VIEW; k++)
                stage_wait(10);
            stage_wait(100);
            if (kind == 3)
                stage_http_text(200, "text/css", ".late{background:var(--v9)}.box{color:#a30}");
            get_dressed();
            note(&way[i]);
            memcpy(screen[i], stage_pixels(), sizeof screen[i]);
            mind->plain = false;
        }
        CHECK_EQ(way[1].page.worn, kind != 2);
        CHECK_EQ(way[1].page.count, kind == 2 ? 4 : 3);
        CHECK_EQ(way[1].page.arrived, kind == 3);
        same(&way[0], &way[1]);
        CHECK(!memcmp(screen[0], screen[1], sizeof screen[0]));
    }
}

static void gzip_sheets(void)
{
    static opened_t plain, packed;
    static uint16_t screen[2][2][GFX_W * GFX_H];
    for (int way = 0; way < 2; way++) {
        asks("harbour.example");
        give_zipped("text/html", shop);
        stage_wait(120);
        CHECK_EQ(mind->job, SHEET);
        CHECK_EQ(stage_http_sent(NULL)->flags, OS_HTTP_GZIP);
        if (way)
            give_zipped("text/css", shop_css);
        else
            stage_http_text(200, "text/css", shop_css);
        stage_wait(300);
        CHECK(!strcmp(sent(), "https://harbour.example/more.css"));
        if (way)
            give_zipped("text/css", ".tag{background:#fd6;padding:0 4px}");
        else
            stage_http_text(200, "text/css", ".tag{background:#fd6;padding:0 4px}");
        get_dressed();
        note(way ? &packed : &plain);
        memcpy(screen[way][0], stage_pixels(), sizeof screen[0][0]);
        press('c');
        get_dressed();
        CHECK(!current(mind)->worn);
        memcpy(screen[way][1], stage_pixels(), sizeof screen[0][0]);
    }
    CHECK(packed.page.worn && packed.page.arrived == 2);
    same(&plain, &packed);
    CHECK(!memcmp(screen[0], screen[1], sizeof screen[0]));
    CHECK(memcmp(screen[0][0], screen[0][1], sizeof screen[0][0]));
    /* A broken sheet is none at all. The page and its other sheets stay. */
    asks("harbour.example");
    give_zipped("text/html", shop);
    stage_wait(120);
    const char *rules = strchr(shop_css, ';') + 1;
    int n = gzip(rules, strlen(rules), 0);
    zipped[n - 6] ^= 1;
    stage_http(200, "text/css", zipped, n);
    get_dressed();
    const web_page_t *p = current(mind);
    CHECK(mind->mode == READ_VIEW && !p->worn && !p->arrived && p->got == p->sheets);
    CHECK_EQ(p->count, 7);
    /* One that is too long is cut, as it is without compression. */
    static char sheet[SHEET_LIMIT + 4096];
    memset(sheet, ' ', sizeof sheet - 1);
    memcpy(sheet, ".top{background:#1e6b52}", 24);
    memcpy(sheet + sizeof sheet - 40, ".story{background:#1e6b52}", 26);
    asks("harbour.example");
    give_zipped("text/html", shop);
    stage_wait(120);
    give_zipped("text/css", sheet);
    get_dressed();
    p = current(mind);
    CHECK(p->worn && p->arrived == 1);
    sheet_t kept;
    CHECK(sheet_read(p, 0, &kept) && kept.size == SHEET_LIMIT);
    /* A key does not wait for it, and it is asked for again when it was left. */
    asks("harbour.example");
    give_zipped("text/html", shop);
    stage_wait(120);
    give_zipped("text/css", sheet);
    for (int i = 0; i < 100 && mind->job != UNPACKING; i++)
        stage_wait(1);
    CHECK_EQ(mind->job, UNPACKING);
    stage_press(OS_KEY_DOWN, 0);
    CHECK(mind->job == UNPACKING && *mind->target);
    stage_press(OS_KEY_ESC, 0);
    CHECK(mind->mode == HOME_VIEW && mind->job == IDLE);
}

/* Without the consent of the owner nothing goes out, compressed or not. */
static void gzip_refused(void)
{
    fresh();
    stage_agrees(false);
    stage_type("harbour.example");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(mind->mode == NOTICE_VIEW && mind->notice == T(DENIED));
}

static void breaks(int size, const char *notice)
{
    asks("zly.example");
    stage_http(200, "text/html", zipped, size);
    stage_wait(1000);
    CHECK_EQ(mind->mode, notice ? NOTICE_VIEW : READ_VIEW);
    CHECK(!notice || (mind->notice == notice && !mind->loading.file));
}

static void gzip_broken(void)
{
    size_t size = strlen(shop);
    int n = gzip(shop, size, 0);
    for (int i = 1; i < n; i += i < 24 || i > n - 12 ? 1 : 29)
        breaks(i, T(FAILED));
    breaks(n, NULL);
    /* Every field that a head can have, alone and with the others, and its own check. */
    for (unsigned flags = 0; flags < 32; flags++) {
        n = gzip(shop, size, flags);
        breaks(n, NULL);
        CHECK_EQ(current(mind)->count, 7);
        if (flags & 2) {
            zipped[4] ^= 1;
            breaks(n, T(FAILED));
        }
    }
    static const struct {
        int at, change;
    } wrong[] = {{2, 1}, {3, 0x20}, {3, 0x80}, {3, 8}, {10, 4}, {-1, 1}, {-5, 1}, {-20, 0x40}};
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        n = gzip(shop, size, 0);
        zipped[wrong[i].at < 0 ? n + wrong[i].at : wrong[i].at] ^= (uint8_t)wrong[i].change;
        breaks(n, T(FAILED));
    }
    /* A name that never ends, and bytes after the end, which nobody reads. */
    n = gzip(shop, size, 8);
    memset(zipped + 10, 'a', sizeof zipped - 10);
    breaks(sizeof zipped, T(FAILED));
    n = gzip(shop, size, 0);
    memset(zipped + n, 'a', 100);
    breaks(n + 100, NULL);
    n = gzip("", 0, 0);
    breaks(n, T(EMPTY));
    /* Blocks without a single byte. */
    zipped_bits = 80;
    for (int i = 0; i < 16000; i++)
        put_bits(2, 10);
    asks("zly.example");
    stage_http(200, "text/html", zipped, (int)(zipped_bits / 8));
    for (int i = 0; i < 1000 && mind->mode != UNPACK_VIEW; i++)
        stage_wait(1);
    CHECK_EQ(mind->mode, UNPACK_VIEW);
    stage_wait(5000);
    CHECK(mind->mode == NOTICE_VIEW && mind->notice == T(FAILED));
}

/* A small file that would fill the card. */
static void gzip_bomb(void)
{
    enum { HUGE_PAGE = PAGE_LIMIT + (1 << 20) };
    char *page = malloc(HUGE_PAGE + 1);
    memset(page, ' ', HUGE_PAGE);
    memcpy(page, "<p>Start", 8);
    memcpy(page + HUGE_PAGE - 10, "<p>Koniec ", 10);
    page[HUGE_PAGE] = 0;
    asks("bomba.example");
    give_zipped("text/html", page);
    stage_wait(5000);
    CHECK_EQ(mind->mode, READ_VIEW);
    const web_page_t *p = current(mind);
    CHECK(p->cut && p->clipped && p->map - p->source == PAGE_LIMIT);
    CHECK_EQ(p->source, zipped_bits / 8);
    CHECK_EQ(p->count, 2); /* The second one says that it is not all. */
    CHECK(!strcmp(mind->row[0].text, "Start"));
    /* All but the last byte of what is allowed, and then just as much. */
    for (int more = 0; more < 2; more++) {
        page[PAGE_LIMIT + more] = 0;
        asks("bomba.example");
        give_zipped("text/html", page);
        stage_wait(5000);
        CHECK(mind->mode == READ_VIEW && current(mind)->cut == more);
        page[PAGE_LIMIT + more] = ' ';
    }
    /* Esc does not wait for the end, in none of its parts. */
    for (int mode = UNPACK_VIEW; mode <= LAYOUT_VIEW; mode++) {
        asks("bomba.example");
        give_zipped("text/html", page);
        for (int i = 0; i < 5000 && mind->mode != mode; i++)
            stage_wait(1);
        CHECK_EQ(mind->mode, mode);
        CHECK_EQ(mind->received, zipped_bits / 8);
        stage_press(OS_KEY_ESC, 0);
        CHECK(mind->mode == HOME_VIEW && !mind->loading.file);
    }
    free(page);
}

static void packed_sites(void)
{
    gzip_pages();
    gzip_styles();
    gzip_sheets();
    gzip_refused();
    gzip_broken();
    gzip_bomb();
}
