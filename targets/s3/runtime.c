#include "desktop.h"
#include "panel.h"
#include "keys.h"
#include "g0.h"
#include "app.h"
#include "tools.h"
#include "clock.h"
#include "flash_speed.h"
#include "usb.h"
#include "scheduler.h"
#include "store.h"
#include "preferences.h"
#include "battery.h"
#include "speaker.h"
#ifndef S3_RECOVERY
#include "display.h"
#include "show.h"
#include "send.h"
#endif
#include <string.h>
#ifdef S3_CARD
#include "voice.h"
#include "pcm.h"
#include "transfer.h"
#include "playback.h"
#include "vault.h"
#include "usb/hid.h"
#include "net/portal.h"
#include "drive.h"
#endif
#include "system/awake.h"
#include "system/steps.h"
#ifdef S3_BOOT_APPS
#include "boot/catalog/xip.h"
#include "card/apps.h"
#include "openwith.h"
#include "civil.h"
#include "ir.h"
#include "home.h"
#include "layout.h"
#include "guest/window.h"
#include "notify.h"
#include "shot.h"
#ifdef S3_CARD
#include "lock.h"
#include "mirror.h"
#include "torch.h"
#endif
#endif
#ifdef S3_GUARD
#include "guard.h"
#include "rtc.h"
#include "played.h"
#endif
#ifdef S3_SERVICES
#include "svc/board.h"
#include "svc/net.h"
#include "svc/system.h"
#endif
#ifdef S3_BLE
#include "ble/system.h"
#endif
#ifdef S3_WIFI
#include "wifi/system.h"
#endif
#ifdef S3_COLD_BOOT
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "bus.h"
#include "bmi270.h"
#include "axes.h"
unsigned s3_ticks_us;
#endif
#ifdef S3_RECOVERY
#if defined(S3_FLASH_STORE) || defined(S3_BOOT_APPS)
#error "The recovery desktop must be independent of settings and app flash"
#endif
extern bool s3_recovery_check(void);
#endif

#define REG(a) (*(volatile unsigned *)(a))
#define PER_MS (s3_ticks_us * 1000u)
extern volatile unsigned stack_guard[];

static inline unsigned cycles(void)
{
    unsigned v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

#ifdef S3_COLD_BOOT
#define send emit
#else
#define send usb_send
#endif

enum { REPORT = 29 };
static void put_report(char line[REPORT], char tag, unsigned a, unsigned b, unsigned c)
{
    unsigned values[] = {a, b, c};
    line[0] = tag;
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned j = 0; j < 8; ++j)
            line[1 + i*9 + j] = "0123456789abcdef"[(values[i] >> (28 - j*4)) & 15];
        line[9 + i*9] = i == 2 ? '\n' : ' ';
    }
    line[REPORT - 1] = 0;
}

static void report(char tag, unsigned a, unsigned b, unsigned c)
{
    char line[REPORT];
    put_report(line, tag, a, b, c);
    send(line);
}

#ifdef S3_GUARD
void s3_stack_report(unsigned when)
{
    report('K', s3_stack_used(), when, 0);
}
#endif

static bool guarded(void)
{
    for (unsigned i = 0; i < 16; ++i)
        if (stack_guard[i] != 0xace0face)
            return false;
    return true;
}

#ifndef S3_RECOVERY
/* Which way the pictures go to the panel: a line after the first picture and
 * again when it changes, then with what the DMA's failure left. */
static struct {
    bool told, cpu;
} way;

static void tell_way(void)
{
    uint32_t raw[2];
    s3_display_fault(&raw[0], &raw[1]);
    char line[] = "@display-dma 00000000 00000000\n";
    bool cpu = s3_display_by_cpu();
    if (cpu)
        memcpy(line + 9, "cpu", 3);
    if (!way.told && !(raw[0] | raw[1])) {
        line[12] = '\n';
        line[13] = 0;
    } else {
        for (unsigned i = 0; i < 2; ++i)
            for (unsigned j = 0; j < 8; ++j)
                line[13 + i*9 + j] = "0123456789abcdef"[(raw[i] >> (28 - j*4)) & 15];
    }
    way.told = true;
    way.cpu = cpu;
    send(line);
}
#endif

/* What changes state for one picture. The rescue then draws its whole frame. */
static void prepare(desktop_t *d, int offset)
{
    render(d, offset);
#ifdef S3_RECOVERY
    s3_whole(d);
#endif
}

/* Shows the prepared picture. False if the panel does not take it, or if the
 * stack has run over its guard. */
static bool show(const desktop_t *d)
{
#ifdef S3_RECOVERY
    (void)d;
    return guarded() && s3_panel_draw(pixels);
#else
    bool ok = s3_send(d) || s3_show(d);
#if S3_SEND
    uint32_t news[3];
    if (s3_send_news(news))
        report('D', news[0], news[1], news[2]);
#endif
    if (way.told && way.cpu != s3_display_by_cpu())
        tell_way();
#if defined S3_BOOT_APPS && defined S3_CARD
    s3_mirror_shown(d);
#endif
    return ok && guarded();
#endif
}

enum { TIMERS, INPUT, SENSOR, SAVE,
#ifdef S3_CARD
    USB_TASK,
#endif
    REDRAW, LIGHT,
#ifdef S3_BOOT_APPS
    SHOT,
#endif
#ifdef S3_FLASH_STORE
    BATTERY, SOUND,
#endif
#ifdef S3_CARD
    CARD, TRANSFER, HEALTH, DERIVE,
#endif
#ifdef S3_SERVICES
    SERVICES,
#endif
#ifdef S3_WIFI
    WIFI_TASK,
#endif
#ifdef S3_BLE
    BLE_TASK,
#endif
    TASKS
};
typedef struct {
    desktop_t *desktop;
    s3_task_t tasks[TASKS];
    s3_clock_t clock;
    awake_t awake;
    keymap_t keys;
#ifdef S3_FLASH_STORE
    s3_battery_t battery;
#endif
#ifdef S3_COLD_BOOT
    bmi270_t sensor;
    bool ready;
#endif
#ifdef S3_CARD
    card_reader_t reader;
#endif
    uint32_t previous, button_since, dirty_since;
    bool raw, pressed, failed, torch;
    int offset;
#if defined S3_BOOT_APPS && defined S3_CARD
    uint16_t held[S3_PORTAL_HELD]; /* Keys that are down in the live screen. */
#endif
#ifdef S3_GUARD
    s3_played_t played;
#endif
} session_t;

static void redraw(session_t *s, uint32_t now)
{
#if defined S3_BOOT_APPS && defined S3_CARD
    s3_mirror_moved();
#endif
    s3_arm(&s->tasks[REDRAW], now, 0, 0);
}

