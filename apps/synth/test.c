#include "test.h"
#include "stage/stage.h"
#include "words.h"
/* The test looks inside, so it has a copy of the app here and counts the pixels that it paints. The
 * stage runs the app itself. */
static unsigned painted;
static void count_clip(gfx_surface_t *s, const gfx_rect_t *r)
{
    gfx_surface_clip(s, r);
    if (r)
        painted += (unsigned)(s->clip.w * s->clip.h);
}
#define gfx_surface_clip count_clip
#define app_synth        app_copy
#include "app.c"
#undef app_synth
extern const os_app_t app_synth;

enum { SCREEN = GFX_W * GFX_ROWS };

static uint32_t seed = 7;
static unsigned any(unsigned n)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % n;
}

/* --- On the stage --- */

static void chord(const char *keys, bool shift)
{
    for (; *keys; keys++)
        stage_key((unsigned char)*keys, shift ? OS_SHIFT : 0, OS_PRESS);
    stage_wait(200);
}

static void let(const char *keys)
{
    for (; *keys; keys++)
        stage_key((unsigned char)*keys, 0, OS_RELEASE);
    stage_wait(500);
}

/* True when the system has exactly these notes, in any order. */
static bool sounds(const char *want, os_wave_t wave)
{
    uint8_t notes[OS_NOTES_MAX];
    os_wave_t is;
    int count = stage_notes(notes, &is), found = 0;
    char *end;
    for (long note; note = strtol(want, &end, 10), end != want; want = end) {
        found++;
        if (!memchr(notes, (int)note, (size_t)count))
            return false;
    }
    return found == count && is == wave;
}

static void pictures(const char *folder)
{
    char name[24];
#define PICTURE_OK(id) (snprintf(name, sizeof name, "%s%s", folder, id), stage_picture(name))
    stage_open(&app_synth);
    CHECK(PICTURE_OK("start"));
    stage_press(OS_KEY_UP, 0);
    chord("n", false);
    CHECK(PICTURE_OK("a"));
    let("n");
    stage_press(OS_KEY_DOWN, 0);
    chord("zcb", false);
    CHECK(PICTURE_OK("c-major"));
    let("zcb");
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_UP, 0);
    chord("nqe", false);
    CHECK(PICTURE_OK("a-minor"));
    let("nqe");
    stage_press(OS_KEY_UP, 0);
    chord("gn2e", false);
    CHECK(PICTURE_OK("f-sharp"));
    let("gn2e");
    stage_press(OS_KEY_UP, 0);
    stage_press(' ', 0);
    chord("bmwr", false);
    let("bmwr");
    CHECK(PICTURE_OK("held"));
    stage_press(' ', 0);
    stage_wait(150);
    CHECK(PICTURE_OK("fading"));
    /* No chord, and music from the strip over the app. */
    chord("zxc7", false);
    CHECK(PICTURE_OK("others"));
    os_play(&(os_track_t){.source = "/a.mp3", .title = "A"}, 1, 0);
    stage_press('v', 0);
    CHECK(PICTURE_OK("busy"));
    os_stop();
    stage_close();
    stage_forget();
}

