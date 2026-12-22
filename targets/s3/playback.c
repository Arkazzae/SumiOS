/* Local MP3 playback. A pass opens one file, reads at most two sectors
 * worth of data, decodes one frame or resamples part of it. The shell
 * and foreground app share the same state machine and output queue.
 *
 * A track that is an address plays from a network source (s3_live_t,
 * svc/play.c) when one is set: the source fills its ring on a service
 * fiber, and a pass here moves what the ring has into the same input,
 * decodes and resamples as for a file. As in the release's sound task,
 * a stream first gathers PLAYER_RING_START bytes, and again after the
 * output ran dry.
 *
 * The decoder and its buffers are in `work`, which is in use only while a
 * source is open (s3_play_open). The rest of the time the memory may hold
 * anything, so an open initialises it before reading any of it. */
#include "playback.h"
#include "app.h"
#include "audio/mp3.h"
#include "card/blocks.h"
#include "card/files.h"
#include "i2s.h"
#include "player/machine.h"
#include "player/resample.h"
#include "player/ring.h"
#include "player/tracks.h"
#include <limits.h>
#include <string.h>

enum { COMPACT = 16384, NORMAL = 24576, SAMPLES = S3_FRAMES * 12, JUNK = 32768 };
static struct {
    player_t state;
    player_tracks_t tracks;
    live_play_t live;
    int64_t now;
    bool changed, open, eof, jump, played;
    /* The open track is a stream: filling until enough has come, a
     * redirect or list named the next address, nothing decoded yet. */
    bool streaming, filling, moved, redirect, decoded;
    bool refused; /* s3_play_refuse */
    uint32_t skip, junk;
    os_folder_t *scan;
    size_t names;
    player_rate_t rate;
    uint32_t size, offset, at, have, room, fraction;
    unsigned first, queued, done, count;
} p;

static struct {
    mp3_t decoder;
    uint8_t input[NORMAL];
    int16_t pcm[MP3_MAX_SAMPLES], out[SAMPLES];
} work __attribute__((aligned(16)));

#ifdef S3_IDLE_TEST
#include "tests/idle.h"
__attribute__((constructor)) static void idle_at_start(void) { s3_idle(&work, sizeof work); }
#else
#define s3_idle(at, size) ((void)0)
#define s3_busy(at, size) ((void)0)
#endif

const live_play_t *const s3_play = &p.live;
static const s3_live_t *network;

void s3_play_live(const s3_live_t *source) { network = source; }

static bool live(void)
{
    return p.state.live >> p.state.track & 1;
}

void s3_play_time(int64_t now) { p.now = now; }
bool s3_play_scanning(void) { return p.scan != NULL; }
/* For the arena and the Portal, which are never there together, see arena.c
 * and net/portal.c. */
bool s3_play_open(void) { return p.state.open; }
void s3_play_refuse(bool refuse) { p.refused = refuse; }

bool s3_play_changed(void)
{
    bool changed = p.changed;
    p.changed = false;
    return changed;
}

/* Also while a paused stream waits to let go, or a lost one to try again. */
bool s3_play_pending(void)
{
    return p.scan || p.state.state == OS_STARTING || p.state.state == OS_PLAYING ||
           p.state.state == OS_WAITING || (p.state.state == OS_PAUSED && p.state.due != INT64_MAX);
}

static void text(char *to, const char *from)
{
    size_t n = from ? strlen(from) : 0;
    if (n > LIVE_TEXT_MAX) {
        n = LIVE_TEXT_MAX;
        while ((from[n] & 0xc0) == 0x80)
            --n;
    }
    if (n)
        memcpy(to, from, n);
    to[n] = 0;
}

static void describe(void)
{
    const os_track_t *track = p.tracks.list + p.state.track;
    p.live.track = p.state.track;
    p.live.count = p.state.count;
    p.live.colour = track->colour;
    p.live.live = live();
    p.live.says[0] = 0;
    p.live.picture = track->picture;
    text(p.live.title, track->title);
    text(p.live.line, track->line);
    p.live.seconds = p.live.length = 0;
    p.changed = true;
}