#ifdef S3_COLD_BOOT
enum { SENSOR_AGAIN = 1000 }; /* Milliseconds until a sensor that failed is tried again. */
static const bmi270_bus_t bus = {.read = s3_bus_read, .write = s3_bus_write};

#ifdef S3_BOOT_APPS
static session_t *session;
static steps_t walker;
static bool watching, counting, installed;
static uint32_t generation;
static int64_t checkpoint;

static void keep_steps(int64_t now)
{
    if (walker.dirty) {
        walker.unsaved = !s3_app_save("pedometer", "walk", &walker.record, sizeof walker.record) ||
                         s3_storage() == S3_FAILED;
        walker.dirty = walker.unsaved;
    }
    checkpoint = now + 60000000;
}

bool os_steps(int action, os_steps_t *out)
{
    if (!session || !out || strcmp(s3_app_id(), "pedometer") || !steps_change(&walker, action))
        return false;
    watching = installed = true;
    int64_t now = session->desktop->now;
    steps_day(&walker, now);
    if (action != OS_STEPS_READ)
        keep_steps(now);
    *out = steps_status(&walker);
    return true;
}

static void restore_steps(void)
{
    walker = (steps_t){0};
    steps_record_t r;
    if (s3_app_load("pedometer", "walk", &r, sizeof r) == sizeof r &&
        r.count <= 999999 && r.background <= 1 && r.paused <= 1)
        walker.record = r;
    generation = s3_apps_generation() - 1;
    installed = watching = counting = false;
    checkpoint = session->desktop->now + 60000000;
}

/* The accelerometer can serve both the current view and the counter.
 * The view's motion state is private to the UI (including System settings). */
static void track_steps(session_t *s, uint32_t now)
{
    if (!watching && !walker.record.background && !counting)
        return;
    bool closed = watching && strcmp(s3_app_id(), "pedometer");
    if (closed)
        watching = false;
    if (walker.record.background && generation != s3_apps_generation() && !*s3_app_id() &&
        s3_app_library_memory()) {
        generation = s3_apps_generation();
        installed = s3_apps_find("pedometer") >= 0;
    }
    if (closed || s->desktop->now >= checkpoint)
        keep_steps(s->desktop->now);
    bool active = installed && steps_running(&walker, watching);
    if (active == counting)
        return;
    counting = active;
    if (counting) {
        if (!s->tasks[SENSOR].armed && s->desktop->motion <= MOTION_IDLE)
            s3_arm(&s->tasks[SENSOR], now, 0, 0);
    } else {
        steps_sample(&walker, NULL, s->desktop->now);
        if (s->desktop->motion <= MOTION_IDLE) {
            s3_cancel(&s->tasks[SENSOR]);
            bmi270_stop(&s->sensor, &bus);
            s->ready = false;
        }
    }
}
#else
enum { counting = 0 };
#endif

static void motion(void *context, uint32_t now)
{
    session_t *s = context;
    desktop_t *d = s->desktop;
    int16_t chip[3];
    bool view = d->motion >= MOTION_LOADING;
    int result = !s->ready ? bmi270_step(&s->sensor, &bus, chip) :
                 bmi270_read(&bus, chip) ? BMI270_READY : BMI270_ERROR;
    if (result == BMI270_ERROR) {
#ifdef S3_CARD
        s3_turn_reset(); /* The sensor's reset also turns off the gyro. */
#endif
        bmi270_stop(&s->sensor, &bus);
        s->ready = false;
#ifdef S3_BOOT_APPS
        if (counting)
            steps_sample(&walker, NULL, d->now);
#endif
        /* A transient bus failure must not end a walk, nor leave the app
         * that is looking without the sensor until it closes. */
        if (view || counting)
            s3_arm(&s->tasks[SENSOR], now, view ? SENSOR_AGAIN : 5000, 0);
        if (view && d->motion == MOTION_FAILED)
            return; /* Said once, and drawn. */
        send("@motion-offline\n");
        if (view) {
            d->motion = MOTION_FAILED;
            redraw(s, now);
        }
        return;
    }
    if (result == BMI270_READY) {
        bool first = d->motion == MOTION_LOADING || d->motion == MOTION_FAILED;
        s->ready = true;
        if (view)
            d->motion = MOTION_READING;
        d->tilt = tilt_from_chip(chip);
#ifdef S3_BOOT_APPS
        if (counting)
            steps_sample(&walker, &d->tilt, d->now);
#endif
#ifdef S3_CARD
        s3_hid_motion(now, &bus); /* Nothing until an app asks for turns. */
#endif
        bool page = view && d->view < APPS; /* The numbers of System or Settings, not an app. */
        if (first || page)
            redraw(s, now);
        result = page && !counting ? 100 : 25;
#ifdef S3_CARD
        /* Read close to the gyro's 100 Hz rate while tracking the sky. */
        if (s3_turn_fast())
            result = 9;
#endif
    }
    /* Minimum waits start after the last I2C byte. A zero-delay upload
     * chunk yields to other tasks before continuing. */
    unsigned delay = result ? (cycles() - s->clock.boundary) / PER_MS + 1 + result : 0;
    s3_arm(&s->tasks[SENSOR], now, delay, 0);
}
#endif

#ifdef S3_COLD_BOOT
/* The view has asked for the sensor since `before`, or is done with it. */
static void motion_follow(session_t *s, enum motion_view before, uint32_t now)
{
    enum motion_view wants = s->desktop->motion;
    if (before == wants)
        return;
    if (wants == MOTION_LOADING) {
        s3_arm(&s->tasks[SENSOR], now, 0, 0);
    } else if (wants <= MOTION_IDLE && !counting) {
        s->ready = false;
        s3_cancel(&s->tasks[SENSOR]);
        bmi270_stop(&s->sensor, &bus);
    }
}
#endif

#if defined(S3_COLD_BOOT) && defined(S3_BOOT_APPS)
/* The whole start of the sensor at once, about a quarter of a second. */
static const os_tilt_t *tilt_now(void)
{
    session_t *s = session;
    desktop_t *d = s->desktop;
    int16_t chip[3];
    int wait = 5; /* The longest the step before may still need. */
    /* The waits below would leave the sound without samples. The sensor
     * starts beside it instead, and the next key gets a reading. */
    if (s3_speaker_pending())
        return NULL;
    if (s->ready)
        d->motion = MOTION_READING;
    while (d->motion <= MOTION_LOADING) {
        for (unsigned from = cycles(); cycles() - from < wait * PER_MS;) {}
        wait = bmi270_step(&s->sensor, &bus, chip);
        if (wait == BMI270_ERROR) {
            bmi270_stop(&s->sensor, &bus);
            d->motion = MOTION_FAILED;
            s3_arm(&s->tasks[SENSOR], s->clock.ms, SENSOR_AGAIN, 0);
            send("@motion-offline\n");
        } else if (wait == BMI270_READY) {
            s->ready = true;
            d->motion = MOTION_READING;
            d->tilt = tilt_from_chip(chip);
            s3_arm(&s->tasks[SENSOR], s->clock.ms, 25, 0);
        }
    }
    return d->motion == MOTION_READING ? &d->tilt : NULL;
}
#endif