/* What the system gets for each key. */
static void keys(void)
{
    stage_open(&app_synth);
    CHECK(sounds("", OS_TRIANGLE));
    chord("zsxdcvgbhnjmq2w3er5t6y7u", false);
    CHECK(sounds("76 77 78 79 80 81 82 83", OS_TRIANGLE)); /* The last eight. */
    let("zsxdcvgbhnjmq2w3er5t6y7");
    CHECK(sounds("83", OS_TRIANGLE));
    let("u");
    CHECK(sounds("", OS_TRIANGLE));
    static const char plain[] = "zsxdcvgbhnjmq2w3er5t6y7u", shifted[] = "ZSXDCVGBHNJMQ@W#ER%T^Y&U";
    for (int i = 0; i < KEYS; i++) {
        char want[8];
        snprintf(want, sizeof want, "%d", 60 + i);
        for (int k = 0; k < 2; k++) {
            unsigned code = (unsigned char)(k ? shifted : plain)[i];
            stage_key(code, k ? OS_SHIFT : 0, OS_PRESS);
            CHECK(sounds(want, OS_TRIANGLE));
            stage_key(code, k ? OS_SHIFT : 0, OS_REPEAT);
            CHECK(sounds(want, OS_TRIANGLE));
            /* Shift may be up again by then. */
            stage_key(code, 0, OS_RELEASE);
            CHECK(sounds("", OS_TRIANGLE));
        }
    }
    for (unsigned code = 1; code < 0xffff; code++) /* No other key plays. */
        if (code != OS_KEY_ESC && (code > 127 || (!strchr(plain, (int)code) &&
                                                  !strchr(shifted, (int)code)))) {
            stage_key(code, 0, OS_RELEASE);
            CHECK_EQ(key_of(code), -1);
        }

    /* A key ends the note it started, in whatever octave the app is by then. */
    stage_key('z', 0, OS_PRESS);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(sounds("60", OS_TRIANGLE));
    stage_key('x', 0, OS_PRESS);
    CHECK(sounds("60 74", OS_TRIANGLE));
    stage_key('z', 0, OS_RELEASE);
    CHECK(sounds("74", OS_TRIANGLE));
    stage_press(OS_KEY_DOWN, 0);
    CHECK(sounds("74", OS_SQUARE));
    stage_key('x', 0, OS_RELEASE);
    CHECK(sounds("", OS_SQUARE));
    /* The octaves end at 2 and 6, the waves go round. */
    for (int i = 0; i < 9; i++)
        stage_press(OS_KEY_RIGHT, 0);
    chord("zu", false);
    CHECK(sounds("84 107", OS_SQUARE));
    let("zu");
    for (int i = 0; i < 9; i++)
        stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_DOWN, 0);
    chord("zu", false);
    CHECK(sounds("36 59", OS_SINE));
    let("zu");

    /* Held notes stay without their keys and end with Space, except those still down. */
    stage_press(' ', 0);
    stage_press('z', 0);
    stage_press('c', 0);
    stage_key('b', 0, OS_PRESS);
    CHECK(sounds("36 40 43", OS_SINE));
    stage_press(' ', 0);
    CHECK(sounds("43", OS_SINE));
    stage_key('b', 0, OS_RELEASE);
    CHECK(sounds("", OS_SINE));
    /* Fn is the system's, as in Fn and M for no sound. But a note always ends. */
    stage_key('m', OS_FN, OS_PRESS);
    CHECK(sounds("", OS_SINE));
    stage_key('m', 0, OS_PRESS);
    stage_key('m', OS_FN, OS_RELEASE);
    CHECK(sounds("", OS_SINE));

    /* Music takes the sound. The message stays until Enter, and then nothing old plays. */
    const os_track_t track = {.source = "/a.mp3", .title = "A"};
    stage_key('z', 0, OS_PRESS);
    CHECK(os_play(&track, 1, 0));
    stage_press('x', 0);
    CHECK(sounds("", OS_SINE));
    stage_press(OS_KEY_ENTER, 0);
    os_stop();
    stage_press('c', 0);
    stage_key('c', 0, OS_PRESS);
    CHECK(sounds("", OS_SINE)); /* Still the message. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(sounds("", OS_SINE));
    stage_key('b', 0, OS_PRESS);
    CHECK(sounds("43", OS_SINE));
    stage_press(' ', 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open() && !stage_notes(NULL, NULL));

    /* The octave, the wave and Hold are kept, the notes are not. */
    stage_open(&app_synth);
    CHECK(sounds("", OS_SINE));
    stage_press('z', 0);
    CHECK(sounds("36", OS_SINE));
    stage_close();
    stage_forget();
    /* Values that make no sense are not used. */
    static const saved_t wrong[] = {{VERSION, 9, 1, 0}, {VERSION, 1, 1, 0}, {VERSION, 4, 4, 0},
                                    {VERSION, 4, 1, 2}, {VERSION + 1, 4, 1, 0}};
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        stage_open(&app_synth);
        os_save("synth", &wrong[i], sizeof wrong[i]);
        const void *saved = stage_values(&(size_t){0});
        CHECK(saved);
        synth_t a = {0};
        app_copy.open(&a, 0);
        CHECK(a.is.octave == 4 && a.is.wave == OS_TRIANGLE && !a.is.hold && a.ready);
        stage_close();
        stage_forget();
    }
}