static void flush(void)
{
    p.queued = p.first = p.fraction = p.done = p.count = 0;
    p.rate.rate = 0;
    p.eof = false;
    p.skip = p.junk = 0;
    p.decoded = false;
}

static void action(unsigned todo)
{
    if (todo & PLAYER_DO_CLOSE) {
        if (p.streaming)
            network->close();
        else
            s3_stream_close();
        p.open = p.jump = p.streaming = false;
        flush();
        s3_idle(&work, sizeof work);
    }
    if (todo & PLAYER_DO_OPEN)
        p.redirect = p.moved;
    if ((todo & PLAYER_DO_OPEN) || p.state.track != p.live.track) {
        describe();
        p.open = (todo & PLAYER_DO_OPEN) != 0;
        p.jump = p.state.seek != 0;
        p.played = false;
    }
    if (todo & PLAYER_DO_SEEK) {
        flush();
        p.jump = true;
    }
    if (p.state.state != p.live.state || p.state.why != p.live.why) {
        p.live.state = p.state.state;
        p.live.why = p.state.why;
        p.changed = true;
    }
    /* As the release: the stream's memory stays across quick changes of
     * station, and goes back on a long pause, a failure or the end. */
    if (network && !p.state.open && p.state.state != OS_STARTING)
        network->quit();
}

static void event(player_event_t kind, int value)
{
    action(player_event(&p.state, kind, value, p.now));
}

/* A source open from the last list is closed through the same path. */
static void start(int first, const char *owner, bool compact)
{
    unsigned todo = player_start(&p.state, p.tracks.count, p.tracks.live, first, p.now);
    p.live = (live_play_t){0};
    memcpy(p.live.owner, owner, strlen(owner) + 1);
    p.room = compact ? COMPACT : NORMAL;
    action(todo);
}

/* Validate before replacing the current list. Addresses need the
 * network source. While refused (s3_play_refuse) or with the card lent out
 * no list starts. */
static bool request(const os_track_t *tracks, int count, int first, bool compact, const char *owner)
{
    if (p.refused || blocks_lent() || p.scan || !tracks || !owner || first < 0 || first >= count ||
        count > OS_TRACKS_MAX || strlen(owner) >= sizeof p.live.owner)
        return false;
    for (int i = 0; i < count; ++i)
        if (!tracks[i].source || (tracks[i].source[0] != '/' && !network))
            return false;
    if (!player_tracks_copy(&p.tracks, tracks, count))
        return false;
    start(first, owner, compact);
    return true;
}

static bool deny(void)
{
    if (p.refused)
        s3_app_deny();
    return false;
}

bool os_play(const os_track_t *tracks, int count, int first)
{
    return request(tracks, count, first, false, s3_app_id()) || deny();
}

bool os_play_compact(const os_track_t *tracks, int count, int first)
{
    return request(tracks, count, first, true, s3_app_id()) || deny();
}

bool s3_play_list(const os_track_t *tracks, int count, int first, bool compact, const char *owner)
{
    return request(tracks, count, first, compact, owner);
}

static bool mine(void)
{
    return p.live.count && !strcmp(p.live.owner, s3_app_id());
}

bool os_playing(os_playing_t *out)
{
    if (!mine() || !out)
        return false;
    *out = (os_playing_t){.state = p.live.state, .why = p.live.why, .track = p.live.track,
                          .live = p.live.live, .seconds = p.live.seconds, .length = p.live.length};
    memcpy(out->says, p.live.says, sizeof out->says);
    return true;
}

/* While refused, a paused or finished list does not go on, and no other
 * track is chosen: either would open a source. What plays goes on, and a
 * seek only moves within a file that is open. */
void s3_play_pause(bool pause)
{
    if (p.live.count && (pause || !p.refused))
        event(pause ? PLAYER_PAUSE : PLAYER_RESUME, 0);
}

void s3_play_move(int by)
{
    if (p.live.count && !p.refused)
        event(PLAYER_STEP, by % p.live.count);
}

