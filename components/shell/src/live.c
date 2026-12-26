/* What runs in the background: the cards apps leave and the list that plays. Home shows them
 * beside the clock with their controls, the strip shows them over an app. Their pictures are made
 * in memory the caller lends, and only while they are on the screen. */
#include "internal.h"

#include "gfx/palette.h"
#include "ui/picture.h"
#include "ui/strip.h"
#include "ui/volume.h"

#define SECOND_US  1000000LL
#define PRESSED_US (160 * 1000LL)  /* The grey disc under a key just pressed. */
#define VOLUME_US  (1400 * 1000LL) /* The volume shows this long after its last key. */
#define SWITCH_US  (UI_SWITCH_MS * 1000LL)
#define STRIP_US   (UI_STRIP_MS * 1000LL)

/* Places in the picture memory. Over an app the first holds the small picture, the second the
 * picture it is made from. */
enum { FIRST, SECOND, EDGE };
enum { THUMB_PIXELS = UI_THUMB * UI_THUMB, SIZE = 96 };

static const live_play_t *play(const shell_t *sh)
{
    return sh->config->play;
}

static bool used(const shell_card_t *c)
{
    return c->id[0];
}

static const char *owner(const shell_t *sh, int thing)
{
    return thing == THING_LIST ? play(sh)->owner : sh->cards[thing].id;
}

static bool owns(const shell_t *sh, int app, int thing)
{
    const char *id = app_of(sh, app).id;
    return id && !memcmp(id, owner(sh, thing), LIVE_ID);
}

/* The app of a thing, by the caller's number, or -1. */
static int app_owning(const shell_t *sh, int thing)
{
    for (int i = 0; owner(sh, thing)[0] && i < sh->apps; i++)
        if (owns(sh, i, thing))
            return i;
    return -1;
}

/* The app in front shows its own things itself. */
static bool front_owns(const shell_t *sh, int thing)
{
    return sh->over >= 0 && owns(sh, sh->over, thing);
}

/* A card that runs has no keys: its app decides what to do with it. */
static bool keyless(const shell_t *sh, int thing)
{
    return thing != THING_LIST && !sh->cards[thing].done;
}

static void tell(shell_t *sh, shell_told_t what)
{
    if (sh->told_count < SHELL_TOLD_MAX)
        sh->told[sh->told_count++] = (uint8_t)what;
}

bool shell_told(shell_t *sh, shell_told_t *out)
{
    if (!sh->told_count)
        return false;
    *out = (shell_told_t)sh->told[0];
    memmove(sh->told, sh->told + 1, --sh->told_count);
    return true;
}

/* --- The things, newest first --- */

static int place_of(const shell_t *sh, int thing)
{
    for (int i = 0; i < sh->thing_count; i++)
        if (sh->things[i] == thing)
            return i;
    return -1;
}

/* What is in the picture memory of a thing is out of date. */
static void unshow(shell_t *sh, int thing)
{
    for (int i = 0; i < 3; i++)
        if (sh->shown_thing[i] == thing)
            sh->shown_thing[i] = THING_NONE;
}

static void add(shell_t *sh, int thing)
{
    memmove(sh->things + 1, sh->things, sh->thing_count++);
    sh->things[0] = (uint8_t)thing;
    sh->front = 0;
    sh->from = THING_NONE;
    sh->controls = false;
    redraw(sh);
}

static void take_away(shell_t *sh, int thing)
{
    int i = place_of(sh, thing);
    if (i < 0)
        return;
    if (i == sh->front)
        sh->controls = false;
    memmove(sh->things + i, sh->things + i + 1, (size_t)(--sh->thing_count - i));
    if (sh->front > i || sh->front == sh->thing_count)
        sh->front = sh->front ? (uint8_t)(sh->front - 1) : 0;
    if (sh->strip == thing)
        sh->strip = THING_NONE;
    sh->from = THING_NONE;
    unshow(sh, thing);
    redraw(sh);
}

static void forget_card(shell_t *sh, int i)
{
    take_away(sh, i);
    memset(&sh->cards[i], 0, sizeof sh->cards[i]);
}

