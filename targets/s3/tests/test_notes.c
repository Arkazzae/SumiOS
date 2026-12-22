/* os_notes: the voices, the blocks rendered again while the DMA goes on, and the way through the
 * speaker. Nothing is played: the samples stay in the model of the DMA. */
#include "test.h"
#include "codec_model.h"
#include "sumios/devices.h"
#include "sumios/system.h"
#include "../bus.h"
#include "../pcm.h"
#include "../playback.h"
#include "../speaker.h"
#include "../voice.h"
#include <math.h>
#include <string.h>

/* The DMA can go on at every look at an owner bit and between any two pieces of a copy. */
static void moment(void);
static void *copy(void *to, const void *from, size_t size);
#define S3_DMA_MOVES() moment()
#define S3_I2S_TEST
#undef memcpy
#define memcpy copy
#include "../i2s.c"
#undef memcpy
#include "../notes.c"

#define TURN_TAU (2 * 3.14159265358979323846)
enum { N = S3_BUFFERS, F = S3_FRAMES };

/* --- What the rest of the sound says --- */

static bool playing, ready, recording;
static voice_t memo;
bool s3_play_pending(void) { return playing; }
bool s3_play_ready(void) { return ready; }
bool s3_pcm_active(void) { return recording; }
bool s3_pcm_queued(void) { return false; }
bool s3_pcm_input(void) { return false; }
bool s3_voice_capture(void) { return false; }
const voice_t *s3_voice(void) { return &memo; }
void s3_voice_output(int16_t *samples) { memset(samples, 0, F * 2); }
void s3_pcm_output(int16_t *samples) { memset(samples, 0, F * 2); }

bool s3_play_output(int16_t *samples)
{
    for (unsigned i = 0; i < F; ++i)
        samples[i] = 11;
    return true;
}

/* --- The DMA --- */

static unsigned moments, moves[64], move_count, seen, moved_in_copy;
/* `near`: next or in transfer when the driver looked, until it is sent. `touched`: the same, but
 * kept until remember(). `written`: the driver copied into it. */
static bool copying, near[N], touched[N], written[N];
static int16_t transfer[F]; /* The block in transfer as it was when the DMA came to it. */
static int16_t heard[4000][F];
static unsigned heard_count;

static void arrive(void)
{
    memcpy(transfer, blocks[audio_model.tail], sizeof transfer);
}

static void dma_next(void)
{
    unsigned n = audio_model.tail;
    if (!(ring[n].flags & OWNER))
        return;
    CHECK(!memcmp(transfer, blocks[n], sizeof transfer));
    if (heard_count < 4000)
        memcpy(heard[heard_count++], transfer, sizeof transfer);
    retire();
    near[n] = false;
    arrive();
}

static void moment(void)
{
    ++moments;
    for (unsigned i = 0; i < move_count; ++i)
        if (moves[i] == moments && !(copying && moved_in_copy++))
            dma_next();
    if (!copying) {
        seen = audio_model.tail;
        near[seen] = near[(seen + 1) % N] = true;
        touched[seen] = touched[(seen + 1) % N] = true;
    }
}

static void *copy(void *to, const void *from, size_t size)
{
    unsigned slot = (unsigned)((int16_t(*)[F])to - blocks);
    CHECK(!near[slot] && slot != audio_model.tail);
    CHECK((slot + N - seen) % N >= 2);
    copying = written[slot] = true;
    moved_in_copy = 0;
    for (size_t at = 0; at < size; at += 64) {
        memcpy((char *)to + at, (const char *)from + at, 64);
        moment();
    }
    copying = false;
    return to;
}

static uint32_t seed = 1;
static unsigned any(unsigned n)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % n;
}

/* A set of up to `most` different notes. */
static int chord(uint8_t *out, int most)
{
    int n = (int)any((unsigned)most + 1);
    for (int i = 0; i < n;) {
        uint8_t note = (uint8_t)(48 + any(24));
        if (!i || !memchr(out, note, (size_t)i))
            out[i++] = note;
    }
    return n;
}

static void quiet(void)
{
    s3_tx_stop();
    s3_notes_clear();
    memset(&audio_model, 0, sizeof audio_model);
    playing = ready = recording = false;
    memo.state = VOICE_CLOSED;
    memset(near, 0, sizeof near);
    move_count = heard_count = 0;
    codec_reset();
    CHECK(!s3_speaker_pending());
}

/* --- The voices --- */

static void one(voices_t *s, uint8_t note, unsigned wave)
{
    *s = (voices_t){.from = (uint8_t)wave};
    voices_set(s, &note, 1, wave);
}

static void pitch(void)
{
    static int16_t out[44100 / F * F];
    for (unsigned note = 0; note < 128; ++note) {
        double hz = 440 * pow(2, (note - 69.0) / 12);
        voices_t s;
        one(&s, (uint8_t)note, OS_SINE);
        double turns = 0;
        uint32_t phase = 0;
        for (unsigned i = 0; i < 1000; ++i) {
            voices_fill(&s, out, NOTE_RUN);
            uint32_t way = s.v[0].phase - phase; /* Under a turn at the lowest, 9 at the highest. */
            phase += way;
            turns += way + 4294967296.0 * round((hz * NOTE_RUN / 44100) - way / 4294967296.0);
        }
        double got = turns / 4294967296.0 / 1000 / NOTE_RUN * 44100;
        CHECK(fabs(1200 * log2(got / hz)) < 0.01);
        if (note < 36 || note > 107)
            continue;
        /* And in the samples: the first and the last time the sine rises through 0. */
        one(&s, (uint8_t)note, OS_SINE);
        for (unsigned i = 0; i < sizeof out / sizeof *out; i += F)
            voices_fill(&s, out + i, F);
        double first = -1, last = 0;
        int count = -1;
        for (unsigned i = 2000; i < sizeof out / sizeof *out; ++i)
            if (out[i - 1] < 0 && out[i] >= 0) {
                last = i - out[i] / (double)(out[i] - out[i - 1]);
                first = first < 0 ? last : first;
                ++count;
            }
        CHECK(fabs(1200 * log2(count / (last - first) * 44100 / hz)) < 0.2);
    }
}