void s3_play_seek(uint32_t seconds)
{
    if (p.live.count)
        event(PLAYER_SEEK, seconds > INT32_MAX ? INT32_MAX : (int)seconds);
}

void s3_play_cancel_scan(void)
{
    if (p.scan) {
        os_folder_close(p.scan);
        p.scan = NULL;
        s3_files_release();
        p.changed = true;
    }
}

void s3_play_stop(void)
{
    s3_play_cancel_scan();
    event(PLAYER_STOP, 0);
    p.state = (player_t){0};
    p.live = (live_play_t){0};
    p.tracks.count = 0;
    p.changed = true;
}

void os_pause(bool pause) { if (mine()) s3_play_pause(pause); }
void os_step(int by) { if (mine()) s3_play_move(by); }
void os_play_seek(uint32_t seconds) { if (mine()) s3_play_seek(seconds); }
void os_stop(void) { if (mine()) s3_play_stop(); }

void s3_play_forget(void)
{
    /* A package picture address will refer to another app after remapping. */
    for (unsigned i = 0; i < p.tracks.count; ++i)
        p.tracks.list[i].picture = NULL;
    if (p.live.picture) {
        p.live.picture = NULL;
        p.changed = true;
    }
}

void s3_play_scan(void)
{
    if (p.refused)
        return;
    s3_play_stop();
    p.names = 0;
    p.scan = os_folder_open("/music");
    if (!p.scan)
        s3_files_release();
}

static void scan(void)
{
    os_entry_t e;
    if (p.tracks.count == OS_TRACKS_MAX || !os_folder_next(p.scan, &e)) {
        bool ok = p.tracks.count == OS_TRACKS_MAX || os_error() == OS_OK;
        s3_play_cancel_scan();
        if (ok && p.tracks.count && !p.refused) {
            start(0, "", true);
            s3_play_pause(true);
        }
        return;
    }
    size_t n = strlen(e.name);
    if (e.folder || n < 5 || n + 8 > sizeof p.tracks.text - p.names)
        return;
    const char *ext = e.name + n - 4;
    if (ext[0] != '.' || (ext[1] | 32) != 'm' || (ext[2] | 32) != 'p' || ext[3] != '3')
        return;
    char *name = p.tracks.text + p.names;
    memcpy(name, "/music/", 7);
    memcpy(name + 7, e.name, n + 1);
    p.names += n + 8;
    p.tracks.list[p.tracks.count++] = (os_track_t){
        .source = name, .title = name + 7, .line = "microSD", .colour = 0x198b,
    };
}

static void refill(void)
{
    uint32_t left = p.have - p.at;
    if (p.room - p.have < 1024 && p.at) {
        memmove(work.input, work.input + p.at, left);
        p.at = 0;
        p.have = left;
    }
    uint32_t n = p.size - p.offset;
    if (n > 1024)
        n = 1024;
    if (n > p.room - p.have)
        n = p.room - p.have;
    if (!s3_stream_read(p.offset, work.input + p.have, n)) {
        event(PLAYER_LOST, 0);
        return;
    }
    p.offset += n;
    p.have += n;
}

static void seek(void)
{
    uint32_t seconds = p.state.seek;
    if (seconds > UINT32_MAX / work.decoder.rate ||
        (p.live.length && seconds >= p.live.length)) {
        event(PLAYER_ENDED, 0);
        return;
    }
    uint32_t position = mp3_seek(&work.decoder, seconds * work.decoder.rate);
    if (position >= p.size) {
        event(PLAYER_ENDED, 0);
        return;
    }
    p.offset = position;
    p.at = p.have = 0;
    p.jump = false;
    flush();
    p.live.seconds = seconds;
    p.changed = true;
}

