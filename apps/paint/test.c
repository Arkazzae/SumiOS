#include <string.h>

#include "stage/stage.h"
#include "test.h"
#include "words.h"

#include "paint.h"

extern const os_app_t app_paint;

/* --- Moving and painting through the keys --- */

static void tap(unsigned code, unsigned held)
{
    stage_press(code, held);
    stage_wait(20);
}

/* Holds an arrow just long enough to go `n` pixels. */
static void arrow_px(unsigned code, int n)
{
    if (n <= 0)
        return;
    int ms = 0;
    while (arrow_distance((int64_t)ms * 1000) / 256 < n)
        ms++;
    stage_key(code, 0, OS_PRESS);
    if (ms)
        stage_wait(ms);
    stage_key(code, 0, OS_RELEASE);
    stage_wait(20);
}

static int at_x, at_y;

/* To the corner x, y: first into the top left corner, then from there. */
static void go(int x, int y)
{
    if (x < at_x) {
        arrow_px(OS_KEY_LEFT, 300);
        at_x = 0;
    }
    if (y < at_y) {
        arrow_px(OS_KEY_UP, 300);
        at_y = 0;
    }
    arrow_px(OS_KEY_RIGHT, x - at_x);
    arrow_px(OS_KEY_DOWN, y - at_y);
    at_x = x;
    at_y = y;
}

static void space_down(void)
{
    stage_key(' ', 0, OS_PRESS);
    stage_wait(20);
}

static void space_up(void)
{
    stage_key(' ', 0, OS_RELEASE);
    stage_wait(20);
}

static void dab(int x, int y)
{
    go(x, y);
    space_down();
    space_up();
}

/* Tab, the tool and its size or kind, Tab. */
static void use(int tool, int size)
{
    tap(OS_KEY_TAB, 0);
    for (int i = 0; i < TOOLS; i++)
        tap(OS_KEY_LEFT, 0);
    for (int i = 0; i < tool; i++)
        tap(OS_KEY_RIGHT, 0);
    for (int i = 0; i < 4; i++)
        tap(OS_KEY_DOWN, 0);
    for (int i = 0; i < size; i++)
        tap(OS_KEY_UP, 0);
    tap(OS_KEY_TAB, 0);
}

static void colour(int key)
{
    static const char extra[] = "!@#$%^";
    tap((unsigned)key, strchr(extra, key) ? OS_SHIFT : 0);
}

/* A shape pulled out from one corner to another. */
static void pull(int x0, int y0, int x1, int y1)
{
    go(x0, y0);
    space_down();
    go(x1, y1);
    space_up();
}

/* A landscape with a house, a sun and flowers. */
static void scene(void)
{
    colour('!');
    use(BUCKET, 0);
    dab(120, 30);
    colour('6');
    use(SHAPE, LINE);
    pull(0, 100, 240, 88);
    use(BUCKET, 0);
    dab(120, 125);
    colour('5');
    use(BRUSH, 3);
    dab(212, 22);
    dab(205, 26);
    colour('0');
    use(SHAPE, RECTANGLE);
    pull(60, 62, 112, 100);
    colour('4');
    use(BUCKET, 0);
    dab(86, 80);
    colour('3');
    use(SHAPE, LINE);
    pull(56, 62, 86, 38);
    pull(86, 38, 116, 62);
    use(BUCKET, 0);
    dab(86, 52);
    colour('7');
    use(SHAPE, RECTANGLE);
    pull(76, 74, 96, 100);
    use(STAMP, FLOWER);
    colour('3');
    dab(28, 100);
    colour('9');
    dab(150, 96);
    colour('2');
    dab(204, 100);
    use(STAMP, STAR);
    colour('5');
    dab(30, 26);
    use(STAMP, HEART);
    colour('3');
    dab(140, 28);
    colour('4');
    use(BRUSH, 2);
    go(166, 54);
    colour('4');
}

/* A stroke with Space held while two arrows move at once. */
static void diagonal(unsigned way_x, unsigned way_y, int ms)
{
    space_down();
    stage_key(way_x, 0, OS_PRESS);
    stage_key(way_y, 0, OS_PRESS);
    stage_wait(ms);
    stage_key(way_x, 0, OS_RELEASE);
    stage_key(way_y, 0, OS_RELEASE);
    space_up();
    at_x = at_y = 1000; /* Not known exactly, so the next move starts from the corner. */
}