static int steepest(const int16_t *s, unsigned n, int before)
{
    int most = 0;
    for (unsigned i = 0; i < n; ++i) {
        int d = abs(s[i] - before);
        most = d > most ? d : most;
        before = s[i];
    }
    return most;
}

/* A low sine at full level moves by 126 a sample. The attack adds up to 1.5 * 13500 / 384, the fade
 * less. Eight that rise at once stay below the same bound, as they share the scale. */
static void envelope(void)
{
    enum { STEP = 190, RISE = 12 * NOTE_RUN };
    int16_t out[F];
    voices_t s;
    one(&s, 36, OS_SINE);
    int last = 0;
    for (unsigned i = 0; i < RISE; i += NOTE_RUN, last = out[NOTE_RUN - 1]) {
        CHECK(s.v[0].level < NOTE_FULL);
        voices_fill(&s, out, NOTE_RUN);
        CHECK(steepest(out, NOTE_RUN, last) < STEP);
    }
    CHECK_EQ(s.v[0].level, NOTE_FULL); /* 8.7 ms. */
    CHECK(note_loud(0) == 0 && note_loud(NOTE_FULL) == NOTE_FULL);
    for (uint32_t i = 256; i <= NOTE_FULL; i += 256)
        CHECK(note_loud(i) >= note_loud(i - 256));
    voices_set(&s, NULL, 0, OS_SINE);
    unsigned fade = 0;
    for (; voices_sound(&s) && fade < 20000; fade += NOTE_RUN) {
        uint32_t before = s.v[0].level;
        voices_fill(&s, out, NOTE_RUN);
        CHECK(s.v[0].level < before);
        CHECK(steepest(out, NOTE_RUN, last) < STEP);
        last = out[NOTE_RUN - 1];
        if (fade == 882) /* 20 ms: still half. */
            CHECK(s.v[0].level > NOTE_FULL / 2);
    }
    CHECK(fade > 44100 * 115 / 1000 && fade < 44100 * 125 / 1000);
    CHECK_EQ(last, 0);

    /* Struck again at every point of the fade, taken over by another note, the other waves without
     * a jump in them, and all that at random with eight voices. */
    for (unsigned gap = 0; gap < 170; gap += 7) {
        one(&s, 36, OS_SINE);
        for (unsigned i = 0; i < 5; ++i)
            voices_fill(&s, out, F);
        voices_set(&s, NULL, 0, OS_SINE);
        last = out[F - 1];
        for (unsigned i = 0; i < gap; ++i) {
            voices_fill(&s, out, NOTE_RUN);
            last = out[NOTE_RUN - 1];
        }
        uint8_t note = gap & 1 ? 36 : 38;
        if (note == 38) /* The other seven voices are louder. */
            for (unsigned i = 1; i < VOICES; ++i)
                s.v[i] = (note_t){.level = NOTE_FULL, .note = 40 + i, .down = 1};
        uint8_t down[VOICES] = {41, 42, 43, 44, 45, 46, 47, note};
        voices_set(&s, note == 38 ? down : &note, note == 38 ? 8 : 1, OS_TRIANGLE);
        CHECK(s.v[0].note == note && s.v[0].down);
        for (unsigned i = 1; i < VOICES && note == 38; ++i)
            CHECK_EQ(s.v[i].note, 40 + i);
        if (note == 36) {
            voices_fill(&s, out, F);
            CHECK(steepest(out, F, last) < STEP);
        }
    }
    last = 0;
    int most = 0;
    s = (voices_t){0};
    for (unsigned i = 0; i < 20000; ++i) {
        uint8_t down[VOICES];
        int n = (int)any(9);
        for (int k = 0; k < n; ++k)
            down[k] = (uint8_t)(24 + k * 2 + any(2));
        voices_set(&s, down, (unsigned)n, any(2)); /* Up to 78 Hz, sine and triangle. */
        voices_fill(&s, out, F);
        int d = steepest(out, F, last);
        most = d > most ? d : most;
        last = out[F - 1];
    }
    printf("eight low voices at random: %d a sample at most\n", most);
    CHECK(most < 300);
    /* From sine to square while neither has an edge: half a turn is 337 samples. */
    one(&s, 36, OS_SINE);
    voices_fill(&s, out, F);
    s.v[0].phase = 0x06000000;
    voices_fill(&s, out, NOTE_RUN);
    voices_set(&s, (uint8_t[]){36}, 1, OS_SQUARE);
    last = out[NOTE_RUN - 1];
    voices_fill(&s, out, F);
    CHECK(steepest(out, F, last) < STEP);
    CHECK_EQ(s.from, OS_SQUARE);
}