static void decode(void)
{
    size_t used, left = p.have - p.at;
    bool end = p.offset == p.size;
    int n = mp3_decode(&work.decoder, work.input + p.at, left, end, work.pcm, &used);
    if (!used) {
        if (end)
            p.eof = true;
        else
            event(PLAYER_NOT_MP3, 0);
        return;
    }
    if (used > left) {
        /* A long ID3 tag can extend beyond the entire input window. */
        size_t skip = used - left;
        p.offset += skip > p.size - p.offset ? p.size - p.offset : (uint32_t)skip;
        p.at = p.have = 0;
    } else {
        p.at += used;
    }
    if (n) {
        if (p.rate.rate != work.decoder.rate) {
            player_rate_start(&p.rate, work.decoder.rate);
            p.live.length = mp3_duration(&work.decoder, p.size);
            p.changed = true;
        }
        p.count = n;
        p.done = 0;
    }
}

static void produce(void)
{
    unsigned tail = (p.first + p.queued) % SAMPLES;
    size_t room = SAMPLES - tail, made;
    if (room > SAMPLES - p.queued)
        room = SAMPLES - p.queued;
    if (room > S3_FRAMES * 2)
        room = S3_FRAMES * 2;
    p.done += player_resample(&p.rate, work.pcm + p.done, p.count - p.done, work.out + tail, room, &made);
    p.queued += made;
}

/* ---- Streams ------------------------------------------------------------ */

/* What the source said. A redirect or list keeps its address there. */
static void heard(int e)
{
    p.moved = e == PLAYER_MOVED;
    event((player_event_t)e, 0);
    p.moved = false;
}

/* Moves what the ring has into the input, skipping the rest of a long tag. */
static void take(void)
{
    while (p.skip) {
        uint32_t n = p.room - p.have;
        n = (uint32_t)network->read(work.input + p.have, p.skip < n ? p.skip : n);
        if (!n)
            return;
        p.skip -= n;
    }
    uint32_t left = p.have - p.at;
    if (p.at && p.room - p.have < 1024) {
        memmove(work.input, work.input + p.at, left);
        p.at = 0;
        p.have = left;
    }
    p.have += (uint32_t)network->read(work.input + p.have, p.room - p.have);
}

/* The release's sound task: junk after a good frame is skipped, a
 * stream that began with a file's Info frame goes on past its end, and
 * too much junk before any frame is not MP3. */
static void decode_live(bool end)
{
    size_t used, left = p.have - p.at;
    int n = mp3_decode(&work.decoder, work.input + p.at, left, end && !p.skip, work.pcm, &used);
    if (used > left) {
        /* A tag longer than the input: the rest comes out of the ring. */
        p.skip = (uint32_t)(used - left);
        p.at = p.have = 0;
        return;
    }
    p.junk += (uint32_t)used;
    p.at += (uint32_t)used;
    if (n > 0) {
        if (p.rate.rate != work.decoder.rate)
            player_rate_start(&p.rate, work.decoder.rate);
        p.decoded = true;
        p.junk = 0;
        p.count = (unsigned)n;
        p.done = 0;
        return;
    }
    if (used && p.decoded && work.decoder.info.frames)
        mp3_init(&work.decoder);
    if ((!used && end) || (!p.decoded && p.junk > JUNK))
        p.eof = true;
}

static int stream_step(void)
{
    if (p.eof && !p.queued) {
        event(p.decoded ? PLAYER_ENDED : PLAYER_NOT_MP3, 0);
        return 0;
    }
    size_t waiting = network->waiting();
    bool end = network->ended() && !waiting;
    uint32_t left = p.have - p.at;
    if (p.filling) {
        uint32_t enough = PLAYER_RING_START < p.room * 3 / 4 ? PLAYER_RING_START : p.room * 3 / 4;
        if (!end && left + waiting < enough) {
            if (waiting)
                take();
            return waiting ? 0 : 4;
        }
        p.filling = false;
    }
    if (p.state.state == OS_STARTING && (p.queued >= 4 * S3_FRAMES || p.eof))
        event(PLAYER_BUFFERED, 0);
    if (p.queued == SAMPLES || p.eof) {
        if (waiting && p.room - (p.have - p.at) >= 1024) {
            take();
            return 0;
        }
        return 2;
    }
    if (p.done < p.count)
        produce();
    else if (p.skip || (left < MP3_MIN_INPUT && !end)) {
        if (waiting)
            take();
        else if (end)
            p.eof = true; /* a tag cut short by the end */
        else
            return 2;
    } else
        decode_live(end);
    return 0;
}