/* At most SHELL_CARD_TEXT bytes, cut before a character that does not fit whole. */
static void copy_text(char *to, const char *from)
{
    size_t n = from ? strlen(from) : 0;
    if (n > SHELL_CARD_TEXT) {
        n = SHELL_CARD_TEXT;
        while (n && (from[n] & 0xc0) == 0x80)
            n--;
    }
    if (n)
        memcpy(to, from, n);
    to[n] = 0;
}

void shell_card(shell_t *sh, const char id[LIVE_ID], const os_card_t *card, int64_t now)
{
    int i = 0;
    while (i < SHELL_CARDS && memcmp(sh->cards[i].id, id, LIVE_ID))
        i++;
    if (!card) {
        if (i < SHELL_CARDS)
            forget_card(sh, i);
        return;
    }
    bool added = i == SHELL_CARDS;
    if (added) {
        for (i = 0; i < SHELL_CARDS && used(&sh->cards[i]);)
            i++;
        for (int k = sh->thing_count - 1; i == SHELL_CARDS; k--) /* The oldest makes room. */
            if (sh->things[k] != THING_LIST)
                forget_card(sh, i = sh->things[k]);
    }
    shell_card_t *c = &sh->cards[i];
    memcpy(c->id, id, LIVE_ID);
    copy_text(c->title, card->title);
    copy_text(c->line, card->line);
    copy_text(c->alert, card->alert);
    c->picture = card->picture;
    c->colour = card->colour;
    c->start = card->start;
    c->end = card->end;
    c->done = false;
    unshow(sh, i);
    if (added)
        add(sh, i);
    else
        redraw(sh);
    live_expire(sh, now);
}

void shell_forget(shell_t *sh, const char id[LIVE_ID])
{
    /* A cover may lie in that flash, so the chosen one is asked for again. The others are asked
     * for on every frame. */
    sh->cover_of = GAMES_NONE;
    sh->cover = NULL;
    for (int i = 0; i < SHELL_CARDS; i++) {
        if (used(&sh->cards[i]) && sh->cards[i].picture && !memcmp(sh->cards[i].id, id, LIVE_ID)) {
            sh->cards[i].picture = NULL;
            unshow(sh, i);
            redraw(sh);
        }
    }
}

/* A card at its end. With an alert it stays to say so, and comes forward. */
static void ended(shell_t *sh, int i, int64_t now)
{
    shell_card_t *c = &sh->cards[i];
    if (!c->alert[0]) {
        forget_card(sh, i);
        return;
    }
    c->done = true;
    unshow(sh, i);
    redraw(sh);
    if (front_owns(sh, i))
        return;
    tell(sh, SHELL_ALERT);
    if (sh->over >= 0) {
        if (sh->strip == THING_NONE)
            sh->strip_at = now;
        sh->strip = (uint8_t)i;
    } else if ((sh->screen == SHELL_HOME || sh->screen == SHELL_LAUNCHER) && !sh->dialog_open) {
        go(sh, SHELL_HOME);
        sh->front = (uint8_t)place_of(sh, i);
        sh->from = THING_NONE;
        sh->controls = true;
    }
}

void live_expire(shell_t *sh, int64_t now)
{
    for (int i = 0; i < SHELL_CARDS; i++) {
        const shell_card_t *c = &sh->cards[i];
        if (used(c) && c->end && !c->done && c->end <= now)
            ended(sh, i, now);
    }
}

/* --- The list that plays --- */

static bool runs(const live_play_t *p)
{
    return p && p->count && p->state != OS_SILENT;
}

/* It plays, or is about to: the middle key pauses. */
static bool on(const live_play_t *p)
{
    return p->state == OS_PLAYING || p->state == OS_STARTING || p->state == OS_WAITING;
}

static bool connecting(const live_play_t *p)
{
    return p->state == OS_WAITING || (p->state == OS_STARTING && p->live);
}

static ui_frac_t progress(const live_play_t *p)
{
    if (p->live || !p->length)
        return -1;
    uint32_t s = p->seconds < p->length ? p->seconds : p->length;
    return (ui_frac_t)((int64_t)s * UI_ONE / p->length);
}