/* The bound is 32767 * 128 / 129, one more for the rounding down of negative numbers. */
static void loud(void)
{
    int16_t out[F];
    int most = 0;
    static const uint32_t peaks[4] = {0x40000000, 0x40000000, 0x20000000, 0x7fff0000};
    for (unsigned wave = 0; wave < 4; ++wave)
        for (unsigned from = 0; from < 4; ++from)
            for (unsigned k = 0; k < 40; ++k) {
                voices_t s = {.from = (uint8_t)from, .wave = (uint8_t)wave};
                for (unsigned i = 0; i < VOICES; ++i) /* Low, so that all stay at the peak. */
                    s.v[i] = (note_t){.phase = peaks[wave] + (k & 1) * 0x80000000u,
                                            .level = k < 20 ? NOTE_FULL : any(NOTE_FULL + 1),
                                            .note = i,
                                            .down = k < 20 || any(2)};
                int32_t sum = NOTE_ROOM;
                for (unsigned i = 0; i < VOICES; ++i)
                    sum += note_loud(s.v[i].level);
                s.divisor = (uint32_t)(sum > NOTE_ROOM + NOTE_FULL ? sum : NOTE_ROOM + NOTE_FULL);
                voices_fill(&s, out, F);
                for (unsigned i = 0; i < F; ++i)
                    most = abs(out[i]) > most ? abs(out[i]) : most;
            }
    CHECK(most <= 32767 * 128 / 129 + 1);
    CHECK(most > 30000); /* The triangle and its full peak. */
    printf("eight voices at their peaks: %d of 32767\n", most);
}

/* --- Spectrum --- */

enum { BITS = 15, SIZE_FFT = 1 << BITS };
static double re[SIZE_FFT], im[SIZE_FFT];

static void fft(void)
{
    for (unsigned i = 1, j = 0; i < SIZE_FFT; ++i) {
        unsigned bit = SIZE_FFT >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            double t = re[i];
            re[i] = re[j];
            re[j] = t;
        }
    }
    for (unsigned len = 2; len <= SIZE_FFT; len <<= 1)
        for (unsigned k = 0; k < len / 2; ++k) {
            double c = cos(TURN_TAU * k / len), s = -sin(TURN_TAU * k / len);
            for (unsigned i = k; i < SIZE_FFT; i += len) {
                unsigned v = i + len / 2;
                double x = re[v] * c - im[v] * s, y = re[v] * s + im[v] * c;
                re[v] = re[i] - x;
                im[v] = im[i] - y;
                re[i] += x;
                im[i] += y;
            }
        }
}

static double weight(double f) /* A-weighting. */
{
    double q = f * f, a = 12194.0 * 12194;
    return 1.2589 * a * q * q /
           ((q + 424.36) * sqrt((q + 11599.29) * (q + 544496.41)) * (q + a));
}

/* The loudest tone below 12 kHz that is not a harmonic, against the fundamental. */
static void spectrum(void)
{
    double level[4] = {0};
    for (unsigned wave = 0; wave < 4; ++wave) {
        double worst[2] = {-200, -200};
        for (unsigned note = 36; note <= 107; ++note) {
            voices_t s;
            int16_t out[F];
            one(&s, (uint8_t)note, wave);
            voices_fill(&s, out, F);
            for (unsigned i = 0; i < SIZE_FFT; i += F) {
                voices_fill(&s, out, F);
                for (unsigned k = 0; k < F; ++k) { /* Blackman-Harris. */
                    double x = TURN_TAU * (i + k) / SIZE_FFT;
                    re[i + k] = out[k] / 32768.0 * (.35875 - .48829 * cos(x) + .14128 * cos(2 * x) -
                                                    .01168 * cos(3 * x));
                    im[i + k] = 0;
                }
            }
            fft();
            double hz = 440 * pow(2, (note - 69.0) / 12), base = 0, other = 0, sum = 0;
            for (unsigned i = 1; i < SIZE_FFT / 2; ++i) {
                double f = i * 44100.0 / SIZE_FFT, p = re[i] * re[i] + im[i] * im[i];
                double away = fabs(f - hz * round(f / hz)) * SIZE_FFT / 44100;
                sum += p * weight(f) * weight(f);
                if (away < 5 && f > hz / 2 && f < hz * 1.5)
                    base = p > base ? p : base;
                if ((away >= 5 || f < hz / 2) && i > 5 && f < 12000)
                    other = p > other ? p : other;
            }
            double db = 10 * log10(other / base);
            level[wave] += 10 * log10(sum) / 72;
            worst[note > 95] = db > worst[note > 95] ? db : worst[note > 95];
        }
        printf("wave %u: aliases at most %.1f dB up to note 95, %.1f dB up to 107\n", wave,
               worst[0], worst[1]);
        CHECK(worst[0] < (wave == OS_SINE ? -75 : -45));
        CHECK(worst[1] < (wave == OS_SINE ? -75 : -36));
    }
    for (unsigned wave = 1; wave < 4; ++wave) {
        printf("wave %u: %.2f dB against the sine\n", wave, level[wave] - level[0]);
        CHECK(fabs(level[wave] - level[0]) < 0.5);
    }
}

/* What a key may add to the sound: the A-weighted energy above four times the highest note, where a
 * sine has none, in the 93 ms around it, against that of the tone. A step or a corner in the
 * loudness of any note puts energy there, which is a click on a small speaker. */