static int until_due(void)
{
    int64_t ms = (p.state.due - p.now) / 1000;
    return ms < 4 ? 4 : ms > 1000 ? 1000 : (int)ms;
}

/* Return a delay in ms. Once buffered, let the speaker set the cadence. */
int s3_play_step(void)
{
    if (p.scan) {
        scan();
        return 0;
    }
    if (!s3_play_pending())
        return -1;
    if (p.state.due <= p.now)
        event(PLAYER_TICK, 0);
    for (int e; p.streaming && (e = network->event()) != PLAYER_TICK;)
        heard(e);
    if (!p.state.open || p.state.state == OS_PAUSED || p.state.state == OS_WAITING)
        return p.state.due != INT64_MAX ? until_due() : 4;
    if (p.open && live()) {
        p.open = false;
        p.streaming = true;
        if (!network->open(p.redirect ? NULL : p.tracks.list[p.state.track].source,
                           p.room == COMPACT)) {
            event(PLAYER_NO_MEMORY, 0);
            return 0;
        }
        s3_busy(&work, sizeof work);
        mp3_init(&work.decoder);
        p.offset = p.have = p.at = 0;
        p.size = 0;
        flush();
        p.filling = true;
        if (p.live.says[0]) {
            p.live.says[0] = 0;
            p.changed = true;
        }
        return 0;
    }
    if (p.streaming) {
        if (network->says(p.live.says, sizeof p.live.says))
            p.changed = true;
        return stream_step();
    }
    if (p.open) {
        p.open = false;
        if (!s3_stream_open(p.tracks.list[p.state.track].source, &p.size)) {
            event(PLAYER_REFUSED, 0);
            return 0;
        }
        s3_busy(&work, sizeof work);
        mp3_init(&work.decoder);
        p.offset = p.have = p.at = 0;
        flush();
        return 0;
    }
    if (p.jump && work.decoder.rate) {
        seek();
        return 0;
    }
    if (p.eof && !p.queued) {
        event(p.played ? PLAYER_ENDED : PLAYER_NOT_MP3, 0);
        return 0;
    }
    if (p.state.state == OS_STARTING && (p.queued >= 4 * S3_FRAMES || p.eof))
        event(PLAYER_BUFFERED, 0);
    if (p.queued == SAMPLES || p.eof) {
        if (!p.eof && p.offset < p.size && p.room - (p.have - p.at) >= 1024 &&
            (p.have + 1024 <= p.room || p.at > p.room / 2)) {
            refill();
            return 0;
        }
        return 2;
    }
    if (p.done < p.count)
        produce();
    else if (p.have - p.at < MP3_MIN_INPUT && p.offset < p.size)
        refill();
    else
        decode();
    return 0;
}

bool s3_play_ready(void)
{
    return player_sounds(&p.state) && (p.queued >= S3_FRAMES || (p.eof && p.queued));
}

bool s3_play_output(int16_t *samples)
{
    if (!s3_play_ready())
        return false;
    unsigned n = p.queued > S3_FRAMES ? S3_FRAMES : p.queued;
    /* first advances in whole DMA blocks except for the final partial one. */
    memcpy(samples, work.out + p.first, n * sizeof *samples);
    if (n < S3_FRAMES)
        memset(samples + n, 0, (S3_FRAMES - n) * sizeof *samples);
    p.first = (p.first + n) % SAMPLES;
    p.queued -= n;
    p.played = true;
    p.fraction += n;
    if (p.fraction >= PLAYER_RATE) {
        p.fraction -= PLAYER_RATE;
        ++p.live.seconds;
        p.changed = true;
    }
    if (!p.eof && p.queued < S3_FRAMES) {
        event(PLAYER_EMPTY, 0);
        p.filling = p.streaming;
    }
    return true;
}