#ifdef S3_FLASH_STORE
static void sound(void *context, uint32_t now)
{
    session_t *s = context;
    /* A flash commit or a frame may have occupied most of the ring
     * since the scheduler sampled the clock at the start of this pass. */
    now += (cycles() - s->clock.boundary) / PER_MS;
#ifdef S3_CARD
    enum voice_state state = s3_voice()->state;
    unsigned seconds = s3_voice()->seconds;
    unsigned volume = s3_preferences()->volume;
    if (!volume && !s3_play_scanning() && s3_play_pending())
        s3_play_pause(true);
    int wait = s3_play_step();
    bool package_audio = s3_pcm_active();
    int delay = s3_voice_step(now, volume);
    if (package_audio && !s3_pcm_active()) {
        /* A device failure has no representation in os_record's count.
         * Let Recorder finalize the prefix before showing the error. */
        s3_leave(s->desktop);
        s->desktop->audio_error = volume || delay == S3_SPEAKER_ERROR ? AUDIO_FAILED
                                                                    : AUDIO_MUTED;
        redraw(s, now);
    }
    if (delay == S3_SPEAKER_ERROR)
        s3_play_pause(true);
    else if (wait >= 0 && (delay < 0 || wait < delay))
        delay = wait;
    if (state != s3_voice()->state || seconds != s3_voice()->seconds)
        redraw(s, now);
#else
    int delay = s3_speaker_step(now, s3_preferences()->volume);
#endif
    if (delay == S3_SPEAKER_ERROR)
        send("@speaker-offline\n");
    if (delay >= 0)
        s3_arm(&s->tasks[SOUND], now, delay, 0);
}

static void battery(void *context, uint32_t now)
{
    session_t *s = context;
    desktop_t *d = s->desktop;
    int result = s3_battery_step(&s->battery, d->battery);
    if (result != S3_ADC_PENDING && result != d->battery) {
        d->battery = result;
        if (d->view == HOME)
            redraw(s, now);
#ifdef S3_BOOT_APPS
        s3_notify_battery(result);
#endif
#ifdef S3_BLE
        s3_ble_battery(result);
#endif
    }
    unsigned delay = result == S3_ADC_PENDING ? s3_battery_delay(&s->battery) : 10000;
    s3_arm(&s->tasks[BATTERY], now, (cycles() - s->clock.boundary) / PER_MS + delay, 0);
}
#endif

/* What keeps the screen lit. Apart from light() and noinline: it runs too
 * rarely for a place in internal RAM. */
static __attribute__((noinline)) awake_facts_t awake_facts(int64_t now)
{
    (void)now; /* Without a card and apps nothing holds it. */
    awake_facts_t facts = {.off = s3_off_time()};
#ifdef S3_CARD
    /* What an app plays holds nothing once the lock hides the app. */
    if (s3_voice_capture() || s3_pcm_input() || (s3_pcm_active() && !s3_locked()) || s3_transfer()->state != LINK_CLOSED ||
        s3_hid_pending() || s3_portal_pending() || s3_drive_pending())
        facts.held = now + 1000000;
#endif
#ifdef S3_GUARD
    if (s3_home_storage_busy())
        facts.held = now + 1000000;
#endif
#ifdef S3_BLE
    if (s3_ble_awake())
        facts.held = now + 1000000;
#endif
#ifdef S3_BOOT_APPS
    facts.game = s3_app_game();
    if (s3_shot_busy())
        facts.held = now + 1000000;
#ifdef S3_CARD
    facts.game &= !s3_locked();
#endif
#endif
    return facts;
}

static void light(void *context, uint32_t now)
{
    session_t *s = context;
    awake_facts_t facts = awake_facts(s->desktop->now);
    uint8_t level = s3_brightness();
#if defined S3_BOOT_APPS && defined S3_CARD
    level = s3_torch_light(s3_app_torch(), s->desktop->view == APPS, s3_locked(), s3_lock_set(),
                           level, s->desktop->now, &facts);
#endif
    int64_t next;
    awake_state_t state = awake_at(&s->awake, s->desktop->now, &facts, &next);
#ifdef S3_WIFI
    s3_wifi_dark(state == AWAKE_DARK); /* Also under a clock that stays on. */
#endif
#ifdef S3_BLE
    s3_ble_dark(state == AWAKE_DARK);
#endif
#ifdef S3_BOOT_APPS
    if (state == AWAKE_DARK && s3_home_idle(s->desktop)) {
        next = s3_home_clock(s->desktop->now);
        if (s->desktop->now < s->desktop->banner.until && s->desktop->banner.until < next)
            next = s->desktop->banner.until;
        if (!show(s->desktop))
            s->failed = true;
        state = AWAKE_DIMMED;
    }
#endif
#ifndef S3_RECOVERY
    if (state == AWAKE_DARK)
        s3_send_pause();
#endif
#if defined S3_BOOT_APPS && defined S3_CARD
    if (state == AWAKE_DARK)
        s3_mirror_dark();
#endif
    /* A completely dark torch must stay dark even when dimming has a floor. */
    s3_panel_light(level ? awake_level(state, level) : 0);
    if (next != INT64_MAX)
        s3_arm(&s->tasks[LIGHT], now, s3_draw_delay(s->desktop->now, next), 0);
}

#if defined S3_BOOT_APPS && defined S3_CARD
/* Whether the screen has been dark for long enough. Before every key too, as
 * a key ends the dark. */
static void lock_tick(session_t *s, uint32_t now)
{
    desktop_t *d = s->desktop;
    int64_t dark = s->awake.state == AWAKE_DARK ? d->now - s->awake.dark_from : -1;
    if (s3_lock_tick(d->now, dark, s3_lock_waits(d)))
        redraw(s, now);
    if (s3_locked())
        s3_lock_moved(d);
}
#endif

#ifdef S3_BOOT_APPS
static __attribute__((noinline)) void notify(session_t *s, uint32_t now, unsigned alarms)
{
    desktop_t *d = s->desktop;
    unsigned did = s3_notify_step(d, alarms);
    if (alarms)
        os_tone(880, 400);
    if (did & S3_NOTIFY_WAKE)
        awake_touch(&s->awake, d->now);
    if (did) {
        s3_arm(&s->tasks[LIGHT], now, 0, 0);
        redraw(s, now);
    }
}
#endif