/* Random keys against a model that keeps, for each note, when it began and which key has it. */
static void at_random(void)
{
    static const char plain[] = "zsxdcvgbhnjmq2w3er5t6y7u", shifted[] = "ZSXDCVGBHNJMQ@W#ER%T^Y&U";
    struct {
        unsigned born;
        int key;
        bool down;
    } model[128] = {0};
    unsigned pressed[KEYS] = {0}; /* The code each key sent. */
    int octave = 4, wave = OS_TRIANGLE;
    bool hold = false;
    unsigned most = 0;
    stage_open(&app_synth);
    for (unsigned turn = 1; turn <= 4000; turn++) {
        unsigned what = any(20);
        int key = (int)any(KEYS);
        if (what == 0 && octave > 2) {
            stage_press(OS_KEY_LEFT, 0);
            octave--;
        } else if (what == 1 && octave < 6) {
            stage_press(OS_KEY_RIGHT, 0);
            octave++;
        } else if (what == 2) {
            stage_press(OS_KEY_DOWN, 0);
            wave = (wave + 1) % 4;
        } else if (what == 3) {
            stage_press(OS_KEY_UP, 0);
            wave = (wave + 3) % 4;
        } else if (what == 4) {
            stage_press(' ', 0);
            hold = !hold;
            for (int n = 0; n < 128; n++)
                if (!hold && !model[n].down)
                    model[n].born = 0;
        } else if (pressed[key] && what < 14) {
            stage_key(pressed[key], 0, OS_RELEASE);
            pressed[key] = 0;
            for (int n = 0; n < 128; n++)
                if (model[n].born && model[n].key == key) {
                    model[n].down = false;
                    if (!hold)
                        model[n].born = 0;
                }
        } else if (!pressed[key]) {
            pressed[key] = (unsigned char)(any(2) ? plain : shifted)[key];
            stage_key(pressed[key], 0, OS_PRESS);
            int note = 12 * octave + 12 + key, oldest = -1, count = 0;
            model[note].born = 0;
            for (int n = 0; n < 128; n++)
                if (model[n].born) {
                    count++;
                    if (oldest < 0 || model[n].born < model[oldest].born)
                        oldest = n;
                }
            if (count == 8)
                model[oldest].born = 0;
            model[note].born = turn;
            model[note].key = key;
            model[note].down = true;
        }
        if (any(4) == 0)
            stage_wait((int)any(120));
        uint8_t notes[OS_NOTES_MAX];
        os_wave_t is;
        unsigned count = (unsigned)stage_notes(notes, &is), want = 0;
        for (int n = 0; n < 128; n++)
            if (model[n].born) {
                want++;
                CHECK(memchr(notes, n, count));
            }
        CHECK_EQ(count, want);
        CHECK_EQ(is, wave);
        most = count > most ? count : most;
    }
    CHECK_EQ(most, 8);
    stage_close();
    stage_forget();
}

/* --- Names of chords --- */

static void names(const char *language, const char *const root[12], const char *const kind[10])
{
    static const char *const tones[10] = {"\0\4\7", "\0\3\7", "\0\4\7\12", "\0\3\7\12", "\0\4\7\13",
                                          "\0\3\6", "\0\4\10", "\0\5\7", "\0\2\7", "\0\7"};
    static const int sizes[10] = {3, 3, 4, 4, 4, 3, 3, 3, 3, 2};
    stage_language(language);
    for (int k = 0; k < 10; k++)
        for (int r = 0; r < 12; r++)
            for (int turned = 0; turned < sizes[k]; turned++) {
                synth_t a = {.count = (uint8_t)sizes[k]};
                for (int i = 0; i < sizes[k]; i++) /* The newest is not the highest. */
                    a.held[(i + turned) % sizes[k]].note =
                        (uint8_t)(48 + r + tones[k][i] + (i < turned ? 12 : 0));
                view_t v = {0};
                char is[60], line[48], letter_[4], want[60];
                name_chord(&a, &v);
                note_name(v.root, letter_);
                chord_name(&v, line, sizeof line);
                snprintf(is, sizeof is, "%s%s", letter_, line);
                /* Three pairs of names share their notes. Then the lowest note says which. */
                int from = r, called = k;
                if (k == 6)
                    from = (r + 4 * turned) % 12;
                if (k == 7 && turned == 1)
                    from = (r + 5) % 12, called = 8;
                if (k == 8 && turned)
                    from = (r + 7) % 12, called = 7;
                snprintf(want, sizeof want, "%s%s", root[from], kind[called]);
                CHECK(!strcmp(is, want));
            }
    /* One note, and notes that are no chord. */
    synth_t a = {.count = 1, .held = {{.note = 70}}};
    view_t v = {0};
    char line[48];
    name_chord(&a, &v);
    chord_name(&v, line, sizeof line);
    CHECK(v.root == 10 && !*line);
    a = (synth_t){.count = 4, .held = {{.note = 66}, {.note = 60}, {.note = 71}, {.note = 61}}};
    name_chord(&a, &v);
    chord_name(&v, line, sizeof line);
    char want[48];
    snprintf(want, sizeof want, " + %s %s %s", root[1], root[6], root[11]);
    CHECK(v.root == 0 && !strcmp(line, want));
}