static const struct {
    const char *what;
    struct {
        unsigned ago, count; /* So many runs before the key the first `count` notes were down. */
    } was[2];
    unsigned count; /* And from the key on. */
    int most;
} strikes[] = {
    {"one key", {{0, 0}}, 1, -45},
    {"a second after 5 ms", {{7, 1}}, 2, -45},
    {"after 20 ms", {{28, 1}}, 2, -45},
    {"after 100 ms", {{138, 1}}, 2, -45},
    {"a third", {{400, 2}}, 3, -45},
    {"a third that goes after 5 ms", {{400, 2}, {7, 3}}, 2, -42},
    {"one of two goes", {{400, 2}}, 1, -60},
    {"the same after 29 ms", {{400, 1}, {40, 0}}, 1, -38},
    {"eight at once", {{0, 0}}, 8, -45},
};

static double click(unsigned at, unsigned k)
{
    enum { WINDOW = 4096, BLOCKS = 100 };
    static const uint8_t n[] = {48, 52, 55, 50, 53, 57, 59, 60};
    static int16_t out[BLOCKS * F];
    voices_t s = {0};
    double sum[2] = {0};
    unsigned most = strikes[k].count;
    for (unsigned i = 0; i < 2; ++i)
        most = strikes[k].was[i].count > most ? strikes[k].was[i].count : most;
    for (unsigned i = 0; i < BLOCKS * F; i += NOTE_RUN) {
        for (unsigned j = 0; j < 2; ++j)
            if (strikes[k].was[j].ago && i == at - strikes[k].was[j].ago * NOTE_RUN)
                voices_set(&s, n, strikes[k].was[j].count, OS_SINE);
        if (i == at)
            voices_set(&s, n, strikes[k].count, OS_SINE);
        voices_fill(&s, out + i, NOTE_RUN);
    }
    double top = most == 8 ? 60 : n[most - 1], hz = 440 * pow(2, (top - 69) / 12);
    for (unsigned part = 0; part < 2; ++part) {
        const int16_t *from = part ? out + BLOCKS * F - WINDOW : out + at - WINDOW / 2;
        for (unsigned i = 0; i < SIZE_FFT; ++i) {
            double x = TURN_TAU * i / WINDOW;
            re[i] = i >= WINDOW ? 0 : from[i] / 32768.0 * (.35875 - .48829 * cos(x) +
                                      .14128 * cos(2 * x) - .01168 * cos(3 * x));
            im[i] = 0;
        }
        fft();
        for (unsigned i = 1; i < SIZE_FFT / 2; ++i) {
            double f = i * 44100.0 / SIZE_FFT;
            if (part || f > 4 * hz)
                sum[part] += (re[i] * re[i] + im[i] * im[i]) * weight(f) * weight(f);
        }
    }
    return 10 * log10(sum[0] / sum[1]);
}

static void clicks(void)
{
    for (unsigned k = 0; k < sizeof strikes / sizeof *strikes; ++k) {
        double worst = -200;
        for (unsigned at = 60 * F; at < 62 * F; at += NOTE_RUN) { /* Other places in the waves. */
            double db = click(at, k);
            worst = db > worst ? db : worst;
        }
        printf("click, %s: %.1f dB\n", strikes[k].what, worst);
        CHECK(worst < strikes[k].most);
    }
}

/* All eight fade, the lowest for the longest. A new note takes the quietest, the lowest here. */
static void choice(void)
{
    voices_t s = {0};
    int16_t out[F];
    uint8_t down[VOICES];
    for (unsigned i = 0; i < VOICES; ++i)
        down[i] = (uint8_t)(50 + i);
    voices_set(&s, down, VOICES, OS_SINE);
    voices_fill(&s, out, F);
    for (unsigned gone = 1; gone <= VOICES; ++gone) {
        voices_set(&s, down + gone, VOICES - gone, OS_SINE);
        voices_fill(&s, out, F);
    }
    for (unsigned i = 1; i < VOICES; ++i)
        CHECK(s.v[i - 1].level && s.v[i - 1].level < s.v[i].level);
    voices_set(&s, (uint8_t[]){90, 55}, 2, OS_SINE);
    CHECK(s.v[0].note == 90 && s.v[0].down && s.v[5].note == 55 && s.v[5].down);
    for (unsigned i = 1; i < VOICES; ++i)
        CHECK(i == 5 || (s.v[i].note == 50 + i && !s.v[i].down));
}

/* --- Rendering again --- */

static struct {
    voices_t start[N + 1], live;
    int16_t samples[N][F];
} old;

/* A full queue of notes, the DMA at slot `tail` of the ring and `missing` blocks not refilled. */
static void queue(unsigned tail, unsigned missing)
{
    quiet();
    CHECK(os_notes(NULL, 0, OS_SINE));
    CHECK(s3_tx_start());
    s3_notes_start();
    arrive();
    uint8_t down[VOICES];
    for (unsigned i = 0; i < 2 * N + tail + missing; ++i) {
        dma_next();
        if (i >= 2 * N + tail)
            continue;
        if (!any(3)) { /* Changes in the queue, too. */
            int n = chord(down, 8);
            CHECK(os_notes(down, n, (os_wave_t)any(4)));
            s3_notes_step();
        }
        int16_t *samples = NULL;
        CHECK_EQ(s3_tx_take(&samples), 1);
        s3_notes_output(samples);
        s3_tx_publish(true);
    }
    CHECK_EQ(audio_model.tail, (tail + missing) % N);
    moments = 0;
}