static const char *list_line(const shell_t *sh)
{
    const live_play_t *p = play(sh);
    if (connecting(p))
        return say(sh, TEXT_PLAY_CONNECTING);
    if (p->state == OS_PAUSED)
        return say(sh, TEXT_STOPPED_PLAYING);
    if (p->state == OS_BROKEN)
        return say(sh, p->why == OS_PLAY_NO_NETWORK  ? TEXT_PLAY_NO_NETWORK
                       : p->why == OS_PLAY_NO_MEMORY ? TEXT_PLAY_NO_MEMORY
                                                     : TEXT_PLAY_FAILED);
    return p->says[0] ? p->says : p->line;
}

static uint32_t hash(uint32_t h, const void *data, size_t n)
{
    for (const uint8_t *b = data; n--; b++)
        h = (h ^ *b) * 16777619u;
    return h;
}

/* Everything of the list that shows, with its bar in pixels of the widest one. */
static uint32_t seen(const shell_t *sh)
{
    const live_play_t *p = play(sh);
    const char *line = list_line(sh);
    int32_t facts[] = {p->state,
                       p->track,
                       p->count,
                       p->colour,
                       progress(p) * 108 >> 16,
                       (int32_t)(uintptr_t)p->picture};
    uint32_t h = hash(2166136261u, facts, sizeof facts);
    h = hash(h, p->title, strlen(p->title));
    return hash(h, line, strlen(line));
}

void shell_played(shell_t *sh)
{
    bool running = runs(play(sh));
    if (running != sh->playing) {
        sh->playing = running;
        if (running)
            add(sh, THING_LIST);
        else
            take_away(sh, THING_LIST);
    }
    uint32_t now_seen = running ? seen(sh) : 0;
    if (now_seen == sh->list_seen)
        return;
    sh->list_seen = now_seen;
    unshow(sh, THING_LIST);
    if (sh->over >= 0 ? sh->strip == THING_LIST : sh->screen == SHELL_HOME)
        redraw(sh);
}

/* --- Pictures --- */

static int32_t seconds_left(const shell_card_t *c, int64_t at)
{
    return c->done || at >= c->end ? 0 : (int32_t)((c->end - at + SECOND_US - 1) / SECOND_US);
}

static bool ring(const shell_card_t *c)
{
    return !c->picture && (c->done || c->end > c->start);
}

static uint32_t first_letter(const char *text)
{
    const char *p = text;
    return gfx_utf8(&p, text + strlen(text));
}

static shell_shown_t shown_of(const shell_t *sh, int thing, int64_t at)
{
    if (thing == THING_LIST) {
        const live_play_t *p = play(sh);
        return (shell_shown_t){p->picture, p->picture ? 0 : (int32_t)first_letter(p->title),
                               p->colour, false};
    }
    const shell_card_t *c = &sh->cards[thing];
    if (c->picture)
        return (shell_shown_t){c->picture, 0, 0, false};
    if (ring(c))
        return (shell_shown_t){NULL, seconds_left(c, at), UI_TIMER_COLOUR, true};
    return (shell_shown_t){NULL, (int32_t)first_letter(c->title), c->colour, false};
}

static bool same(const shell_shown_t *a, const shell_shown_t *b)
{
    return a->source == b->source && a->value == b->value && a->colour == b->colour &&
           a->ring == b->ring;
}

/* The letter in small, as the font of the time in words has it: ASCII, Latin-1, Latin
 * Extended-A and Cyrillic. */
static uint32_t lower(uint32_t c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7))
        return c + 32;
    if (c >= 0x400 && c <= 0x42f)
        return c + (c < 0x410 ? 80 : 32);
    if (c == 0x490)
        return 0x491;
    if (c == 0x130 || c == 0x178)
        return c == 0x130 ? 'i' : 0xff;
    bool odd = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e); /* Capitals are odd. */
    if (c >= 0x100 && c <= 0x17e && c != 0x138 && c != 0x149 && (c & 1) == odd)
        return c + 1;
    if (c >= 0x410 && c <= 0x42f)
        return c + 32;
    if (c == 0x401)
        return 0x451;
    return c;
}

/* The first letter of the title on the colour of the card, in white or black, whichever is
 * clearer. */