static void timers(void *context, uint32_t now)
{
    session_t *s = context;
    desktop_t *d = s->desktop;
    uint32_t ms = now - s->previous;
#ifndef S3_COLD_BOOT
    if ((now >> 9) != (s->previous >> 9))
        s3_ram_progress();
    if (now / 1000 != s->previous / 1000)
        send("@tick\n");
#endif
#ifndef S3_RECOVERY
    if (s3_send_lost())
        redraw(s, now);
#endif
#ifdef S3_BOOT_APPS
    s3_ir_poll();
#ifdef S3_CARD
    lock_tick(s, now);
#endif
    unsigned alarms = s3_notice_tick(d->now);
#ifdef S3_CARD
    if (alarms)
        s3_lock_rings();
#endif
    /* A picture that is being taken stays as it was, but an alarm comes in time. */
    if (alarms || (!s3_shot_busy() && now / S3_NOTIFY_MS != (now - ms) / S3_NOTIFY_MS))
        notify(s, now, alarms);
    if (s3_shot_busy())
        return; /* What counts on the screen stands still, and then makes up for it. */
#endif
    s->previous = now;
    unsigned before = d->elapsed / 100;
    if (d->running)
        d->elapsed = (d->elapsed + ms) % 6000000;
    if (s3_tool_tick(d->view, ms) || (d->view == STOPWATCH && d->elapsed / 100 != before))
        redraw(s, now);
}

#ifdef S3_FLASH_STORE
static void schedule_save(session_t *s, uint32_t now)
{
    s3_task_t *task = &s->tasks[SAVE];
    if (!task->armed)
        s->dirty_since = now;
    /* Coalesce edits, bound continuous typing and commit on exit. */
    uint32_t age = now - s->dirty_since;
    bool home = s->desktop->view == HOME;
#ifdef S3_BOOT_APPS
    if (home && s->desktop->shell && s3_home_editing())
        home = false;
#endif
    unsigned delay = home || age >= 5000 ? 0 : age > 4250 ? 5000 - age : 750;
    s3_arm(task, now, delay, 0);
}

static void save(void *context, uint32_t now)
{
    session_t *s = context;
    if (!s3_store_flush())
        send("@store-failed\n");
    if (s->desktop->view == HOME || s->desktop->view == PAD || s->desktop->settings)
        redraw(s, now);
}
#endif

#ifdef S3_CARD
static s3_update_t update;
static ota_stream_t native_update;
static ota_header_t approved;

/* A new signed version must stay responsive for twenty seconds after
 * the first frame. A stalled callback cannot service the hardware watchdog. */
static void health(void *context, uint32_t now)
{
    session_t *s = context;
    if (now < 20000) {
        s3_watchdog_progress();
        return;
    }
    s3_cancel(&s->tasks[HEALTH]);
    if (!guarded() || s3_storage() == S3_FAILED || !ota_confirm(&s3_slot_io, OTA_RUNNING)) {
        send("!native-confirm\n");
        s->failed = true;
        return;
    }
    s3_confirm_boot();
    s3_guard_start();
    send("@native-confirmed\n");
#ifdef S3_GUARD
    s3_home_moved(s->desktop);
    redraw(s, now);
#endif
}

static void transfer(void *context, uint32_t now)
{
    session_t *s = context;
    const s3_transfer_view_t *v = s3_transfer();
    s3_transfer_state_t state = v->state;
    unsigned percent = v->percent;
    int delay = s3_transfer_step(now, &s3_transfer_usb);
    if (state != v->state || percent != v->percent)
        redraw(s, now);
    if (delay >= 0)
        s3_arm(&s->tasks[TRANSFER], now, delay, 0);
}

static void card(void *context, uint32_t now)
{
    session_t *s = context;
    desktop_t *d = s->desktop;
    if (d->card != CARD_BUSY) {
#ifdef S3_GUARD
        /* Settings has said that the new version starts. The guard waits for
         * the end of a trial, which comes within its twenty seconds. */
        if (d->card == CARD_STAGED && d->shell) {
            if (!s3_guard_on()) {
                s3_arm(&s->tasks[CARD], now, 1500, 0);
                return;
            }
            if (s3_store_flush())
                s3_restart();
            d->card = CARD_STORAGE;
            redraw(s, now);
        }
#endif
        return;
    }
    if (s->reader.ota && d->installing && d->battery < 20)
        d->card = CARD_POWER;
    else
        d->card = card_step(&s->reader, now);
    if (d->card == CARD_BUSY) {
        if (s->reader.ota && s->reader.fat.file && s->reader.fat.size) {
            unsigned progress = 20 * s->reader.fat.copied / s->reader.fat.size;
            if (progress != d->progress) {
                d->progress = progress;
                redraw(s, now);
            }
        }
        s3_arm(&s->tasks[CARD], now, 1, 0);
        return;
    }
    if (s->reader.ota) {
        if (d->card == CARD_APPROVE) {
            approved = native_update.header;
            memcpy(d->checked, approved.version, sizeof d->checked);
            send("@native-verified\n");
        } else if (d->card == CARD_STAGED) {
            send("@native-staged\n");
            s3_arm(&s->tasks[CARD], now, 1500, 0);
        } else {
            send("@native-rejected\n");
        }
        card_stop(&s->reader);
        d->installing = false;
        redraw(s, now);
        return;
    }
    if (d->card == CARD_SIGNED) {
        for (unsigned i = 0; i < sizeof d->checked; ++i)
            d->checked[i] = update.file.d.version[i];
        send("@card-signed\n");
    } else {
        send("@card-rejected\n");
    }
    card_stop(&s->reader);
    redraw(s, now);
}

static void card_request(session_t *s, uint32_t now)
{
    desktop_t *d = s->desktop;
    if (d->card != CARD_BUSY) {
        s3_cancel(&s->tasks[CARD]);
        card_stop(&s->reader);
        return;
    }
    if (d->package == S3_CARD_NATIVE) {
        if (d->installing && !s3_store_flush()) {
            d->card = CARD_STORAGE;
            d->installing = false;
            return;
        }
        d->progress = 0;
        ota_begin(&native_update, OTA_RUNNING, d->installing ? &s3_slot_io : NULL,
                  d->installing ? &approved : NULL);
        card_native_begin(&s->reader, now, &native_update);
        s3_arm(&s->tasks[CARD], now, 2, 0);
        return;
    }
    card_update_begin(&s->reader, now, &update);
    s3_arm(&s->tasks[CARD], now, 2, 0);
}
#endif