static void remember(void)
{
    for (unsigned back = 1; back <= N; ++back)
        old.start[back] = notes.before[s3_tx_slot(back)];
    old.live = notes.now;
    memcpy(old.samples, blocks, sizeof blocks);
    memset(written, 0, sizeof written);
    for (unsigned i = 0; i < N; ++i)
        touched[i] = !(ring[i].flags & OWNER);
}

/* Every block in the queue is either as it was, because the DMA was there, or what the voices give
 * when the new notes are known from the first changed block on. */
static unsigned verify(const uint8_t *down, int count, unsigned wave)
{
    voices_t now = {0};
    bool fresh = false;
    unsigned changed = 0;
    for (unsigned back = N; back; --back) {
        unsigned slot = s3_tx_slot(back);
        int16_t want[F];
        if (!fresh) {
            now = old.start[back];
            voices_set(&now, down, (unsigned)count, wave);
        }
        voices_t next = now;
        voices_fill(&next, want, F);
        fresh = written[slot];
        CHECK(fresh ? back <= N - 2
                    : touched[slot] || !(ring[slot].flags & OWNER) || back > N - 2);
        CHECK(!memcmp(blocks[slot], fresh ? want : old.samples[slot], sizeof want));
        /* So does its state. The slot of the oldest is also the next one's, see notes.c. */
        if (back < N)
            CHECK(!memcmp(&notes.before[slot], fresh ? &now : &old.start[back], sizeof now));
        if (fresh) {
            ++changed;
            now = next;
        }
    }
    if (!fresh) {
        now = old.live;
        voices_set(&now, down, (unsigned)count, wave);
    }
    CHECK(!memcmp(&now, &notes.now, sizeof now));
    return changed;
}

static void again(void)
{
    unsigned total = 0;
    for (unsigned tail = 0; tail < N; ++tail)
        for (unsigned missing = 0; missing <= N; ++missing) {
            unsigned end = 1;
            /* The DMA goes on once, at each moment. Then at many of them. */
            for (unsigned at = 0; at <= end + 12; ++at) {
                uint8_t down[VOICES];
                queue(tail, missing);
                int n;
                unsigned wave;
                voices_t same;
                do { /* Something new. repeated() has the other case. */
                    n = chord(down, 8);
                    wave = any(4);
                    same = notes.now;
                    voices_set(&same, down, (unsigned)n, wave);
                } while (!memcmp(&same, &notes.now, sizeof same));
                remember();
                move_count = at ? 1 : 0;
                moves[0] = at;
                if (at > end) {
                    move_count = 1 + any(10);
                    for (unsigned i = 0; i < move_count; ++i)
                        moves[i] = 1 + any(end);
                }
                CHECK(os_notes(down, n, (os_wave_t)wave));
                unsigned changed = verify(down, n, wave);
                if (!at) {
                    end = moments;
                    CHECK_EQ(changed, missing < N - 2 ? N - 2 - missing : 0);
                    /* The first one is the second after the one in transfer. */
                    CHECK(missing >= N - 2 || !touched[s3_tx_slot(changed)]);
                    CHECK(touched[s3_tx_slot(changed + 1)] || missing >= N - 2);
                }
                move_count = 0;
                ++total;
            }
        }
    printf("rendered again at %u places of the DMA\n", total);
}

/* Calls within one block: the end is as if only the last had come, except that a note that came and
 * went may fade. */
static void repeated(void)
{
    for (unsigned k = 0; k < 400; ++k) {
        uint8_t down[VOICES];
        int n = 0;
        queue(k % N, 0);
        remember();
        voices_t want[N + 1];
        memcpy(want, old.start, sizeof want);
        for (unsigned call = 0; call < 3; ++call) {
            n = chord(down, 8);
            unsigned wave = any(4);
            CHECK(os_notes(down, n, (os_wave_t)wave));
            voices_set(&want[N - 2], down, (unsigned)n, wave);
        }
        voices_t now = want[N - 2];
        for (unsigned back = N - 2; back; --back) {
            int16_t out[F];
            CHECK(!memcmp(&now, &notes.before[s3_tx_slot(back)], sizeof now));
            voices_fill(&now, out, F);
            CHECK(!memcmp(out, blocks[s3_tx_slot(back)], sizeof out));
        }
        CHECK(!memcmp(&now, &notes.now, sizeof now));
        /* The same notes again change nothing and cost nothing. */
        unsigned before = moments;
        CHECK(os_notes(down, n, (os_wave_t)notes.now.wave));
        CHECK_EQ(moments, before);
    }
}

/* Only notes and silence may change, and only behind the last block of something else. */
static void owners(void)
{
    for (unsigned foreign = 1; foreign <= N; ++foreign) {
        quiet();
        CHECK_EQ(s3_tx_again(), 0);
        CHECK(!s3_tx_rewrite(1, blocks[0]));
        CHECK(s3_tx_start());
        arrive();
        CHECK_EQ(s3_tx_again(), N - 2);
        for (unsigned i = 0; i < N; ++i) {
            int16_t *samples = NULL;
            dma_next();
            CHECK_EQ(s3_tx_take(&samples), 1);
            s3_tx_publish(i != N - foreign);
        }
        unsigned most = foreign - 1 < N - 2 ? foreign - 1 : N - 2;
        CHECK_EQ(s3_tx_again(), most);
        int16_t x[F] = {5};
        CHECK(!s3_tx_rewrite(0, x) && !s3_tx_rewrite(most + 1, x) && !s3_tx_rewrite(N, x));
        for (unsigned i = 0; i < N; ++i)
            CHECK_EQ(blocks[i][0], 0);
        if (most)
            CHECK(s3_tx_rewrite(most, x) && blocks[s3_tx_slot(most)][0] == 5);
    }
    quiet();
    CHECK(s3_rx_start());
    CHECK(!s3_tx_again() && !s3_tx_rewrite(1, blocks[1]));
    s3_rx_stop();
}