static void letter(gfx_surface_t *s, uint16_t colour, uint32_t c)
{
    char text[3] = {0};
    unsigned light = (colour >> 11) * 2 * 77 + (colour >> 5 & 63) * 150 + (colour & 31) * 2 * 29;
    gfx_style_t style = {&gfx_font_words_29, GFX_CENTER, 0, {light > 128 * 63 ? 0 : 0xffff, 255}};
    c = lower(c);
    if (c < 0x80) {
        text[0] = (char)c;
    } else if (c < 0x800) {
        text[0] = (char)(0xc0 | c >> 6);
        text[1] = (char)(0x80 | (c & 63));
    }
    gfx_clear(s, colour);
    gfx_text(s, SIZE / 2, 56, text, strlen(text), &style);
}

/* The first s->w columns of the picture of `thing`. */
static void render(const shell_t *sh, int thing, const shell_shown_t *v, gfx_surface_t *s)
{
    int w = s->w;
    uint16_t *out = s->pixels;
    if (v->source && thing == THING_LIST) {
        const os_picture_t *p = v->source;
        for (int y = 0; y < SIZE; y++, out += w) {
            const uint8_t *row = p->pixels + y * SIZE / 2;
            for (int x = 0; x < w; x += 2) {
                out[x] = p->colours[row[x / 2] & 15];
                out[x + 1] = p->colours[row[x / 2] >> 4];
            }
        }
    } else if (v->source) {
        for (int y = 0; y < SIZE; y++)
            memcpy(out + y * w, (const uint16_t *)v->source + y * SIZE, (size_t)w * 2);
    } else if (v->ring) {
        const shell_card_t *c = &sh->cards[thing];
        int total = (int)((c->end - c->start + SECOND_US - 1) / SECOND_US);
        ui_picture_timer(s, v->value, c->done ? 1 : total, false);
    } else {
        letter(s, v->colour, (uint32_t)v->value);
    }
}

/* Makes the picture of `thing` in a place of the memory, unless it is there already. Returns
 * whether it did. */
static bool make(shell_t *sh, int place, int thing, uint16_t *pixels, int w, int64_t at)
{
    shell_shown_t v = shown_of(sh, thing, at);
    if (sh->shown_thing[place] == thing && same(&sh->shown[place], &v))
        return false;
    gfx_surface_t s;
    gfx_surface_init(&s, pixels, w, SIZE, GFX_RGB565);
    render(sh, thing, &v, &s);
    sh->shown[place] = v;
    sh->shown_thing[place] = (uint8_t)thing;
    return true;
}

static uint16_t *memory(const shell_t *sh, size_t need)
{
    return sh->lent_size >= need ? sh->lent : NULL;
}

/* A whole picture on home, in the place that does not hold `keep`, with its background. */
static gfx_image_t whole(shell_t *sh, int thing, int keep, const gfx_backdrop_t **backdrop,
                         int64_t at)
{
    uint16_t *lent = memory(sh, 2 * SHELL_PICTURE + SHELL_EDGE);
    *backdrop = NULL;
    if (!lent)
        return (gfx_image_t){0};
    int place = sh->shown_thing[FIRST] == thing    ? FIRST
                : sh->shown_thing[SECOND] == thing ? SECOND
                : sh->shown_thing[FIRST] == keep   ? SECOND
                                                   : FIRST;
    gfx_image_t image = {lent + place * SHELL_PICTURE, SIZE, SIZE, SIZE};
    if (make(sh, place, thing, lent + place * SHELL_PICTURE, SIZE, at)) {
        if (sh->shown[place].source)
            gfx_palette(&image, &sh->backdrops[place]);
        else
            gfx_palette_colour(sh->shown[place].colour, &sh->backdrops[place]);
    }
    *backdrop = &sh->backdrops[place];
    return image;
}

/* The next card shows only its left edge, so that is all that is made of it. */
static gfx_image_t edge(shell_t *sh, int thing, int64_t at)
{
    uint16_t *lent = memory(sh, 2 * SHELL_PICTURE + SHELL_EDGE);
    if (!lent)
        return (gfx_image_t){0};
    make(sh, EDGE, thing, lent + 2 * SHELL_PICTURE, SHELL_EDGE / SIZE, at);
    return (gfx_image_t){lent + 2 * SHELL_PICTURE, SIZE, SIZE, SHELL_EDGE / SIZE};
}