#ifdef S3_BOOT_APPS
/* Not in internal RAM, where the rest of the input is. */
static __attribute__((noinline)) void lay_out(session_t *s)
{
    desktop_t *d = s->desktop;
#ifdef S3_CARD
    if (s3_lock_view(d->now).shows != S3_LOCK_AWAY) {
        s3_layout_place(&s->keys, S3_PLACE_NONE); /* Digits, Esc and nothing to switch. */
        s->keys.typing = false;
        return;
    }
#endif
    bool home = d->view == HOME && d->shell;
    unsigned place = S3_PLACE_NONE, field = d->view == FILLING ? s3_account_typing() : 0;
    if (s3_layout_second(s3_preferences()->language))
        place = home ? s3_home_place() : field ? S3_PLACE_ACCOUNT + field :
                d->view == APPS && s3_app_typing() ? s3_layout_app(s3_app_id()) : S3_PLACE_NONE;
    s3_layout_place(&s->keys, place);
    if (home)
        s->keys.typing = s3_home_typing(s->keys.cyrillic);
    if (d->view == FILLING)
        s->keys.typing = field != 0;
}

/* Alt and Shift have switched it. In the dark they only wake the screen. */
static __attribute__((noinline)) void switched(session_t *s, uint32_t now)
{
    desktop_t *d = s->desktop;
    if (awake_touch(&s->awake, d->now)) {
        s->keys.cyrillic = !s->keys.cyrillic;
    } else {
        s3_layout_keep(&s->keys);
        d->cyrillic = s->keys.cyrillic;
        d->layout_until = d->now + 1000000;
    }
    s3_arm(&s->tasks[LIGHT], now, 0, 0);
    redraw(s, now);
}
#endif

#if defined S3_BOOT_APPS && defined S3_CARD
/* The next key from the live screen in a browser. None reaches a private page,
 * so that whoever watches can not guess the PIN or pair another browser, and
 * none lets an app from outside in: that takes the owner at the device. */
static __attribute__((noinline)) bool remote_key(session_t *s, os_key_t *event)
{
    const desktop_t *d = s->desktop;
    while (s3_portal_key(s->held, event))
        if (event->kind == OS_RELEASE || (!s3_private(d) && d->view != ALLOWING))
            return true;
    return false;
}
#endif

static void take_input(session_t *s, uint32_t now)
{
    desktop_t *d = s->desktop;
    s->keys.typing = s3_app_typing() || s3_tool_typing(d->view);
#if defined S3_BOOT_APPS && defined S3_CARD
    lock_tick(s, now);
#endif
#ifdef S3_BOOT_APPS
    lay_out(s);
    bool cyrillic = s->keys.cyrillic;
#endif
    os_key_t event = {0};
    bool input_ready = d->keyboard && s3_key_event(&s->keys, d->now, &event);
#ifdef S3_BOOT_APPS
    if (s->keys.cyrillic != cyrillic)
        switched(s, now);
#endif
    bool sample = s3_button();
    if (sample != s->raw) {
        s->button_since = now;
        s->raw = sample;
    }
    /* CPU1 can see a whole tap during one frame. Merge it with the
     * physical level so a held button cannot close the next screen. */
    bool tap = s3_g0_home() && !s->pressed;
    if (tap || (s->pressed != s->raw && now - s->button_since >= G0_DEBOUNCE_MS)) {
        s->pressed = tap || s->raw;
        if (s->pressed) {
            event = (os_key_t){.code = GO_HOME, .kind = OS_PRESS};
            input_ready = true;
        }
    }
#if defined S3_BOOT_APPS && defined S3_CARD
    if (!input_ready)
        input_ready = remote_key(s, &event);
#endif
    if (!input_ready)
        return;
    if (event.kind != OS_RELEASE)
        s3_arm(&s->tasks[LIGHT], now, 0, 0);
    if (event.kind != OS_RELEASE && awake_touch(&s->awake, d->now)) {
        s->keys.repeating = 0;
        redraw(s, now);
        return;
    }
    unsigned selected = d->selection;
#ifdef S3_FLASH_STORE
    unsigned volume = s3_preferences()->volume;
#endif
#ifdef S3_COLD_BOOT
    enum motion_view before = d->motion;
#endif
#ifdef S3_CARD
    enum card_status old_card = d->card;
#endif
#ifdef S3_GUARD
    bool page = d->crash || s3_home_error();
#endif
    if (!dispatch_event(d, &event))
        return;
#ifdef S3_GUARD
    if (!page && (d->crash || s3_home_error())) {
        s3_crash_t crash;
        char text[S3_CRASH_TEXT];
        if (s3_crash_last(&crash)) {
            s3_crash_text(&crash, text);
            usb_send(text);
        }
    }
#endif
#ifdef S3_CARD
    if ((old_card == CARD_BUSY) != (d->card == CARD_BUSY))
        card_request(s, now);
    if (s3_transfer()->state != LINK_CLOSED)
        s3_arm(&s->tasks[TRANSFER], now, 0, 0);
    else
        s3_cancel(&s->tasks[TRANSFER]);
#endif
#ifdef S3_COLD_BOOT
    motion_follow(s, before, now);
#endif
    if (selected != d->selection && d->view == HOME)
        s->offset = event.code == S3_KEY_LEFT || event.code == S3_KEY_UP ? -38 : 38;
    else if (d->view != HOME)
        s->offset = 0;
#ifdef S3_FLASH_STORE
    if (volume != s3_preferences()->volume)
        os_tone(880, 40);
    if (s3_storage() == S3_PENDING)
        schedule_save(s, now);
#endif
    redraw(s, now);
}

/* Every key that waits, before the next picture. One picture for each would
 * put the last note of a chord several pictures behind the first. */
static void input(void *context, uint32_t now)
{
    session_t *s = context;
    unsigned taken = 0;
#ifdef S3_BOOT_APPS
    if (s3_shot_busy())
        return;
#endif
    bool more;
    do {
        take_input(s, now);
        more = s->desktop->keyboard && s3_keys_waiting();
#if defined S3_BOOT_APPS && defined S3_CARD
        more |= s3_portal_keys(s->held);
#endif
    } while (++taken < S3_KEYS_MOST && more);
}

#ifdef S3_BOOT_APPS
/* Takes the picture that was asked for, now that it is on the screen. Once in
 * a long while, so noinline: paint() is in internal RAM. */
static __attribute__((noinline)) void shoot(session_t *s, uint32_t now)
{
    s->desktop->shoot = false;
    s3_send_pause(); /* It works in the display's strips. */
    if (s3_shot_start(s->desktop))
        s3_arm(&s->tasks[SHOT], now, 0, 0);
    else
        redraw(s, now);
}
#endif