/* --- Through the speaker --- */

static uint32_t now;
bool s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    CHECK(started && address == ES_ADDRESS && count == 1);
    return codec_write(reg, *data, now);
}

bool s3_bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t count)
{
    CHECK(address == ES_ADDRESS && count == 1);
    return codec_read(reg, data, now);
}

/* A block of the DMA every 5.8 ms. */
static unsigned part, gaps;
static void pass(unsigned ms)
{
    while (ms--) {
        now++;
        part += 10;
        if (started && part >= 58) {
            part -= 58;
            gaps += !(ring[audio_model.tail].flags & OWNER);
            dma_next();
        }
    }
}

/* A turn of the scheduler every millisecond. */
static int run(unsigned ms, unsigned volume)
{
    int result = 0;
    while (ms--) {
        pass(1);
        bool was = started;
        if (!started)
            memset(near, 0, sizeof near);
        result = s3_speaker_step(now, volume);
        if (started && !was) {
            arrive();
            part = 0;
        }
    }
    return result;
}

/* Blocks the DMA plays from now on until one is not silent. */
static unsigned silent_blocks(unsigned most)
{
    unsigned from = heard_count;
    for (unsigned i = 0; i < most * 6; ++i) {
        run(1, 5);
        for (unsigned b = from; b < heard_count; ++b)
            for (unsigned k = 0; k < F; ++k)
                if (heard[b][k])
                    return b - from;
    }
    return most;
}

static void awake(void)
{
    quiet();
    CHECK(os_notes(NULL, 0, OS_SINE));
    CHECK(s3_speaker_pending() && !s3_notes_sound());
    run(160, 5);
    CHECK(started && codec.regs[ES_DAC_POWER] == 0);
    CHECK_EQ(codec.regs[ES_DAC_VOLUME], es8311_volume(5));
}

static void speaker_way(void)
{
    /* The first key when all is awake: the block in transfer and the next are the only two. */
    awake();
    run(3000, 5);
    CHECK(started);
    heard_count = 0;
    CHECK(os_notes((uint8_t[]){69}, 1, OS_SAW));
    CHECK(silent_blocks(20) <= 2);
    run(100, 5);
    CHECK(s3_notes_sound());
    /* And its end: 120 ms and what is in the queue. */
    CHECK(os_notes(NULL, 0, OS_SAW));
    run(140, 5);
    heard_count = 0;
    CHECK_EQ(silent_blocks(10), 10);
    CHECK(!s3_notes_sound() && s3_notes_open());

    /* A minute without a note, and the clock stops. The DAC stays, muted. A key starts it. */
    run(59000, 5);
    CHECK(started && s3_notes_open());
    CHECK_EQ(run(1200, 5), S3_SILENT);
    CHECK(!started && !s3_notes_open() && !s3_speaker_pending());
    CHECK_EQ(codec.regs[ES_DAC_POWER], 0);
    CHECK_EQ(codec.regs[ES_DAC_VOLUME], 0);
    heard_count = 0;
    codec.writes = codec.moves = 0;
    CHECK(os_notes((uint8_t[]){60, 64}, 2, OS_TRIANGLE));
    CHECK(s3_speaker_pending());
    CHECK(silent_blocks(20) <= 2);
    run(100, 5);
    CHECK(codec.regs[ES_DAC_POWER] == 0 && s3_notes_sound());
    CHECK_EQ(codec.moves, 0);

    /* A held note keeps it awake for longer than a minute. */
    run(70000, 5);
    CHECK(started && s3_notes_sound());

    /* No volume ends it, as it ends a tone. A call stays without effect until there is some. */
    CHECK_EQ(run(100, 0), S3_SILENT);
    CHECK(!started && !s3_notes_open());
    CHECK(os_notes((uint8_t[]){60}, 1, OS_SINE));
    CHECK_EQ(run(5, 0), S3_SILENT);
    CHECK(!started && !s3_speaker_pending());
    heard_count = 0;
    CHECK(os_notes((uint8_t[]){60}, 1, OS_SINE));
    CHECK(silent_blocks(20) <= 2);

    /* Leaving the app: the notes fade, and the codec sleeps a second later. */
    run(200, 5);
    s3_notes_close();
    CHECK(!s3_notes_open() && s3_notes_sound());
    run(150, 5);
    CHECK(!s3_notes_sound() && started);
    CHECK_EQ(run(1200, 5), S3_SILENT);
    CHECK(!started);
}

/* A key is followed by a picture, in which nothing else runs, and while a note sounds the next one
 * may follow at once: the speaker has one turn between two. What the DMA plays is still what it
 * would play if pictures took no time: each change is heard whole from the second block after the
 * one in transfer on. */