/* --- Pictures one after another --- */

/* Every picture is what a new one would be. The columns it does not mark have to be right too. */
static unsigned sent;
static int64_t compare(synth_t *a, uint16_t *screen, int64_t now)
{
    static uint16_t fresh[SCREEN], before[SCREEN];
    gfx_surface_t s;
    synth_t b = *a;
    memcpy(before, screen, sizeof before);
    gfx_surface_init(&s, screen, GFX_W, GFX_ROWS, GFX_RGB565);
    gfx_surface_clean(&s);
    painted = 0;
    int64_t next = app_copy.draw(a, &s, now);
    unsigned once = painted;
    sent = s.dirty_x1 > s.dirty_x0 ? (unsigned)(s.dirty_x1 - s.dirty_x0) : 0;
    for (int i = 0; i < SCREEN; i++)
        CHECK(screen[i] == before[i] || (i % GFX_W >= s.dirty_x0 && i % GFX_W < s.dirty_x1));
    b.drawn = false;
    memset(fresh, 0x5a, sizeof fresh);
    gfx_surface_init(&s, fresh, GFX_W, GFX_ROWS, GFX_RGB565);
    CHECK_EQ(app_copy.draw(&b, &s, now), next);
    CHECK(!memcmp(screen, fresh, GFX_W * GFX_H * 2));
    painted = once;
    return next;
}

static void steps_equal_fresh(void)
{
    static uint16_t screen[SCREEN];
    static const char all[] = "zsxdcvgbhnjmq2w3er5t6y7u";
    synth_t a = {0};
    bool pressed[KEYS] = {0};
    int64_t now = 1000000, next = now;
    app_copy.open(&a, now);
    for (unsigned turn = 0; turn < 1500; turn++) {
        unsigned what = any(12);
        int key = (int)any(KEYS);
        os_key_t k = {(uint16_t)all[key], 0, pressed[key] ? OS_RELEASE : OS_PRESS};
        if (what < 5)
            pressed[key] = !pressed[key];
        else if (what < 9)
            k.code = (uint16_t[]){OS_KEY_LEFT, OS_KEY_RIGHT, OS_KEY_UP, ' '}[what - 5];
        if (what >= 5 && what < 9)
            k.kind = OS_PRESS;
        if (what < 9)
            app_copy.key(&a, &k, now);
        now += any(60000);
        next = compare(&a, screen, now);
        CHECK(next == OS_NEVER || (next > now && next <= now + PICTURE));
        if (what == 11 && next != OS_NEVER)
            now = next;
    }
    /* Everything ends, and the app rests. */
    for (int key = 0; key < KEYS; key++)
        if (pressed[key]) {
            app_copy.key(&a, &(os_key_t){(uint16_t)all[key], 0, OS_RELEASE}, now);
        }
    if (a.is.hold)
        app_copy.key(&a, &(os_key_t){' ', 0, OS_PRESS}, now);
    unsigned pictures_left = 0;
    while ((next = compare(&a, screen, now)) != OS_NEVER && pictures_left++ < 20)
        now = next;
    CHECK(next == OS_NEVER && pictures_left <= 13);
    compare(&a, screen, now += 5000000);
    CHECK(!painted && !sent);
}