static void boat(void)
{
    colour('7');
    use(BUCKET, 0);
    dab(10, 10);
    colour('#');
    use(SHAPE, LINE);
    pull(0, 92, 240, 92);
    use(BUCKET, 0);
    dab(10, 120);
    colour('3');
    use(SHAPE, RECTANGLE);
    pull(80, 84, 160, 104);
    use(BUCKET, 0);
    dab(120, 94);
    colour('1');
    use(SHAPE, LINE);
    pull(118, 82, 118, 24);
    colour('2');
    pull(124, 28, 124, 76);
    pull(124, 76, 164, 76);
    pull(164, 76, 124, 28);
    use(BUCKET, 0);
    dab(132, 64);
}

static void smile(void)
{
    colour('5');
    use(BUCKET, 0);
    dab(10, 10);
    colour('1');
    use(SHAPE, ELLIPSE);
    pull(72, 20, 168, 116);
    use(BRUSH, 3);
    dab(102, 54);
    dab(138, 54);
    use(SHAPE, LINE);
    pull(96, 82, 120, 96);
    pull(120, 96, 144, 82);
}

static void lines(void)
{
    static const char colours[] = "34678923";
    use(BRUSH, 1);
    for (int i = 0; i < 8; i++) {
        colour(colours[i]);
        go(i % 2 ? 24 + i * 24 : 44 + i * 24, 20);
        diagonal(i % 2 ? OS_KEY_RIGHT : OS_KEY_LEFT, OS_KEY_DOWN, 1100 + i * 20);
    }
}

static void night(void)
{
    colour('#');
    use(BUCKET, 0);
    dab(10, 10);
    colour('^');
    use(SHAPE, LINE);
    pull(0, 100, 120, 80);
    pull(120, 80, 240, 104);
    use(BUCKET, 0);
    dab(10, 125);
    colour('5');
    use(BRUSH, 3);
    dab(180, 36);
    colour('#');
    dab(188, 30);
    colour('5');
    use(STAMP, 1);
    dab(40, 30);
    dab(100, 20);
    use(PENCIL, 1);
    dab(70, 50);
    dab(140, 44);
    dab(20, 70);
}

/* --- Files --- */

static int files_in(const char *folder_path)
{
    int at = 0, n = 0;
    bool folder;
    const void *data;
    size_t size, length = strlen(folder_path);
    for (const char *name; (name = stage_card_next(&at, &folder, &data, &size));)
        n += !strncmp(name, folder_path, length) && name[length] == '/';
    return n;
}

static uint8_t file[BMP_SIZE + 512];

/* Our own kind of file: one colour with a band of another across the middle. */
static size_t own_bmp(int ground, int band)
{
    bmp_header(file);
    for (int y = 0; y < GFX_H; y++)
        memset(file + BMP_HEADER + y * ROW, (y > 60 && y < 75 ? band : ground) * 17, ROW);
    return BMP_SIZE;
}

static void put32(uint8_t *b, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        b[i] = (uint8_t)(v >> 8 * i);
}

/* As another program writes it: the newest header, rows from the top down, two colours of its own
 * and some bytes between the palette and the pixels. */
static size_t foreign_bmp(void)
{
    uint32_t offset = 14 + 124 + 8 + 10;
    memset(file, 0, sizeof file);
    file[0] = 'B';
    file[1] = 'M';
    put32(file + 2, offset + PIXELS);
    put32(file + 10, offset);
    put32(file + 14, 124);
    put32(file + 18, GFX_W);
    put32(file + 22, (uint32_t)-GFX_H);
    file[26] = 1;
    file[28] = 4;
    put32(file + 46, 2);
    put32(file + 138, 0x00F01010); /* Red, as blue green red. */
    put32(file + 142, 0x00F0E020); /* Yellow. */
    for (int y = 0; y < GFX_H; y++)
        for (int x = 0; x < ROW; x++)
            file[offset + y * ROW + x] = y < 20 ? 0x11 : (x < ROW / 2 ? 0x00 : 0x10);
    return offset + PIXELS;
}

/* --- What the parser accepts --- */

static uint32_t seed = 7;