size_t shell_wants(const shell_t *sh)
{
    if (sh->over >= 0)
        return sh->strip != THING_NONE ? THUMB_PIXELS + SHELL_PICTURE : 0;
    if (sh->screen == SHELL_LAUNCHER && sh->group)
        return SHELL_COVER_BYTES / 2;
    return sh->screen == SHELL_HOME && sh->thing_count ? 2 * SHELL_PICTURE + SHELL_EDGE : 0;
}

void shell_lend(shell_t *sh, uint16_t *pixels, size_t size)
{
    sh->lent = pixels;
    sh->lent_size = pixels ? size : 0;
    memset(sh->shown_thing, THING_NONE, sizeof sh->shown_thing);
    sh->cover_of = GAMES_NONE;
    redraw(sh);
}

/* --- What shows --- */

static ui_card_t card_of(const shell_t *sh, int thing, gfx_image_t picture,
                         const gfx_backdrop_t *backdrop)
{
    if (thing == THING_LIST) {
        const live_play_t *p = play(sh);
        const gfx_icon_t *mark = connecting(p)                                    ? &gfx_icon_wifi
                                 : p->state == OS_PAUSED || p->state == OS_BROKEN ? &gfx_icon_play
                                                                                  : NULL;
        return (ui_card_t){picture,     backdrop,     p->title, list_line(sh),
                           progress(p), mark != NULL, mark};
    }
    const shell_card_t *c = &sh->cards[thing];
    return (ui_card_t){
        picture, backdrop, c->done ? c->alert : c->title, c->done ? c->title : c->line, -1,
        false,   NULL};
}

static ui_controls_t controls_of(const shell_t *sh, int thing, char caption[24], int64_t at)
{
    if (thing != THING_LIST)
        return (ui_controls_t){
            .kind = UI_CONTROL_BUTTON, .button = say(sh, TEXT_DISMISS), .progress = -1};
    const live_play_t *p = play(sh);
    ui_controls_t c = {.kind = UI_CONTROL_KEYS,
                       .sides = {{&gfx_icon_previous, NULL}, {&gfx_icon_next, NULL}},
                       .playing = on(p),
                       .pressed = at < sh->pressed_until ? sh->pressed : 0,
                       .progress = progress(p)};
    if (c.progress < 0 && p->count > 1)
        c.caption = text_track_of(sh->settings.language, caption, 24, p->track + 1, p->count);
    return c;
}

void draw_live(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, const char *time, int64_t at)
{
    int n = sh->thing_count, card = sh->things[sh->front];
    int next = n > 1 ? sh->things[(sh->front + 1) % n] : THING_NONE;
    ui_frac_t switched = UI_ONE;
    if (sh->from != THING_NONE) {
        int64_t t = at < sh->switched_at ? 0 : at - sh->switched_at;
        switched = t >= SWITCH_US ? UI_ONE : (ui_frac_t)(t * UI_ONE / SWITCH_US);
        if (switched == UI_ONE)
            sh->from = THING_NONE;
    }
    int from = sh->from;
    const gfx_backdrop_t *backdrop;
    ui_card_t cards[3];
    gfx_image_t picture = whole(sh, card, from, &backdrop, at);
    cards[0] = card_of(sh, card, picture, backdrop);
    if (from != THING_NONE) {
        picture = whole(sh, from, card, &backdrop, at);
        cards[1] = card_of(sh, from, picture, backdrop);
    }
    if (next != THING_NONE)
        cards[2] = card_of(sh, next, edge(sh, next, at), NULL);
    char date[32], caption[24];
    ui_controls_t controls;
    if (sh->controls)
        controls = controls_of(sh, card, caption, at);
    ui_home_t h = {.status = status(sh, short_date(sh, date, at)),
                   .time = time,
                   .card = &cards[0],
                   .next = next != THING_NONE ? &cards[2] : NULL,
                   .live = UI_ONE,
                   .controls = sh->controls ? &controls : NULL,
                   .from = from != THING_NONE ? &cards[1] : NULL,
                   .switched = switched,
                   .back = sh->backwards};
    ui_home(s, &h);
    ui_home_scene(&h, &sh->layers, scene);
    int kept = 0; /* Without memory there are no pictures. */
    for (int i = 0; i < scene->picture_count; i++)
        if (sh->layers.pictures[i].image.pixels)
            sh->layers.pictures[kept++] = sh->layers.pictures[i];
    scene->picture_count = (uint8_t)kept;
}