/* What a key costs. */
static void costs(void)
{
    static uint16_t screen[SCREEN];
    synth_t a = {0};
    int64_t now = 1000000, next = now;
    app_copy.open(&a, now);
    compare(&a, screen, now);
    printf("first picture: %u pixels painted, %u columns sent\n", painted, sent);
#define KEY(c, kind_) app_copy.key(&a, &(os_key_t){c, 0, kind_}, now)
    static const char *const sets[] = {"z", "zcb"};
    for (int i = 0; i < 2; i++) {
        for (const char *c = sets[i]; *c; c++) {
            KEY((uint16_t)*c, OS_PRESS);
            next = compare(&a, screen, now);
            printf("%s, %c down: %u, %u\n", sets[i], *c, painted, sent);
        }
        CHECK(painted <= 72 * 240 + 16 * 61 + 13 * 33);
        next = compare(&a, screen, now = next);
        printf("%s, a picture of the wave: %u, %u\n", sets[i], painted, sent);
        CHECK_EQ(painted, WAVE_W * WAVE_H);
        KEY((uint16_t)sets[i][strlen(sets[i]) - 1], OS_RELEASE);
        next = compare(&a, screen, now);
        printf("%s, last up: %u, %u\n", sets[i], painted, sent);
        printf("%s, its glow:", sets[i]);
        for (int n = 0; n < 12 && next != OS_NEVER; n++) {
            next = compare(&a, screen, now = next);
            printf(" %u/%u", painted, sent);
        }
        printf("\n");
        for (const char *c = sets[i]; *c; c++)
            KEY((uint16_t)*c, OS_RELEASE);
        for (int n = 0; (next = compare(&a, screen, now)) != OS_NEVER && n < 20; n++)
            now = next;
        CHECK(next == OS_NEVER);
    }
    printf("memory of the app: %zu bytes\n", sizeof(synth_t));
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_ERROR, OS_FONT_17_BOLD, 126, 0},
        {TEXT_RETRY, OS_FONT_14, 126, 0},
        {TEXT_PLAY, OS_FONT_19_BOLD, 114, 0},
        {TEXT_LETTERS, OS_FONT_14, 114, 0},
        {TEXT_HOLD, OS_FONT_12_BOLD, 100, 0},
    };
    WORDS_FIT(places);
    static const int waves[] = {TEXT_SINE, TEXT_TRIANGLE, TEXT_SQUARE, TEXT_SAW};
    for (int l = 0; l < TEXT_LANGUAGES; l++)
        for (int i = 0; i < 4; i++) {
            const char *lang = text_codes[l];
            char line[48];
            text_sound(lang, line, sizeof line, text_in(lang, (text_t)waves[i]), 4);
            CHECK(fits(lang, line, OS_FONT_12_BOLD, 140, 0));
        }
}

int main(void)
{
    static const char *const polish[] = {"C", "Cis", "D", "Dis", "E", "F",
                                         "Fis", "G", "Gis", "A", "B", "H"},
                             *const polish_kinds[] = {"-dur", "-moll", "7", "-moll 7", "-dur 7+",
                                                      " zmn.", " zwiększ.", " sus4", " sus2", "5"},
                             *const english[] = {"C", "C#", "D", "D#", "E", "F",
                                                 "F#", "G", "G#", "A", "Bb", "B"},
                             *const english_kinds[] = {" ", "m", "7", "m7", "maj7",
                                                       "dim", "aug", "sus4", "sus2", "5"},
                             *const german_kinds[] = {"-Dur", "-Moll", "7", "m7", "maj7",
                                                      "dim", "aug", "sus4", "sus2", "5"},
                             *const french_kinds[] = {" ", "m", "7", "m7", "maj7",
                                                      " dim", " aug", " sus4", " sus2", "5"};
    names("pl", polish, polish_kinds);
    names("ru", english, english_kinds);
    names("es", english, english_kinds);
    names("fr", english, french_kinds);
    names("de", polish, german_kinds);
    names("en", english, english_kinds);
    keys();
    at_random();
    steps_equal_fresh();
    costs();
    pictures("en-");
    stage_language("pl");
    steps_equal_fresh();
    pictures("");
    for (int i = 0; i < LANGUAGES; i++) {
        stage_language(languages[i]);
        stage_forget();
        stage_open(&app_synth);
        os_play(&(os_track_t){.source = "/a.mp3", .title = "A"}, 1, 0);
        stage_press('v', 0);
        CHECK(pictured("busy", languages[i]));
        os_stop();
        stage_close();
    }
    words();
    TEST_END();
}