static void pictures(void)
{
    enum { CHANGES = 200 };
    static struct {
        unsigned from;
        int n;
        uint8_t down[VOICES], wave;
    } all[CHANGES];
    for (unsigned ms = 10; ms <= 45; ms += 5) {
        awake();
        run(100, 5);
        heard_count = gaps = 0;
        for (unsigned k = 0; k < CHANGES; ++k) {
            all[k].from = heard_count + 2;
            all[k].n = chord(all[k].down, k % 8 ? 3 : 8);
            all[k].wave = (uint8_t)any(4);
            CHECK(os_notes(all[k].down, all[k].n, (os_wave_t)all[k].wave));
            for (unsigned i = 1 + any(3); i; --i) {
                pass(ms);
                s3_speaker_step(now, 5);
            }
            if (any(2))
                run(any(20), 5);
        }
        run(100, 5);
        CHECK(started && !gaps && heard_count < 4000);
        voices_t s = {0};
        unsigned wrong = 0;
        for (unsigned b = 0, k = 0; b < heard_count; ++b) {
            int16_t want[F];
            for (; k < CHANGES && all[k].from <= b; ++k)
                voices_set(&s, all[k].down, (unsigned)all[k].n, all[k].wave);
            voices_fill(&s, want, F);
            wrong += memcmp(want, heard[b], sizeof want) != 0;
        }
        if (wrong || gaps)
            printf("pictures of %u ms: %u of %u blocks wrong, %u gaps\n", ms, wrong, heard_count, gaps);
        CHECK_EQ(wrong, 0);
        s3_notes_close();
        run(1500, 5);
        CHECK(!started);
    }
}

/* Fills the state with rubbish, and says later whether anything has written to it. */
static void spoil(void)
{
    CHECK(!live && !open);
    memset(&notes, 0x5a, sizeof notes);
}

static bool spoilt(void)
{
    const uint8_t *p = (const uint8_t *)&notes;
    for (size_t i = 0; i < sizeof notes; ++i)
        if (p[i] != 0x5a)
            return false;
    return !live;
}

/* Without an app that has notes open nothing reads or writes the state, so that its memory may
 * serve something else. */
static void lifetime(void)
{
    static const uint8_t c[] = {36, 43, 48};
    quiet();
    spoil();
    os_tone(880, 100);
    run(300, 5);
    CHECK(started && spoilt());
    s3_notes_close();
    CHECK(spoilt());
    /* The first call finds blocks that it knows nothing of, and leaves them. */
    CHECK(os_notes(c, 3, OS_SINE));
    CHECK(live && !s3_tx_again());
    run(80, 5);
    CHECK_EQ(s3_tx_again(), N - 2);

    /* After the app the notes fade, and with the last one the state is free. Its queue plays on. */
    s3_notes_close();
    CHECK(live && !open);
    unsigned ms = 0;
    for (; live && ms < 1000; ++ms)
        run(1, 5);
    printf("the state is free %u ms after the app\n", ms);
    CHECK(ms > 60 && ms < 90); /* The fade is rendered ahead of what is heard. */
    spoil();
    heard_count = 0;
    run(30, 5);
    int last = heard[0][0];
    for (unsigned b = 0; b < heard_count; ++b, last = heard[b - 1][F - 1])
        CHECK(steepest(heard[b], F, last) < 400);
    CHECK(spoilt());
    /* Again before that queue has ended: no block of it changes, and there is no step. */
    CHECK(os_notes(c, 3, OS_SINE));
    CHECK_EQ(s3_tx_again(), 0);
    run(200, 5);
    for (unsigned b = 1; b < heard_count; ++b)
        CHECK(steepest(heard[b], F, heard[b - 1][F - 1]) < 400);
    CHECK(s3_notes_sound());

    /* Music ends the notes, and then the state is free, too. */
    playing = ready = true;
    run(10, 5);
    spoil();
    run(100, 5);
    CHECK(spoilt());
    playing = ready = false;
    CHECK(os_notes(c, 3, OS_SINE));
    CHECK_EQ(run(100, 0), S3_SILENT);
    spoil();
    CHECK(!s3_speaker_pending());

    /* A note that is let go before the speaker had a turn leaves nothing behind. */
    CHECK(os_notes(c, 3, OS_SINE));
    s3_notes_close();
    spoil();
    CHECK(!s3_speaker_pending());
}