void draw_over(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    scene->white = NULL;
    if (sh->strip == THING_NONE)
        return;
    int thing = sh->strip;
    uint16_t *lent = memory(sh, THUMB_PIXELS + SHELL_PICTURE);
    gfx_image_t thumb = {0};
    if (lent) {
        if (make(sh, SECOND, thing, lent + THUMB_PIXELS, SIZE, at))
            ui_thumb(&(gfx_image_t){lent + THUMB_PIXELS, SIZE, SIZE, SIZE}, lent);
        thumb = (gfx_image_t){lent, UI_THUMB, UI_THUMB, UI_THUMB};
    }
    int64_t t = at < sh->strip_at ? 0 : at - sh->strip_at;
    char caption[24];
    ui_controls_t controls = controls_of(sh, thing, caption, at);
    ui_card_t card = card_of(sh, thing, thumb, NULL);
    ui_strip_t strip = {thumb,
                        card.mark != NULL,
                        card.title,
                        card.line,
                        keyless(sh, thing) ? NULL : &controls,
                        t >= STRIP_US ? UI_ONE : (ui_frac_t)(t * UI_ONE / STRIP_US)};
    ui_strip(s, &strip);
    ui_strip_scene(&strip, &sh->sheet, &sh->above, scene);
    if (!lent)
        scene->above = NULL;
    scene->white = s->pixels;
}

int64_t live_due(const shell_t *sh, int64_t at)
{
    if (sh->from != THING_NONE || (sh->strip != THING_NONE && at < sh->strip_at + STRIP_US))
        return INT64_MIN;
    int64_t due = INT64_MAX;
    if (at < sh->pressed_until)
        due = sh->pressed_until;
    if (at < sh->volume_until && sh->volume_until < due)
        due = sh->volume_until;
    for (int i = 0; i < SHELL_CARDS; i++) {
        const shell_card_t *c = &sh->cards[i];
        if (used(c) && c->end && !c->done && c->end < due)
            due = c->end;
    }
    /* A ring on the screen counts the seconds. */
    int shown = sh->over >= 0                                 ? sh->strip
                : sh->screen == SHELL_HOME && sh->thing_count ? sh->things[sh->front]
                                                              : THING_NONE;
    if (shown < SHELL_CARDS && ring(&sh->cards[shown]) && !sh->cards[shown].done) {
        int64_t tick = sh->cards[shown].end - (seconds_left(&sh->cards[shown], at) - 1) * SECOND_US;
        if (tick < due)
            due = tick;
    }
    return due;
}

/* --- Keys --- */

static void show_volume(shell_t *sh, int level, int64_t now)
{
    if (level != sh->settings.volume) {
        if (!level)
            sh->previous_volume = sh->settings.volume;
        sh->settings.volume = (uint8_t)level;
        sh->changed = true;
    }
    sh->volume_until = now + VOLUME_US;
    redraw(sh);
}

void mute_volume(shell_t *sh, int64_t now)
{
    int restore = sh->previous_volume ? sh->previous_volume : 5;
    show_volume(sh, sh->settings.volume ? 0 : restore, now);
}

static int volume_step(uint16_t code)
{
    return code == '-' || code == '_' ? -1 : code == '=' || code == '+' ? 1 : 0;
}

bool shell_volume_shortcut(const shell_t *sh, os_key_t key)
{
    if (key.kind != OS_PRESS)
        return sh->volume_code && sh->volume_code == key.code;
    return (key.held & OS_FN) && (volume_step(key.code) || key.code == 'm' || key.code == 'M');
}