static void paint(void *context, uint32_t now)
{
    session_t *s = context;
#ifdef S3_BOOT_APPS
    if (s->awake.state == AWAKE_DARK)
        s->desktop->shoot = false;
    if (s3_shot_busy()) {
        s3_arm(&s->tasks[REDRAW], now, 2, 0);
        return;
    }
#endif
    if (s->awake.state == AWAKE_DARK)
        return;
#ifdef S3_CARD
    /* A full launcher redraw can outlast the deadline for the host to
     * collect the two release reports. Keep polling until we detach. */
    if (s3_hid_draining()) {
        s3_arm(&s->tasks[REDRAW], now, 1, 0);
        return;
    }
    /* Recorder supplies one PCM chunk per draw. Keep servicing input
     * and DMA until the previous chunk has left the package queue. */
    if (s3_pcm_wait()) {
        s3_arm(&s->tasks[REDRAW], now, 2, 0);
        return;
    }
#endif
#ifdef S3_COLD_BOOT
    enum motion_view before = s->desktop->motion;
#endif
    prepare(s->desktop, s->offset);
#if defined S3_BOOT_APPS && defined S3_CARD
    /* Drawing can turn the backlight off after the hint, without a key.
     * The next view also needs its own brightness back on its first draw. */
    bool torch = s3_app_torch() >= 0;
    if (torch || s->torch)
        s3_arm(&s->tasks[LIGHT], now, 0, 0);
    s->torch = torch;
#endif
#ifdef S3_COLD_BOOT
    if (before != s->desktop->motion)
        s3_arm(&s->tasks[SENSOR], now, 0, 0);
#endif
    if (!show(s->desktop)) {
        s->failed = true;
        return;
    }
    if (s->offset) {
        s->offset = s->offset > 10 ? 10 : s->offset < -10 ? -10 : 0;
        s3_arm(&s->tasks[REDRAW], now, 16, 0);
    } else if (s->desktop->next_draw != INT64_MAX) {
        s3_arm(&s->tasks[REDRAW], now, s3_draw_delay(s->desktop->now, s->desktop->next_draw), 0);
    }
#ifdef S3_BOOT_APPS
    if (s->desktop->shoot && !s->offset && s3_strip_piece())
        shoot(s, now);
#endif
}

#ifdef S3_BOOT_APPS
/* A turn of the screenshot, between those of the sound. */
static void shot(void *context, uint32_t now)
{
    session_t *s = context;
    s3_shot_step(s->desktop);
    if (s3_shot_busy())
        s3_arm(&s->tasks[SHOT], now, 0, 0);
    else
        redraw(s, now);
}
#endif

#ifdef S3_CARD
static void usb_step(void *context, uint32_t now)
{
    session_t *s = context;
    s3_hid_step(now);
    if (s3_portal_turn(s->desktop, now)) {
        redraw(s, now);
        s3_arm(&s->tasks[LIGHT], now, 0, 0); /* Its brightness may be new. */
    }
    if (s3_drive_step(now) && s3_home_drive())
        redraw(s, now);
#ifdef S3_GUARD
    /* A step may take the memory of the picture that a screenshot reads. */
    if (!s3_shot_busy() && s3_home_storage_step(s->desktop, now))
        redraw(s, now);
    if (s3_home_storage_pending())
        s3_arm(&s->tasks[USB_TASK], now, 1, 0);
#endif
    if (s3_drive_pending())
        s3_arm(&s->tasks[USB_TASK], now, s3_drive_wait(), 0);
    else if (s3_hid_pending() || s3_portal_runs())
        s3_arm(&s->tasks[USB_TASK], now, s3_portal_wait(), 0);
}

static void derive(void *context, uint32_t now)
{
    session_t *s = context;
    if (s3_lock_step(s->desktop->now)) {
        s3_lock_moved(s->desktop);
        redraw(s, now);
    }
    if (!s3_vault_pending())
        return;
    s3_vault_step();
    if (!s3_vault_pending() && *s3_app_id())
        redraw(s, now);
}
#endif

#ifdef S3_SERVICES
/* The network under the services and their fibers, from the scheduler's
 * stack at the runtime's interrupt level. Never from an interrupt. */
static void services(void *context, uint32_t now)
{
    session_t *s = context;
    svc_net_run(NULL, now);
    bool draw = svc_woken();
#ifdef S3_BOOT_APPS
    draw |= s3_home_store(s->desktop) && s->desktop->view == HOME;
#endif
    if (draw)
        redraw(s, now);
}
#endif

#ifdef S3_WIFI
#if S3_VENDOR_ON
/* The driver's log goes over USB, a line on each turn that somebody reads, and
 * not while anything else uses the cable. */
static bool log_free(void)
{
#ifdef S3_CARD
    if (s3_hid_pending() || s3_portal_pending() || s3_drive_pending() || s3_transfer()->state != LINK_CLOSED)
        return false;
#endif
    return usb_free();
}
#endif

/* Before the task of the services in time, and never on their fibers. */
static void wifi(void *context, uint32_t now)
{
    session_t *s = context;
    char line[S3_WIFI_LINE];
#ifdef S3_BLE
    s3_ble_give_way();
#endif
    s3_wifi_system_run(NULL, now);
#if S3_VENDOR_ON
    if (log_free() && s3_wifi_line(line))
        usb_send(line);
#else
    if (s3_wifi_line(line))
        send(line);
#endif
    if (s3_home_wifi_step(s->desktop->now) && s->desktop->view == HOME)
        redraw(s, now);
}
#endif

#ifdef S3_BLE
static void bluetooth(void *context, uint32_t now)
{
    session_t *s = context;
    char line[S3_BLE_LOG];
    s3_ble_system_run(NULL, now);
    if (s3_ble_line(line))
        send(line);
    bool app = s->desktop->view == APPS;
    if ((s3_home_ble_step(!app) && s->desktop->view == HOME) || (app && s3_ble_says()))
        redraw(s, now);
}
#endif

#ifdef S3_GUARD
/* Settings asked to erase everything. A system still on trial is kept
 * first, as the restart would count as its failure. */
static void s3_home_erase(session_t *s)
{
    if (!s3_guard_on())
        return;
    s->desktop->erase = false;
    s3_play_stop();
    if (s3_store_erase())
        s3_restart();
    s3_home_erase_failed();
    s3_lock_erase_failed();
    redraw(s, s->clock.ms);
}
#endif