static uint32_t next_random(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static void parse_strangers(void)
{
    static const size_t places[] = {0, 1, 2, 10, 14, 18, 22, 26, 28, 30, 46, 54, 138};
    bmp_t bmp;
    uint8_t head[HEAD_MAX];
    size_t size = own_bmp(1, 2);
    CHECK(bmp_parse(file, HEAD_MAX, (uint32_t)size, &bmp) && !bmp.top_down);
    for (int i = 0; i < COLOURS; i++)
        CHECK_EQ(bmp.map[i], i);
    CHECK(!bmp_parse(file, HEAD_MAX, (uint32_t)size - 1, &bmp));
    for (size_t cut = 0; cut < 118; cut++) {
        memcpy(head, file, cut);
        CHECK(!bmp_parse(head, cut, (uint32_t)size, &bmp));
    }
    size = foreign_bmp();
    CHECK(bmp_parse(file, HEAD_MAX, (uint32_t)size, &bmp) && bmp.top_down);
    CHECK_EQ(bmp.map[0], 2);
    CHECK_EQ(bmp.map[1], 4);
    CHECK(!bmp_parse(file, 14 + 124 + 4, (uint32_t)size, &bmp));
    /* Random bytes, and good headers with a few bytes changed. Nothing may be read past the end,
     * and whatever is accepted must be safe to use. */
    for (int round = 0; round < 20000; round++) {
        size_t n = next_random() % (HEAD_MAX + 1);
        uint32_t file_size = next_random() % 40000;
        if (round % 2) {
            for (size_t i = 0; i < n; i++)
                head[i] = (uint8_t)next_random();
        } else {
            memcpy(head, file, HEAD_MAX);
            for (int k = 0; k < 3; k++)
                head[places[next_random() % 13] + next_random() % 4] = (uint8_t)next_random();
            n = HEAD_MAX;
        }
        uint8_t *exact = malloc(n ? n : 1);
        memcpy(exact, head, n);
        if (bmp_parse(exact, n, file_size, &bmp)) {
            CHECK(bmp.offset + (uint64_t)PIXELS <= file_size);
            for (int i = 0; i < COLOURS; i++)
                CHECK(bmp.map[i] < COLOURS);
        }
        free(exact);
    }
}

/* --- Fill, against a plain flood fill --- */

static void fill_by_hand(uint8_t *c, int x, int y, int colour)
{
    static int16_t todo[GFX_W * GFX_H * 4][2];
    int n = 0, target = pixel(c, x, y);
    if (target == colour)
        return;
    todo[n][0] = (int16_t)x;
    todo[n++][1] = (int16_t)y;
    while (n) {
        n--;
        int px = todo[n][0], py = todo[n][1];
        if (px < 0 || py < 0 || px >= GFX_W || py >= GFX_H || pixel(c, px, py) != target)
            continue;
        uint8_t *b = &c[py * ROW + px / 2];
        *b = (uint8_t)(px & 1 ? (*b & 0xF0) | colour : (*b & 0x0F) | colour << 4);
        int around[4][2] = {{px - 1, py}, {px + 1, py}, {px, py - 1}, {px, py + 1}};
        for (int k = 0; k < 4; k++) {
            todo[n][0] = (int16_t)around[k][0];
            todo[n++][1] = (int16_t)around[k][1];
        }
    }
}

static void fill_mazes(void)
{
    static paint_t p;
    static uint8_t want[PIXELS];
    for (int round = 0; round < 12; round++) {
        memset(&p, 0, sizeof p);
        /* Noise of two colours makes thousands of small runs, more than the stack holds. */
        for (int i = 0; i < PIXELS; i++) {
            uint32_t r = next_random();
            p.canvas[0][i] = (uint8_t)((r & 3 ? 1 : 0) << 4 | (r & 12 ? 1 : 0));
        }
        if (round % 3 == 0)
            for (int y = 0; y < GFX_H; y += 4)
                memset(p.canvas[0] + y * ROW + (y / 4 % 2) * 2, 0, ROW - 2);
        memcpy(p.canvas[1], p.canvas[0], PIXELS);
        memcpy(want, p.canvas[0], PIXELS);
        int x = (int)(next_random() % GFX_W), y = (int)(next_random() % GFX_H);
        p.colour = (uint8_t)(2 + round % 5);
        fill_by_hand(want, x, y, p.colour);
        bucket(&p, x, y);
        CHECK(!memcmp(p.canvas[0], want, PIXELS));
    }
    memset(p.canvas[0], 0x11, PIXELS);
    memcpy(p.canvas[1], p.canvas[0], PIXELS);
    p.colour = WHITE;
    box_t none = bucket(&p, 5, 5);
    CHECK(none.x0 >= none.x1);
}

/* --- Time that goes back a little, as keys come on the device --- */

static void key_at(void *memory, unsigned code, os_key_kind_t kind, int64_t now)
{
    os_key_t k = {(uint16_t)code, 0, kind};
    app_paint.key(memory, &k, now);
}

static void time_going_back(void)
{
    static uint16_t pixels[GFX_W * GFX_ROWS];
    gfx_surface_t s;
    paint_t *p = calloc(1, sizeof *p);
    int64_t now = 100000000, frame = 16812;
    gfx_surface_init(&s, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    stage_forget();
    app_paint.open(p, now);
    p->bar_until = now; /* The bar would cover the whole width. */
    for (int i = 0; i < 3; i++)
        app_paint.draw(p, &s, now += frame);
    key_at(p, ' ', OS_PRESS, now - frame);
    key_at(p, OS_KEY_RIGHT, OS_PRESS, now - frame + 100);
    int32_t last = p->x;
    int narrow = 0;
    for (int i = 0; i < 120; i++) {
        gfx_surface_clean(&s);
        int64_t next = app_paint.draw(p, &s, now += frame);
        CHECK(next >= now);
        CHECK(p->x >= last);
        /* After the hint went with the first key, a moving brush touches only a few columns. */
        if (i > 0 && p->x < (GFX_W - 4) * 256) {
            CHECK(s.dirty_x1 - s.dirty_x0 <= 48);
            narrow++;
        }
        last = p->x;
        if (i == 60)
            key_at(p, OS_KEY_DOWN, OS_PRESS, now - frame / 2);
        if (i == 61)
            key_at(p, OS_KEY_DOWN, OS_RELEASE, now - frame);
    }
    CHECK(p->x > GFX_W / 2 * 256 + 20 * 256);
    CHECK(narrow > 5);
    key_at(p, OS_KEY_RIGHT, OS_RELEASE, now - frame);
    CHECK(p->x >= last);
    /* Spraying across a step back owes no dots. */
    key_at(p, ' ', OS_RELEASE, now);
    p->tool = SPRAY;
    key_at(p, ' ', OS_PRESS, now);
    app_paint.draw(p, &s, now + frame);
    key_at(p, ' ', OS_RELEASE, now);
    CHECK(p->spray_debt < 65536);
    app_paint.close(p);
    char path[PATH];
    size_t size = 0;
    drawing_path(path, p->name, NULL);
    CHECK(stage_file_bytes(path, &size) && size == BMP_SIZE);
    free(p);
}

static uint16_t screen_at(int x, int y)
{
    return stage_pixels()[y * GFX_W + x];
}

static uint16_t rgb565(uint32_t rgb)
{
    return gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
}

/* Into the gallery from the drawing, and to the entry `steps` to the left or right. */
static void to_gallery(int steps)
{
    tap(OS_KEY_ESC, 0);
    stage_wait(1000);
    for (; steps < 0; steps++)
        tap(OS_KEY_LEFT, 0);
    for (; steps > 0; steps--)
        tap(OS_KEY_RIGHT, 0);
    stage_wait(500);
}

static void approved_screens(void)
{
    stage_language("pl");
    stage_open(&app_paint);
    void (*const others[])(void) = {boat, smile, lines, night};
    for (int i = 0; i < 4; i++) {
        others[i]();
        to_gallery(0);
        tap('n', 0);
    }
    scene();
    CHECK(stage_picture("draw"));
    use(SPRAY, 2);
    tap(OS_KEY_TAB, 0);
    CHECK(stage_picture("tools"));
    tap(OS_KEY_TAB, 0);
    to_gallery(0);
    CHECK(stage_picture("gallery"));
    CHECK_EQ(files_in("/drawings"), 5);
    size_t size;
    const uint8_t *saved = stage_file_bytes("/drawings/Rysunek 5.bmp", &size);
    uint8_t head[BMP_HEADER];
    bmp_header(head);
    CHECK(saved && size == BMP_SIZE && !memcmp(saved, head, BMP_HEADER));
    /* The bottom row comes first: grass. */
    CHECK(saved && saved[BMP_HEADER] == 5 * 17);
    tap(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_language("en");
}

static void drawing(void)
{
    uint16_t sky = rgb565(palette[10]), black = rgb565(palette[0]);
    /* It opens with the last drawing, and the brush where it was. */
    stage_open(&app_paint);
    stage_wait(200);
    at_x = 166;
    at_y = 54;
    CHECK_EQ(screen_at(10, 10), sky);

    /* Undo takes a stroke back and brings it again. */
    colour('1');
    use(BRUSH, 1);
    dab(40, 40);
    go(60, 60);
    CHECK_EQ(screen_at(40, 40), black);
    tap(OS_KEY_BACKSPACE, 0);
    CHECK_EQ(screen_at(40, 40), sky);
    tap(OS_KEY_BACKSPACE, 0);
    CHECK_EQ(screen_at(40, 40), black);

    /* The other six colours take the place of the ten on the bar. */
    colour('#');
    CHECK(stage_picture("extra-colours"));

    /* Spray, then an ellipse while it is pulled out. */
    use(SPRAY, 3);
    go(40, 90);
    space_down();
    stage_wait(400);
    space_up();
    colour('8');
    use(SHAPE, ELLIPSE);
    go(150, 20);
    space_down();
    go(220, 70);
    CHECK(stage_picture("pulling"));
    space_up();
    use(STAMP, SMILE);
    tap(OS_KEY_TAB, 0);
    CHECK(stage_picture("stamps"));
    tap(OS_KEY_TAB, 0);
    colour('1');
    dab(200, 100);

    /* Close to the bottom the bar gets out of the way. */
    go(120, 128);
    colour('2');
    CHECK_EQ(screen_at(8 + 19 * 5 + 8, 124), rgb565(palette[5]));

    /* Tilting: the brush rolls to the right and paints while Space is down. */
    colour('1');
    use(PENCIL, 0);
    go(20, 20);
    tap('g', 0);
    stage_tilt(&(os_tilt_t){400, 0, 900});
    space_down();
    stage_wait(600);
    space_up();
    tap('g', 0);
    stage_tilt(&(os_tilt_t){0, 0, 1000});
    CHECK_EQ(screen_at(20, 20), black);
    CHECK_EQ(screen_at(40, 20), black);
    /* Shaken hard, from a level of the other sign, it stays on the screen. */
    stage_tilt(&(os_tilt_t){-32768, 32767, 0});
    tap('g', 0);
    stage_tilt(&(os_tilt_t){32767, -32768, 32767});
    stage_wait(1000);
    stage_tilt(&(os_tilt_t){-32768, 32767, -32768});
    stage_wait(1000);
    tap('g', 0);
    stage_tilt(&(os_tilt_t){0, 0, 1000});
    at_x = at_y = 1000;
    stage_close();
}

static void gallery(void)
{
    char name[300];
    stage_bytes("/drawings/Postcard.bmp", file, foreign_bmp());
    stage_bytes("/drawings/Photo.bmp", file, 200);
    stage_bytes("/drawings/Empty.bmp", "", 0);
    memset(name, 0, sizeof name);
    memcpy(name, "/drawings/", 10);
    for (int i = 0; i < NAME_MAX; i++)
        name[10 + i] = "A long name for a drawing "[i % 26];
    memcpy(name + 10 + NAME_MAX, ".bmp", 5);
    stage_bytes(name, file, own_bmp(6, 1));
    stage_bytes("/drawings/Lost.new", file, own_bmp(4, 1));
    stage_bytes("/drawings/Cut.new", file, 1000);
    stage_bytes("/drawings/Postcard.new", file, 1000);
    stage_file("/drawings/Other.new", "Not ours");
    stage_bytes("/drawings/Blank.new", "", 0);
    stage_wait(2000);
    stage_bytes("/drawings/Newest.bmp", file, own_bmp(12, 4));

    stage_open(&app_paint);
    stage_wait(200);
    to_gallery(-20);
    CHECK(stage_file_bytes("/drawings/Lost.bmp", &(size_t){0}));
    CHECK(!stage_file_bytes("/drawings/Lost.new", &(size_t){0}));
    CHECK(!stage_file_bytes("/drawings/Cut.new", &(size_t){0}));
    CHECK(!stage_file_bytes("/drawings/Postcard.new", &(size_t){0}));
    CHECK(!stage_file_bytes("/drawings/Blank.new", &(size_t){0}));
    CHECK(stage_file_bytes("/drawings/Other.new", &(size_t){0}));
    CHECK(!repair("Other.bmp"));
    CHECK(stage_picture("newest"));

    /* Rename, with Polish letters, then to a name that is taken. */
    tap('r', 0);
    for (int i = 0; i < 6; i++)
        tap(OS_KEY_BACKSPACE, 0);
    stage_type("Łódź nocą");
    CHECK(stage_picture("naming"));
    tap(OS_KEY_ENTER, 0);
    stage_wait(500);
    CHECK(stage_file_bytes("/drawings/Łódź nocą.bmp", &(size_t){0}));
    CHECK(!stage_file_bytes("/drawings/Newest.bmp", &(size_t){0}));
    tap('r', 0);
    for (int i = 0; i < 9; i++)
        tap(OS_KEY_BACKSPACE, 0);
    stage_type("Lost\n");
    CHECK(stage_file_bytes("/drawings/Łódź nocą.bmp", &(size_t){0}));

    /* Then the oldest files, by name: the long name, Empty, Lost, Photo, Postcard. */
    tap(OS_KEY_RIGHT, 0);
    stage_wait(300);
    CHECK(stage_picture("long-name"));
    tap(OS_KEY_RIGHT, 0);
    stage_wait(300);
    CHECK(stage_picture("refused"));
    unsigned drawn = stage_drawn();
    tap(OS_KEY_ENTER, 0);
    CHECK(stage_is_open() && stage_drawn() > drawn);
    for (int i = 0; i < 3; i++)
        tap(OS_KEY_RIGHT, 0);
    tap(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(stage_picture("foreign"));

    /* Deleting asks first, with Keep chosen. The open drawing goes, and a new one takes its
     * place. */
    to_gallery(0);
    int count = files_in("/drawings");
    tap(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("delete"));
    tap(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    CHECK_EQ(files_in("/drawings"), count);
    tap(OS_KEY_BACKSPACE, 0);
    tap(OS_KEY_ENTER, 0);
    stage_wait(500);
    CHECK_EQ(files_in("/drawings"), count);
    tap(OS_KEY_BACKSPACE, 0);
    tap(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("delete-chosen"));
    tap(OS_KEY_ENTER, 0);
    stage_wait(500);
    CHECK_EQ(files_in("/drawings"), count - 1);
    CHECK(!stage_file_bytes("/drawings/Postcard.bmp", &(size_t){0}));
    tap(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

static bool half_saved(void)
{
    int at = 0;
    bool folder;
    const void *data;
    size_t size;
    for (const char *name; (name = stage_card_next(&at, &folder, &data, &size));)
        if (strstr(name, ".new") && !strstr(name, "Other"))
            return true;
    return false;
}

static void card_trouble(void)
{
    /* Without a card it says so at once, and drawing still works. In Polish, where the texts are
     * longest. */
    stage_language("pl");
    stage_card_in(false);
    stage_open(&app_paint);
    stage_wait(200);
    CHECK(stage_picture("no-card"));
    colour('3');
    use(BRUSH, 3);
    dab(60, 30);
    to_gallery(0);
    CHECK(stage_picture("no-card-gallery"));
    /* N asks before it gives up a drawing that cannot be saved, and any other key keeps it. */
    tap('n', 0);
    CHECK(stage_picture("lose"));
    tap('x', 0);
    CHECK(stage_picture("no-card-gallery"));
    /* The card comes back: the drawing is saved and the list appears. */
    int count = files_in("/drawings");
    stage_card_in(true);
    stage_wait(3000);
    CHECK_EQ(files_in("/drawings"), count + 1);
    tap(OS_KEY_BACKSPACE, 0);
    tap(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("delete-pl"));
    tap(OS_KEY_ESC, 0);
    CHECK_EQ(files_in("/drawings"), count + 1);
    tap(OS_KEY_ESC, 0);

    /* A full card. */
    stage_open(&app_paint);
    stage_wait(200);
    stage_card_space(0);
    dab(100, 60);
    stage_wait(3500);
    CHECK(stage_picture("card-full"));
    /* Opening another drawing asks with Keep chosen, and Enter keeps this one, dot and all. */
    to_gallery(0);
    tap(OS_KEY_RIGHT, 0);
    tap(OS_KEY_ENTER, 0);
    CHECK(stage_picture("lose-open"));
    tap(OS_KEY_ENTER, 0);
    tap(OS_KEY_LEFT, 0);
    tap(OS_KEY_ENTER, 0);
    CHECK(stage_picture("lose-kept"));
    stage_card_space(1 << 20);
    stage_wait(2500);

    /* The card goes in the middle of a save. The drawing is whole once it is back. */
    dab(140, 60);
    for (int i = 0; i < 400 && !half_saved(); i++)
        stage_wait(10);
    CHECK(half_saved());
    stage_card_in(false);
    stage_wait(100);
    CHECK(stage_picture("card-out"));
    stage_wait(1000);
    stage_card_in(true);
    stage_wait(2500);

    /* Given up: the second N starts a new drawing and the old one leaves no file. */
    int before = files_in("/drawings");
    stage_card_in(false);
    dab(60, 100);
    to_gallery(0);
    tap('n', 0);
    tap('n', 0);
    CHECK(stage_is_open());
    stage_card_in(true);
    stage_close();
    CHECK_EQ(files_in("/drawings"), before);

    /* Open the other, chosen, gives this drawing up. */
    stage_open(&app_paint);
    stage_wait(200);
    stage_card_space(0);
    dab(60, 100);
    to_gallery(0);
    tap(OS_KEY_RIGHT, 0);
    tap(OS_KEY_ENTER, 0);
    tap(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("lose-open-chosen"));
    tap(OS_KEY_ENTER, 0);
    stage_wait(500);
    CHECK(stage_picture("lose-open-done"));
    stage_card_space(1 << 20);
    stage_close();
    CHECK_EQ(files_in("/drawings"), before);
    stage_language("en");
    int at = 0;
    bool folder;
    const void *data;
    size_t size;
    for (const char *name; (name = stage_card_next(&at, &folder, &data, &size));) {
        CHECK(!strstr(name, ".new") || strstr(name, "Other.new"));
        if (!folder && !strcmp(name + strlen(name) - 4, ".bmp") && strstr(name, "Rysunek 6"))
            CHECK_EQ(size, BMP_SIZE);
    }
}

/* Files held open here use up what the card allows, so nothing more opens on it. */
static void hold_card(bool hold)
{
    static os_file_t *held[4];
    for (int i = 0; i < 4; i++) {
        char name[16];
        snprintf(name, sizeof name, "/held%d", i);
        if (hold) {
            stage_file(name, "x");
            held[i] = os_open(name, OS_READ);
        } else {
            os_close(held[i]);
            os_remove(name);
        }
    }
}

/* The gallery before there is a drawing. */
static void nothing_yet(const char *language)
{
    os_make_folder("/drawings");
    stage_language(language);
    stage_open(&app_paint);
    to_gallery(0);
    CHECK(pictured("empty", language));
    stage_close();
    hold_card(true);
    stage_open(&app_paint);
    to_gallery(0);
    CHECK(pictured("unreadable", language));
    hold_card(false);
    stage_wait(2100);
    CHECK(pictured("empty", language));
    stage_close();
}

static void no_card(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_paint);
    to_gallery(0);
    CHECK(pictured("no-card-gallery", language));
    stage_close();
    stage_card_in(true);
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_HINT, OS_FONT_14, 216, 0},
        {TEXT_DRAWINGS, OS_FONT_19_BOLD, 130, 0},
        {TEXT_PENCIL, OS_FONT_15_BOLD, 204, 0},
        {TEXT_BRUSH, OS_FONT_15_BOLD, 204, 0},
        {TEXT_SPRAY, OS_FONT_15_BOLD, 204, 0},
        {TEXT_BUCKET, OS_FONT_15_BOLD, 204, 0},
        {TEXT_SHAPE, OS_FONT_15_BOLD, 204, 0},
        {TEXT_STAMP, OS_FONT_15_BOLD, 204, 0},
        {TEXT_NOT_KEPT, OS_FONT_12_BOLD, 216, 0},
        {TEXT_NOT_SAVED_CARD, OS_FONT_12_BOLD, 216, 0},
        {TEXT_NOT_SAVED_FULL, OS_FONT_12_BOLD, 216, 0},
        {TEXT_NOT_SAVED_YET, OS_FONT_12_BOLD, 216, 0},
        {TEXT_NOT_SAVED_CARD, OS_FONT_14, 216, 0},
        {TEXT_NOT_SAVED_FULL, OS_FONT_14, 216, 0},
        {TEXT_NOT_SAVED_YET, OS_FONT_14, 216, 0},
        {TEXT_REFUSED, OS_FONT_14, 216, 0},
        {TEXT_UNREADABLE, OS_FONT_14, 216, 0},
        {TEXT_NOT_DELETED, OS_FONT_14, 216, 0},
        {TEXT_TAKEN, OS_FONT_14, 216, 0},
        {TEXT_NOT_RENAMED, OS_FONT_14, 216, 0},
        {TEXT_LOSE_NEW, OS_FONT_14, 216, 0},
        {TEXT_START, OS_FONT_14, 216, 0},
        {TEXT_PUT_CARD, OS_FONT_14, 216, 0},
        {TEXT_AGAIN, OS_FONT_14, 216, 0},
        {TEXT_LOSE, OS_FONT_15_BOLD, 216, 0},
        {TEXT_EMPTY, OS_FONT_15_BOLD, 216, 0},
        {TEXT_NO_CARD, OS_FONT_15_BOLD, 216, 0},
        {TEXT_UNREADABLE, OS_FONT_15_BOLD, 216, 0},
        {TEXT_DELETE, OS_FONT_15_BOLD, 216, 0},
        {TEXT_NOT_OPENED, OS_FONT_12_BOLD, 216, 0},
    };
    WORDS_FIT(places);
    both_fit(TEXT_KEEP, OS_FONT_12_BOLD, TEXT_OPEN_INSTEAD, OS_FONT_12_BOLD, 192);
    both_fit(TEXT_KEEP, OS_FONT_12_BOLD, TEXT_DELETE_IT, OS_FONT_12_BOLD, 192);
}

static void from_files(void)
{
    const char *path = "/art/trip/lake.BMP";
    stage_language("ru");
    stage_forget();
    stage_bytes(path, file, own_bmp(6, 3));
    stage_file("/drawings/lake.BMP", "leave me alone");
    stage_file("/drawings/Рисунок 1.new", "another program");
    int before = files_in("/drawings");
    stage_opened(path);
    stage_open(&app_paint);
    stage_wait(250);
    CHECK_EQ(screen_at(5, 5), rgb565(palette[6]));
    tap(OS_KEY_ESC, 0);
    CHECK(!stage_is_open() && files_in("/drawings") == before);

    stage_opened(path);
    stage_open(&app_paint);
    stage_wait(250);
    tap(' ', 0);
    stage_card_in(false);
    tap(OS_KEY_ESC, 0);
    CHECK(stage_is_open()); /* Keep the edit until it can be saved. */
    stage_card_in(true);
    tap(OS_KEY_ESC, 0);
    CHECK(!stage_is_open() && files_in("/drawings") == before + 1);
    size_t size;
    const void *original = stage_file_bytes(path, &size);
    CHECK(original && size == BMP_SIZE && !memcmp(original, file, size));
    const void *saved = stage_file_bytes("/drawings/Рисунок 2.bmp", &size);
    CHECK(saved && size == BMP_SIZE && memcmp(saved, file, size));
    CHECK(!strcmp(stage_file_text("/drawings/lake.BMP"), "leave me alone"));
    CHECK(!strcmp(stage_file_text("/drawings/Рисунок 1.new"), "another program"));

    /* A gallery drawing is edited in place, an unreadable one never is. */
    stage_bytes("/drawings/known.bmp", file, BMP_SIZE);
    stage_opened("/drawings/known.bmp");
    stage_open(&app_paint);
    stage_wait(250);
    tap(' ', 0);
    tap(OS_KEY_ESC, 0);
    saved = stage_file_bytes("/drawings/known.bmp", &size);
    CHECK(saved && size == BMP_SIZE && memcmp(saved, file, size));
    stage_opened("/drawings/lake.BMP");
    stage_open(&app_paint);
    stage_wait(250);
    tap(' ', 0);
    tap(OS_KEY_ESC, 0);
    CHECK(!stage_is_open() && files_in("/drawings") == before + 2);
    CHECK(!strcmp(stage_file_text("/drawings/lake.BMP"), "leave me alone"));
}

int main(void)
{
    parse_strangers();
    fill_mazes();

    /* The first time: a hint, and a drawing nobody touched leaves no file. */
    stage_open(&app_paint);
    CHECK(stage_picture("first"));
    to_gallery(0);
    CHECK_EQ(files_in("/drawings"), 0);
    CHECK(stage_picture("empty"));
    tap(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    words();
    nothing_yet("pl");
    os_time_t time;
    os_time(&time);
    for (int i = 0; i < LANGUAGES; i++) {
        stage_time(&time); /* The pictures of the gallery show it. */
        nothing_yet(languages[i]);
        no_card(languages[i]);
    }
    stage_language("en");

    approved_screens();
    drawing();
    gallery();
    card_trouble();
    time_going_back();
    from_files();
    TEST_END();
}