bool volume_key(shell_t *sh, os_key_t key, int64_t now)
{
    int by = volume_step(key.code);
    if (key.kind == OS_PRESS) {
        bool plain = sh->over >= 0 ? sh->strip != THING_NONE
                                   : sh->screen == SHELL_HOME && !sh->dialog_open;
        bool taken = (by && plain) || shell_volume_shortcut(sh, key);
        sh->volume_code = taken ? key.code : 0;
    }
    if (!sh->volume_code || sh->volume_code != key.code)
        return false;
    if (by)
        show_volume(sh, clamp(sh->settings.volume + by, 0, 10), now);
    else if (key.kind == OS_PRESS)
        mute_volume(sh, now);
    return true;
}

/* The white button, or the middle key. */
static void act(shell_t *sh, int thing)
{
    if (thing == THING_LIST)
        tell(sh, on(play(sh)) ? SHELL_PAUSE : SHELL_RESUME);
    else if (!keyless(sh, thing))
        forget_card(sh, thing);
}

/* The controls of a thing, beside it on home or in the strip. */
static void control_key(shell_t *sh, int thing, os_key_t key, int64_t now)
{
    switch (key.code) {
    case OS_KEY_LEFT:
    case OS_KEY_RIGHT:
        if (thing != THING_LIST)
            return;
        sh->pressed = key.code == OS_KEY_LEFT ? -1 : 1;
        sh->pressed_until = now + PRESSED_US;
        tell(sh, sh->pressed < 0 ? SHELL_PREVIOUS : SHELL_NEXT);
        break;
    case OS_KEY_ENTER:
    case ' ':
        act(sh, thing);
        break;
    case OS_KEY_DOWN: {
        int app = app_owning(sh, thing);
        if (app < 0)
            return;
        sh->open = app;
        sh->controls = false;
        sh->strip = THING_NONE;
        break;
    }
    case OS_KEY_UP:
    case OS_KEY_ESC:
        sh->controls = false;
        sh->strip = THING_NONE;
        break;
    default:
        return;
    }
    redraw(sh);
}

static void switch_cards(shell_t *sh, int by, int64_t now)
{
    int n = sh->thing_count;
    sh->from = sh->things[sh->front];
    sh->front = (uint8_t)((sh->front + by + n) % n);
    sh->backwards = by < 0;
    sh->switched_at = now;
    redraw(sh);
}

bool live_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (!sh->thing_count || key.kind != OS_PRESS)
        return false;
    int thing = sh->things[sh->front];
    if (sh->controls) {
        control_key(sh, thing, key, now);
        return true;
    }
    switch (key.code) {
    case OS_KEY_LEFT:
    case OS_KEY_RIGHT:
        if (sh->thing_count < 2)
            return false;
        switch_cards(sh, key.code == OS_KEY_LEFT ? -1 : 1, now);
        return true;
    case OS_KEY_DOWN:
        if (keyless(sh, thing)) {
            sh->open = app_owning(sh, thing);
            return true;
        }
        sh->controls = true;
        sh->pressed = 0;
        redraw(sh);
        return true;
    case ' ':
        if (thing != THING_LIST && !sh->cards[thing].done)
            return false;
        act(sh, thing);
        redraw(sh);
        return true;
    }
    return false;
}

bool over_key(shell_t *sh, os_key_t key, int64_t now)
{
    bool strip = sh->strip != THING_NONE;
    if (strip && key.kind == OS_PRESS)
        control_key(sh, sh->strip, key, now);
    return strip;
}

void shell_button(shell_t *sh, int64_t now)
{
    if (sh->over < 0)
        return;
    int i = sh->strip == THING_NONE ? 0 : place_of(sh, sh->strip) + 1;
    while (i < sh->thing_count && front_owns(sh, sh->things[i]))
        i++;
    if (sh->strip == THING_NONE)
        sh->strip_at = now;
    sh->strip = i < sh->thing_count ? sh->things[i] : THING_NONE;
    redraw(sh);
}

void shell_over(shell_t *sh, int app)
{
    sh->over = (int16_t)app;
    sh->cover_of = GAMES_NONE; /* A game that closes was played longer. */
    sh->strip = THING_NONE;
    sh->controls = false;
    memset(sh->shown_thing, THING_NONE, sizeof sh->shown_thing);
    shell_redraw(sh);
}