static void interact(desktop_t *d)
{
    session_t s = {.desktop = d};
    s.raw = s.pressed = s3_button();
    s.tasks[TIMERS].run = timers;
    s.tasks[INPUT].run = input;
    s.tasks[REDRAW].run = paint;
#ifdef S3_CARD
    s.tasks[CARD].run = card;
    s.tasks[TRANSFER].run = transfer;
    s.tasks[HEALTH].run = health;
    s.tasks[DERIVE].run = derive;
    s.tasks[USB_TASK].run = usb_step;
#endif
    s.tasks[LIGHT].run = light;
#ifdef S3_BOOT_APPS
    s.tasks[SHOT].run = shot;
#endif
    s3_arm(&s.tasks[LIGHT], 0, 0, 0);
#ifdef S3_SERVICES
    s.tasks[SERVICES].run = services;
#endif
#ifdef S3_WIFI
    s.tasks[WIFI_TASK].run = wifi;
#endif
#ifdef S3_BLE
    s.tasks[BLE_TASK].run = bluetooth;
#endif
#ifdef S3_FLASH_STORE
    s.tasks[SAVE].run = save;
    s.tasks[SOUND].run = sound;
    s.tasks[BATTERY].run = battery;
    s3_arm(&s.tasks[BATTERY], 0, 12, 0);
#endif
    /* Charge elapsed time to the old state before accepting a new key. */
    s3_arm(&s.tasks[TIMERS], 0, 4, 4);
    s3_arm(&s.tasks[INPUT], 0, 4, 4);
    s.clock.boundary = cycles();
#ifdef S3_GUARD
    s3_rtc_restore(d->now); /* The start is not in the system's clock. */
#endif
    unsigned wakes = 0;
#ifdef S3_COLD_BOOT
    s.tasks[SENSOR].run = motion;
    d->motion = MOTION_IDLE;
#ifdef S3_BOOT_APPS
    session = &s;
    s3_tilt_now = tilt_now;
    restore_steps();
#endif
#endif
    while (!s.failed && guarded()) {
        uint32_t previous = s.clock.ms;
        uint32_t now = s3_clock_update(&s.clock, cycles(), PER_MS);
        d->now += (int64_t)(now - previous) * 1000;
#ifdef S3_GUARD
        s3_rtc_keep(d->now);
#endif
#ifdef S3_CARD
        s3_play_time(d->now);
#endif
        uint32_t wait = s3_wait(s.tasks, TASKS, now);
        if (!wait) {
#ifdef S3_BOOT_APPS
            /* Before the tasks, which then draw what came of it. */
#ifdef S3_COLD_BOOT
            enum motion_view before = d->motion;
#endif
            if (!s3_shot_busy() && s3_launch_step(d))
                redraw(&s, now);
#ifdef S3_COLD_BOOT
            motion_follow(&s, before, now);
#endif
#endif
            s3_run(s.tasks, TASKS, &s, now);
#if defined(S3_COLD_BOOT) && defined(S3_BOOT_APPS)
            track_steps(&s, now);
#endif
#ifdef S3_SERVICES
            /* A request from this pass, or the next poll of the link. */
            svc_net_arm(&s.tasks[SERVICES], now);
#endif
#ifdef S3_WIFI
            s3_wifi_system_arm(&s.tasks[WIFI_TASK], now);
#endif
#ifdef S3_BLE
            s3_ble_system_arm(&s.tasks[BLE_TASK], now);
#endif
#ifdef S3_GUARD
            s3_played_step(&s.played, s3_app_game() && !s3_locked() ? s3_app_id() : "", d->now,
                           awake_dark_us(&s.awake, d->now));
            if (d->erase)
                s3_home_erase(&s);
            s3_guard_pass(now);
#endif
#ifdef S3_FLASH_STORE
            s3_speaker_dark(s.awake.state == AWAKE_DARK, now);
#ifdef S3_CARD
            bool audio = s3_voice_pending() || s3_play_pending();
            if (!s.tasks[USB_TASK].armed && (s3_hid_pending() || s3_portal_runs() ||
                                              s3_drive_pending()))
                s3_arm(&s.tasks[USB_TASK], now, 0, 0);
#ifdef S3_GUARD
            if (!s.tasks[USB_TASK].armed && s3_home_storage_pending())
                s3_arm(&s.tasks[USB_TASK], now, 0, 0);
#endif
            /* Run one batch per pass after all input and device work. */
            if (s3_vault_pending() || s3_lock_working())
                s3_arm(&s.tasks[DERIVE], now, 0, 0);
            if (s3_play_changed()) {
                if (d->view == HOME && d->shell) {
                    s3_home_played();
                    redraw(&s, now);
                } else if (d->music) {
                    redraw(&s, now);
                }
            }
#else
            bool audio = s3_speaker_pending();
#endif
            if (!s.tasks[SOUND].armed && audio)
                s3_arm(&s.tasks[SOUND], now, 0, 0);
            /* An app may also save during open, a timed draw or close.
             * Do not postpone a pending flush on every frame. */
            if (!s.tasks[SAVE].armed && s3_storage() == S3_PENDING)
                schedule_save(&s, now);
#endif
            continue;
        }
        /* The two periodic tasks bound the alarm to at most 4 ms. */
        if (s3_idle_until(s.clock.boundary + wait * PER_MS) && wakes < 2 && ++wakes == 2) {
#if defined(S3_COLD_BOOT) && !defined(S3_RECOVERY)
#ifdef S3_CARD
            if (OTA_RUNNING->state == OTA_TRIAL)
                s3_arm(&s.tasks[HEALTH], 0, 500, 500);
            else {
                s3_confirm_boot();
                s3_guard_start();
            }
#else
            s3_confirm_boot();
#endif
#endif
            send("@timer-ok\n");
#ifdef S3_RECOVERY
            usb_send("@sumios-s3-recovery\n");
#elif defined(S3_COLD_BOOT)
#ifdef S3_GUARD
            /* Why it started, the slow clock's period and the time, 0 for none. */
            char line[REPORT];
            int64_t utc = s3_wall_utc();
            put_report(line, 'C', s3_rtc_cause(), S3_RTC->period, utc < 0 ? 0 : (unsigned)(utc / 1000000));
            send(line);
            usb_send(line);
#ifdef S3_MAPPED
            /* How the flash is read (flash_speed.md). */
            uint32_t mode[3], chip[3];
            s3_flash_speed_report(&d->flash, mode, chip);
            put_report(line, 'M', mode[0], mode[1], mode[2]);
            send(line);
            usb_send(line);
            put_report(line, 'N', chip[0], chip[1], chip[2]);
            send(line);
            usb_send(line);
#endif
#endif
            usb_send("@sumios-s3-running\n");
#endif
        }
    }
#if defined(S3_COLD_BOOT) && defined(S3_BOOT_APPS)
    s3_tilt_now = NULL;
    session = NULL;
#endif
}