static void others(void)
{
    static const uint8_t c[] = {60, 64, 67};
    /* A tone goes over the notes. Its blocks stay, and the next note waits for them, once. */
    awake();
    CHECK(os_notes(c, 3, OS_SINE));
    run(300, 5);
    os_tone(880, 100);
    run(80, 5);
    CHECK_EQ(s3_tx_again(), 0);
    remember();
    CHECK(os_notes(c, 2, OS_SINE));
    CHECK(!memcmp(old.samples, blocks, sizeof blocks));
    run(400, 5);
    CHECK_EQ(s3_tx_again(), N - 2); /* The ducking has gone back as well. */
    s3_notes_close();
    run(1500, 5);
    CHECK(!started);
    /* A tone alone, then notes. */
    awake();
    os_tone(880, 30);
    run(100, 5);
    CHECK_EQ(s3_tx_again(), N - 2);

    /* The notes end under a tone, and that ends in silence. The next note is not late. */
    CHECK(os_notes(c, 3, OS_SINE));
    run(100, 5);
    os_tone(880, 400);
    run(50, 5);
    CHECK(os_notes(NULL, 0, OS_SINE));
    run(700, 5);
    CHECK(!s3_notes_sound() && s3_notes_open());
    CHECK(os_notes(c, 3, OS_SINE));
    run(30, 5);
    CHECK_EQ(s3_tx_again(), N - 2);

    /* Music starts: the notes end within a block of the first change, and no block has both. */
    CHECK(os_notes(c, 3, OS_TRIANGLE));
    run(300, 5);
    playing = true;
    heard_count = 0;
    run(1, 5);
    CHECK(!s3_notes_open());
    ready = true;
    CHECK(!os_notes(c, 3, OS_TRIANGLE));
    run(200, 5);
    int last = heard[0][0], notes_end = -1, music_from = -1;
    for (unsigned b = 0; b < heard_count; ++b) {
        CHECK(steepest(heard[b], F, last) < 3000);
        last = heard[b][F - 1];
        if (heard[b][0] == 11 && music_from < 0)
            music_from = (int)b;
        for (unsigned i = 0; i < F && music_from < 0; ++i)
            if (heard[b][i])
                notes_end = (int)b;
    }
    CHECK(notes_end >= 0 && notes_end <= 3 && music_from > notes_end);
    CHECK_EQ(heard[heard_count - 1][100], 11);
    CHECK_EQ(s3_tx_again(), 0); /* Its blocks are never changed. */
    ready = false;
    run(300, 5);
    CHECK(!os_notes(c, 3, OS_TRIANGLE)); /* Still pending. */
    playing = false;
    CHECK(os_notes(c, 3, OS_TRIANGLE));
    recording = true;
    CHECK(!os_notes(c, 3, OS_TRIANGLE));
    recording = false;
    memo.state = VOICE_RECORDING;
    CHECK(!os_notes(c, 3, OS_TRIANGLE));
    memo.state = VOICE_CLOSED;
    s3_notes_close();
    run(2000, 5);
    CHECK(!started);
}

static void broken(void)
{
    /* The DMA has run through the whole queue. */
    awake();
    CHECK(os_notes((uint8_t[]){50}, 1, OS_SAW));
    run(100, 5);
    for (unsigned i = 0; i < 2 * N; ++i)
        dma_next();
    CHECK_EQ(s3_tx_again(), 0);
    CHECK(os_notes((uint8_t[]){50, 57}, 2, OS_SAW));
    CHECK(voices_sound(&notes.now));
    retire(); /* It stops at a block it does not own. */
    CHECK_EQ(run(100, 5), S3_SILENT);
    CHECK(!started && !s3_notes_open());
    audio_model.dma[0x68 / 4] = 0;
    /* The next call starts all of it again. A codec that does not answer ends it. */
    heard_count = 0;
    CHECK(os_notes((uint8_t[]){50}, 1, OS_SAW));
    CHECK(silent_blocks(20) <= 2);
    s3_notes_close();
    run(1500, 5);
    CHECK(!started);
    codec.writes = codec.moves = 0;
    codec.nack = 4;
    CHECK(os_notes((uint8_t[]){50}, 1, OS_SAW));
    CHECK_EQ(run(700, 5), S3_SILENT);
    CHECK(!started && !s3_speaker_pending());
    CHECK(codec.regs[ES_POWER] == ES_POWER_OFF);
    codec_reset();
}

static void arguments(void)
{
    quiet();
    static const uint8_t nine[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9}, twice[] = {60, 61, 60},
                         high[] = {128};
    CHECK(!os_notes(nine, 9, OS_SINE));
    CHECK(!os_notes(nine, -1, OS_SINE));
    CHECK(!os_notes(NULL, 1, OS_SINE));
    CHECK(!os_notes(twice, 3, OS_SINE));
    CHECK(!os_notes(high, 1, OS_SINE));
    CHECK(!os_notes(nine, 1, (os_wave_t)4));
    CHECK(!os_notes(nine, 1, (os_wave_t)-1));
    CHECK(!s3_speaker_pending());
    CHECK(os_notes(nine, 8, OS_SAW) && os_notes((uint8_t[]){127, 0}, 2, OS_SINE));
}

/* An hour of nothing but keys, five minutes of the DMA: no gap, no clip, no click, and silence at
 * the end. */
static void soak(void)
{
    awake();
    int last = 0;
    for (unsigned k = 0; k < 6000; ++k) {
        uint8_t down[VOICES];
        int n = (int)any(9);
        for (int i = 0; i < n; ++i)
            down[i] = (uint8_t)(24 + i * 2 + any(2));
        CHECK(os_notes(down, n, (os_wave_t)any(2)));
        run(1 + any(k % 50 ? 12 : 45), 5); /* Now and then a picture that takes long. */
        for (unsigned b = 0; b < heard_count; ++b) {
            CHECK(steepest(heard[b], F, last) < 400);
            last = heard[b][F - 1];
        }
        heard_count = 0;
        CHECK(started && s3_notes_open());
    }
    s3_notes_close();
    CHECK_EQ(run(2000, 5), S3_SILENT);
    CHECK(!started);
}

int main(void)
{
    pitch();
    envelope();
    loud();
    spectrum();
    clicks();
    choice();
    again();
    repeated();
    owners();
    arguments();
    speaker_way();
    pictures();
    lifetime();
    others();
    broken();
    soak();
    printf("a state has %zu bytes, all of notes.c %zu\n", sizeof(voices_t), sizeof notes);
    TEST_END();
}