#ifdef S3_BOOT_APPS
/* With packages the product is the home screen. Without them the small
 * launcher's tools are all there is. The scripted sessions keep the small
 * launcher, see boot/input.c. */
__attribute__((weak)) bool s3_home_first(void) { return s3_apps_count() > 0; }
#endif

void probe(unsigned entry)
{
#ifdef S3_RECOVERY
    if (!s3_recovery_check())
        return;
#endif
    unsigned mhz = s3_clock_start();
#ifdef S3_COLD_BOOT
    s3_ticks_us = mhz;
#endif
    if (!mhz || mhz != s3_ticks_us) {
        send("!clock\n");
        return;
    }
    s3_flash_speed_t flash = {0};
#ifdef S3_MAPPED
    s3_flash_speed_start(&flash, mhz);
#endif
    send("@ready\n");
#ifdef S3_GUARD
    s3_guard_boot();
    s3_rtc_restore(0); /* For the first picture. */
#endif
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
#ifdef S3_GUARD
    s3_guard_watch();
    uintptr_t sp;
    __asm__ volatile ("mov %0, a1" : "=a"(sp));
    s3_stack_fill((volatile uint32_t *)stack_guard + 16,
                  (volatile uint32_t *)(sp - S3_STACK_MARGIN));
#endif
#ifdef S3_FLASH_STORE
#ifdef S3_BOOT_APPS /* The page is nobody's yet. */
    bool mounted = s3_store_mount(s3_app_buffer(S3_STORE_SCRATCH), S3_STORE_SCRATCH);
#else
    bool mounted = s3_store_mount(pixels, sizeof pixels);
#endif
    send(mounted ? "@store-ready\n" : "@store-disabled\n");
    s3_tools_restore();
    s3_preferences_restore();
#ifdef S3_BOOT_APPS
    s3_notify_start();
#endif
#endif
#ifdef S3_GUARD
    s3_crash_t crash;
    bool crashed = s3_crash_take(&crash);
    if (crashed) {
        char text[S3_CRASH_TEXT];
        s3_crash_keep(&crash);
        s3_crash_text(&crash, text);
        send("@crash\n");
        send(text);
    }
#endif
    /* A key pressed during the panel reset or catalogue scan counts. */
    bool keyboard = s3_keys_init();
    bool lit = false;
#ifdef S3_GUARD
    lit = s3_panel_resume();
#endif
    if (!lit && !s3_panel_init()) {
        send("!panel\n");
        return;
    }
    unsigned id = s3_panel_probe();
    unsigned madctl = s3_panel_madctl();
    desktop_t d = {.battery = -1, .selection = START, .keyboard = keyboard, .panel = madctl == 0x6c,
                   .mhz = s3_ticks_us, .flash = flash};
#ifndef S3_RECOVERY
    if (!s3_show_start()) {
        send("!panel\n");
        return;
    }
#endif
#ifdef S3_GUARD
    /* An update keeps the old loader. Give those boards a picture as
     * soon as the system can draw, before it loads the app catalogue. */
    if (!lit) {
        s3_home_boot(UI_ONE / 8, false);
        if (s3_show(&d))
            s3_panel_light(s3_brightness());
    }
#endif
#ifdef S3_LIBRARY
    s3_open_start(); /* RTC memory outlived the restart. */
    s3_app_forget_kept();
    s3_library_start(send);
#endif
    report('P', id, madctl, d.keyboard);
#ifdef S3_BOOT_APPS
#ifdef S3_GUARD
    s3_next_t next = START_SYSTEM;
#endif
    if (DEMO) {
        d.no_launcher = s3_home_first();
        s3_home_start(&d, false);
#ifdef S3_GUARD
        next = s3_start_screen(&d);
        if (next == START_SYSTEM) {
            s3_home_boot(UI_ONE, false);
            s3_show(&d);
        }
#endif
    }
#ifdef S3_CARD
    s3_lock_restore(d.now); /* Nothing of the desktop has been drawn yet. */
#endif
#ifdef S3_GUARD
    if (next >= START_CHOICE)
        s3_home_route(&d, next);
#endif
#endif
#ifdef S3_RECOVERY
    d.stopped = *S3_STOPS == s3_stops_word(S3_STOPS_MOST);
#endif
#ifdef S3_GUARD
    if (crashed)
        s3_home_stopped(&d, crash.app);
#endif
    for (unsigned i = 0; i < (DEMO ? 1 : FRAME_COUNT); ++i) {
        /* An interactive build carries no tour. */
        if (!DEMO && !exercise(&d, i)) {
            send("!navigation\n");
            return;
        }
        /* "T" and "F" give the cycles of composing and of showing. In strips
         * the first is what runs once a picture: the app, the shell's scene or
         * the launcher's layer. The second has the composing of the strips,
         * which runs while the one before is on the wire, and the wait for the
         * refresh. */
        unsigned start = cycles();
        prepare(&d, 0);
        unsigned draw = cycles();
        if (!show(&d)) {
            send("!frame\n");
            return;
        }
        unsigned end = cycles();
        if (i == 0) {
            s3_panel_light(s3_brightness());
            send("@first\n");
#ifndef S3_RECOVERY
            tell_way();
#endif
            report('T', end - entry, draw - start, end - draw);
#ifdef S3_GUARD
            s3_stack_report(S3_STACK_FIRST);
#endif
        }
        if (i == 4) {
            uint32_t a, b, c;
#ifndef S3_RECOVERY
            s3_display_stop(); /* The reads count in row order. */
#endif
            if (!s3_panel_read(0, 0, &a) || !s3_panel_read(68, 15, &b) ||
                !s3_panel_read(73, 20, &c)) {
                send("!frame\n");
                return;
            }
#ifndef S3_RECOVERY
            if (!s3_show_start()) {
                send("!panel\n");
                return;
            }
#endif
            report('R', a, b, c);
        }
#ifdef S3_RECOVERY
        report('F', s3_frame_crc(pixels), draw - start, end - draw);
#else
        report('F', s3_show_crc(&d), draw - start, end - draw);
#endif
        while (!DEMO && cycles() - end < 300 * PER_MS) {}
    }
    send("@interactive\n");
#ifdef S3_SERVICES
    svc_board_start(0);
#endif
#ifdef S3_WIFI
    s3_home_wifi(0);
#endif
#ifdef S3_BLE
    s3_home_ble();
#endif
    interact(&d);
    send("!frame\n");
#ifdef S3_GUARD
    s3_fault_stop(guarded()); /* 0 for a stack overrun, 1 for the panel. */
#endif
}
