/* The MP3 decoder: the files in tests/data/mp3, damaged input, seeking, its filters against slow
 * versions written from ISO/IEC 11172-3, and random input. `test_mp3 N` runs N rounds of the
 * last. */
#include "audio/mp3.h"

#include <math.h>
#include <string.h>

#include "../components/audio/src/mp3_internal.h"
#include "test.h"

#define PI 3.14159265358979323846

/* Most files are LAME encodings of one test sound of 0.5 s: a sweep panned from left to right,
 * clicks, noise, silence and a clipped square wave. The random ones hold frames of random values
 * with what LAME never writes: intensity stereo, mixed blocks and every Huffman table. The sums are
 * of our output. Outside the repository it was never more than 1 from the mean of the two channels
 * of mpg123 in floating point, rounded and cut once. For the random files of MPEG-2, whose
 * intensity stereo mpg123 reads otherwise, it was never more than 1 from the mean of the two
 * channels this decoder gave before it gave one. */
typedef struct {
    const char *name;
    uint32_t rate, samples, sum;
} expect_t;

static const expect_t files[] = {
    {"cbr128", 44100, 22050, 0x2ac0f7f8},    {"vbr48", 48000, 24000, 0x01372520},
    {"mono32crc", 32000, 16000, 0x152db5f2}, {"s320", 44100, 22050, 0xa38a55b0},
    {"short96", 32000, 16000, 0x515a5fa5},   {"lsf22", 22050, 12672, 0x56ec453f},
    {"lsf16", 16000, 9216, 0x46675789},      {"lsf24vbr", 24000, 12000, 0x5e117d06},
    {"m25_11", 11025, 6912, 0x01f1ccf7},     {"m25_8", 8000, 5184, 0xabcb04cb},
    {"random1", 44100, 13824, 0x55149515},   {"random2", 22050, 9216, 0x1254ad15},
    {"random25", 11025, 6912, 0x6a8514cb},
};
#define FILES (sizeof files / sizeof *files)

typedef struct {
    uint32_t samples, sum;
} result_t;

/* Where a frame starts in the file, and its first sample in the output. */
typedef struct {
    uint32_t at, sample;
} mark_t;

static uint8_t data[64 << 10], work[96 << 10], all[160 << 10];
static int16_t pcm[MP3_MAX_SAMPLES], full[24000], part[24000];
static mp3_t m;

static uint32_t random32(uint32_t *seed)
{
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return *seed;
}

static size_t load(const char *name, uint8_t *to, size_t room)
{
    char path[64];
    snprintf(path, sizeof path, "tests/data/mp3/%s.mp3", name);
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (!f)
        return 0;
    size_t n = fread(to, 1, room, f);
    fclose(f);
    return n;
}

/* FNV-1a over the samples, low byte first. */
static uint32_t hash(uint32_t h, const int16_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        h = (h ^ (uint8_t)s[i]) * 16777619u;
        h = (h ^ (uint8_t)((uint16_t)s[i] >> 8)) * 16777619u;
    }
    return h;
}

/* Decodes `in` from `pos` to its end, `window` bytes at a time, or a varying number from
 * MP3_MIN_INPUT up for 0. Keeps up to 24000 samples in `out`. */
static result_t decode(const uint8_t *in, size_t n, size_t pos, size_t window, int16_t *out)
{
    result_t r = {0, 2166136261u};
    uint32_t seed = 7;
    for (size_t calls = 0;; calls++) {
        size_t size = window ? window : MP3_MIN_INPUT + random32(&seed) % 3000, used;
        size = size < n - pos ? size : n - pos;
        bool end = size == n - pos;
        int got = mp3_decode(&m, in + pos, size, end, pcm, &used);
        CHECK(got >= 0 && got <= MP3_MAX_SAMPLES);
        if ((!got && !used) || calls > n) {
            CHECK(end && calls <= n);
            return r;
        }
        r.sum = hash(r.sum, pcm, (size_t)got);
        if (out && r.samples + (uint32_t)got <= 24000)
            memcpy(out + r.samples, pcm, (size_t)got * sizeof *pcm);
        r.samples += (uint32_t)got;
        pos = n - pos > used ? pos + used : n;
    }
}

static result_t decode_new(const uint8_t *in, size_t n, size_t window, int16_t *out)
{
    mp3_init(&m);
    return decode(in, n, 0, window, out);
}

static int frames_of(const uint8_t *in, size_t n, mark_t *marks, int room)
{
    mp3_init(&m);
    size_t pos = 0, used;
    uint32_t sample = 0;
    int k = 0;
    for (int got; k < room && pos < n; k++, sample += (uint32_t)got, pos += used) {
        got = mp3_decode(&m, in + pos, n - pos, true, pcm, &used);
        marks[k] = (mark_t){(uint32_t)pos, sample};
    }
    return k;
}

static void test_files(void)
{
    for (size_t i = 0; i < FILES; i++) {
        const expect_t *e = &files[i];
        size_t n = load(e->name, data, sizeof data);
        result_t whole = decode_new(data, n, n, NULL);
        CHECK_EQ(m.rate, e->rate);
        CHECK_EQ(whole.samples, e->samples);
        CHECK_EQ(whole.sum, e->sum);
        /* The same in the smallest windows and in windows of every size. */
        result_t small = decode_new(data, n, MP3_MIN_INPUT, NULL);
        result_t varied = decode_new(data, n, 0, NULL);
        CHECK(small.sum == whole.sum && small.samples == whole.samples);
        CHECK(varied.sum == whole.sum && varied.samples == whole.samples);
    }
}

static void junk(uint8_t *p, size_t n, uint32_t *seed)
{
    for (size_t i = 0; i < n; i++) {
        uint32_t r = random32(seed);
        p[i] = r & 1 ? 0xff : (uint8_t)(r >> 8);
    }
}

static void test_damage(void)
{
    size_t n = load("cbr128", data, sizeof data);
    result_t whole = decode_new(data, n, n, full), r;
    mark_t marks[32];
    int frames = frames_of(data, n, marks, 32), k = frames / 2;
    uint32_t seed = 1, at = marks[k].at, from = marks[k].sample;
    size_t before = from * sizeof *full;

    /* An ID3v2 tag in front, with and without a footer, its body full of false syncs. */
    for (int footer = 0; footer < 2; footer++) {
        size_t tag = 310 + 10 * (size_t)footer;
        memcpy(work, "ID3\4\0", 5);
        work[5] = footer ? 0x10 : 0;
        memcpy(work + 6, "\0\0\2\54", 4); /* 300 in 7 bits a byte. */
        memset(work + 10, 0xff, tag - 10);
        memcpy(work + tag, data, n);
        r = decode_new(work, tag + n, 0, NULL);
        CHECK(r.sum == whole.sum && r.samples == whole.samples);
    }

    /* Junk in front. */
    junk(work, 3000, &seed);
    memcpy(work + 3000, data, n);
    r = decode_new(work, 3000 + n, 0, NULL);
    CHECK(r.sum == whole.sum && r.samples == whole.samples);

    /* Junk between two frames: no frame is lost, and those before are as they were. */
    memcpy(work, data, at);
    junk(work + at, 700, &seed);
    memcpy(work + at + 700, data + at, n - at);
    r = decode_new(work, n + 700, 0, part);
    CHECK_EQ(r.samples, whole.samples);
    CHECK(!memcmp(part, full, before));

    /* A broken frame, with big_values beyond 288, is silence for its length. */
    memcpy(work, data, n);
    work[at + 8] = 0xff;
    work[at + 9] |= 0x80;
    r = decode_new(work, n, 0, part);
    CHECK_EQ(r.samples, whole.samples);
    CHECK(!memcmp(part, full, before));
    for (uint32_t i = from; i < marks[k + 1].sample; i++)
        CHECK_EQ(part[i], 0);

    /* A file cut anywhere gives the frames before the cut. */
    for (size_t cut = 1; cut < n; cut += 37) {
        int last = 0;
        while (last < frames && (last + 1 < frames ? marks[last + 1].at : n) <= cut)
            last++;
        r = decode_new(data, cut, 0, part);
        CHECK_EQ(r.samples, last < frames ? marks[last].sample : whole.samples);
        CHECK(!memcmp(part, full, r.samples * sizeof *part));
    }

    /* A change of rate and of stream: two files back to back give both. The second keeps its delay
     * and padding, and its Info frame is one of silence. */
    size_t n2 = load("mono32crc", work + n, sizeof work - n);
    memcpy(work, data, n);
    r = decode_new(work, n + n2, 0, NULL);
    CHECK_EQ(m.rate, 32000);
    CHECK_EQ(r.samples, whole.samples + 16 * 1152);
}

/* Seeks in a decoder that has given its first samples, then decodes the rest. */
static result_t seek(size_t n, uint32_t sample)
{
    mp3_init(&m);
    size_t pos = 0, used;
    while (pos < n && !mp3_decode(&m, data + pos, n - pos, true, pcm, &used))
        pos += used;
    size_t at = mp3_seek(&m, sample);
    return decode(data, n, at < n ? at : n, 0, part);
}

/* At a constant bit rate the seek is exact. With the table of a variable one, the decoder may land
 * a frame early or late. Two frames on, the output is the same as without the seek. */
static void test_seek(void)
{
    static const char *names[] = {"cbr128", "s320", "lsf22", "vbr48"};
    for (int i = 0; i < 4; i++) {
        size_t n = load(names[i], data, sizeof data);
        result_t whole = decode_new(data, n, n, full);
        uint32_t step = m.rate < 32000 ? 576 : 1152, skip = 2 * step;
        uint32_t targets[] = {0, 1, 3000, 7777, whole.samples / 2, whole.samples - 3 * step};
        for (int t = 0; t < (i < 3 ? 6 : 5); t++) {
            uint32_t x = targets[t];
            result_t r = seek(n, x);
            int lag = 99;
            for (int d = -1; d <= 1; d++) {
                uint32_t a = x + skip + (uint32_t)d * step;
                if (a + 500 <= whole.samples && skip + 500 <= r.samples &&
                    !memcmp(part + skip, full + a, 500 * sizeof *part))
                    lag = d;
            }
            if (i < 3) {
                CHECK_EQ(r.samples, whole.samples - x);
                CHECK_EQ(lag, 0);
            } else {
                CHECK(lag != 99);
            }
        }
    }
}

/* A seek table that falls, and one without the length it refers to, still give a place in the
 * file. */
static void test_seek_tables(void)
{
    size_t n = load("vbr48", data, sizeof data);
    decode_new(data, n, n, NULL);
    for (int i = 0; i < 100; i++)
        m.info.toc[i] = (uint8_t)(255 - 2 * i);
    for (uint32_t x = 0; x < 24000; x += 100) {
        mp3_t copy = m;
        uint32_t at = mp3_seek(&copy, x);
        CHECK(at >= m.audio && at <= m.audio + m.info.bytes);
    }
    m.info.bytes = 0;
    CHECK(mp3_seek(&m, 12000) > n / 4);
}

/* The alias reduction of ISO/IEC 11172-3 table B.9. */
static const double ci[8] = {-0.6, -0.535, -0.33, -0.185, -0.095, -0.041, -0.0142, -0.0037};

static double window(int type, int i)
{
    double s = sin(PI / 36 * (i + 0.5));
    if (type == 1)
        return i < 18 ? s : i < 24 ? 1 : i < 30 ? sin(PI / 12 * (i - 17.5)) : 0;
    if (type == 3)
        return i < 6 ? 0 : i < 12 ? sin(PI / 12 * (i - 5.5)) : i < 18 ? 1 : s;
    return s;
}

/* The IMDCT of ISO/IEC 11172-3 2.4.3.4.10.2 straight from its formula, with the windows of block
 * types 0, 1, 2 and 3, over a few granules so that the overlap counts. */
static void test_imdct(void)
{
    uint32_t seed = 3;
    for (int type = 0; type < 4; type++) {
        int32_t x[18], overlap[18] = {0};
        double prev[18] = {0}, worst = 0;
        for (int round = 0; round < 40; round++) {
            double in[18], y[36] = {0};
            for (int k = 0; k < 18; k++) {
                x[k] = (int32_t)random32(&seed) >> 6; /* Within 1.0 in Q25. */
                in[k] = x[k] / 33554432.0;
            }
            if (type == 2) {
                for (int w = 0; w < 3; w++) {
                    for (int i = 0; i < 12; i++) {
                        double s = 0;
                        for (int k = 0; k < 6; k++)
                            s += in[3 * k + w] * cos(PI / 24 * (2 * i + 7) * (2 * k + 1));
                        y[6 + 6 * w + i] += s * sin(PI / 12 * (i + 0.5));
                    }
                }
                mp3_imdct12(x, overlap);
            } else {
                for (int i = 0; i < 36; i++) {
                    double s = 0;
                    for (int k = 0; k < 18; k++)
                        s += in[k] * cos(PI / 72 * (2 * i + 19) * (2 * k + 1));
                    y[i] = s * window(type, i);
                }
                mp3_imdct36(x, overlap, mp3_imdct_window + 36 * (type == 3 ? 2 : type));
            }
            for (int i = 0; i < 18; i++) {
                worst = fmax(worst, fabs(x[i] / 8388608.0 - y[i] - prev[i]));
                prev[i] = y[18 + i];
            }
        }
        CHECK(worst < 1e-6);
    }
}

/* The window D of ISO/IEC 11172-3 annex B, all 512 values, from the 264 of the table. */
static void window_d(double *d)
{
    for (int j = 0; j < 16; j++) {
        for (int i = 0; i < 8; i++) {
            d[64 * i + j] = mp3_window_d[16 * j + i] / 1073741824.0;
            d[64 * i + 32 + j] = mp3_window_d[16 * j + 8 + i] / 1073741824.0;
        }
    }
    for (int i = 0; i < 8; i++)
        d[64 * i + 48] = mp3_window_d[256 + i] / 1073741824.0;
    for (int i = 1; i < 512; i++)
        if ((i % 64 > 15 && i % 64 < 32) || i % 64 > 48)
            d[i] = -d[512 - i];
}

/* The synthesis of ISO/IEC 11172-3 annex A, figure A.2: a 64-row matrix into V, then the window D.
 * D is rebuilt from the table, so this checks how the fast code arranges the work. The values of
 * D were checked against the output of other decoders. */
static void test_synthesis(void)
{
    static int32_t v[32 * MP3_SLOTS], x[576];
    static double d[512], big[1024];
    window_d(d);

    uint32_t seed = 5;
    int slot = MP3_SLOTS - 15;
    double error = 0, worst = 0;
    for (int t = 0; t < 60; t++) {
        if (!slot) {
            for (int k = 0; k < 32; k++)
                memmove(v + k * MP3_SLOTS + MP3_SLOTS - 15, v + k * MP3_SLOTS, 15 * sizeof *v);
            slot = MP3_SLOTS - 15;
        }
        slot--;
        double s[32];
        for (int k = 0; k < 32; k++) {
            x[18 * k] = (int32_t)random32(&seed) >> 12; /* Within 1 / 16 in Q23. */
            s[k] = x[18 * k] / 8388608.0;
        }
        int16_t out[32];
        mp3_dct32(v, slot, x);
        mp3_window(out, v, slot);

        memmove(big + 64, big, 960 * sizeof *big);
        for (int i = 0; i < 64; i++) {
            big[i] = 0;
            for (int k = 0; k < 32; k++)
                big[i] += cos((16 + i) * (2 * k + 1) * PI / 64) * s[k];
        }
        for (int j = 0; j < 32; j++) {
            double sum = 0;
            for (int i = 0; i < 8; i++)
                sum +=
                    d[64 * i + j] * big[128 * i + j] + d[64 * i + 32 + j] * big[128 * i + 96 + j];
            double e = out[j] - sum * 32768;
            error += e * e;
            worst = fmax(worst, fabs(e));
        }
    }
    CHECK(sqrt(error / (60 * 32)) < 0.3);
    CHECK(worst < 0.75);
}

/* Lee's algorithm in loops over two arrays, as it was first written. */
static void lee(int32_t *a)
{
    int32_t b[32];
    const int32_t *k = mp3_dct32_k;
    for (int n = 32; n > 1; k += n / 2, n /= 2) {
        for (int o = 0; o < 32; o += n) {
            for (int i = 0; i < n / 2; i++) {
                int32_t p = a[o + i], q = a[o + n - 1 - i];
                b[o + i] = p + q;
                b[o + n / 2 + i] = (int32_t)((int64_t)(p - q) * k[i] >> 27);
            }
        }
        memcpy(a, b, sizeof b);
    }
    for (int n = 4; n <= 32; n *= 2) {
        for (int o = 0; o < 32; o += n) {
            for (int i = 0; i < n / 2 - 1; i++) {
                b[o + 2 * i] = a[o + i];
                b[o + 2 * i + 1] = a[o + n / 2 + i] + a[o + n / 2 + i + 1];
            }
            b[o + n - 2] = a[o + n / 2 - 1];
            b[o + n - 1] = a[o + n - 1];
        }
        memcpy(a, b, sizeof b);
    }
}

/* The straight code of the DCT against the loops, to the bit, and against the formula, V[i] the sum
 * over k of cos(i (2k + 1) pi / 64) X[k], in floating point. Inputs anywhere, within the cut, at
 * its limits with random or alternating signs, and one alone, at every slot. */
static void test_dct(void)
{
    static int32_t v[32 * MP3_SLOTS], x[576];
    static double c[32][32];
    for (int i = 0; i < 32; i++)
        for (int k = 0; k < 32; k++)
            c[i][k] = cos(i * (2 * k + 1) * PI / 64);

    uint32_t seed = 13;
    int differ = 0;
    double worst = 0;
    for (int round = 0; round < 20000; round++) {
        int slot = round % MP3_SLOTS, kind = round / MP3_SLOTS % 5;
        int32_t a[32];
        for (int k = 0; k < 32; k++) {
            int32_t r = (int32_t)random32(&seed), limit = r < 0 ? -(4 << 23) : 4 << 23;
            x[18 * k] = kind == 0   ? r
                        : kind == 1 ? r >> 6
                        : kind == 2 ? limit
                        : kind == 3 ? (k & 1 ? -(4 << 23) : 4 << 23)
                                    : (k == round % 32 ? r : 0);
            a[k] = x[18 * k] < -(4 << 23) ? -(4 << 23) : x[18 * k] > 4 << 23 ? 4 << 23 : x[18 * k];
        }
        mp3_dct32(v, slot, x);
        int32_t want[32];
        memcpy(want, a, sizeof a);
        lee(want);
        for (int i = 0; i < 32; i++) {
            double sum = 0;
            for (int k = 0; k < 32; k++)
                sum += c[i][k] * a[k];
            differ += v[i * MP3_SLOTS + slot] != want[i];
            worst = fmax(worst, fabs(v[i * MP3_SLOTS + slot] - sum));
        }
    }
    CHECK_EQ(differ, 0);
    CHECK(worst < 32); /* Steps of Q23. It was 22.4. */
}

/* The window one tap after the other, the order the sums were first written in. */
static void slow_window(int16_t *out, const int32_t *v, int slot)
{
    const int32_t *d = mp3_window_d;
    for (int j = 0; j <= 16; j++, d += 16) {
        int64_t a = 0, b = 0;
        for (int i = 0; i < 8; i++) {
            int32_t o = v[(16 - j) * MP3_SLOTS + slot + 2 * i + 1];
            if (j == 16) {
                a -= mp3_mulsh(d[i], o);
                continue;
            }
            int32_t e = v[(16 + j) * MP3_SLOTS + slot + 2 * i];
            a += mp3_mulsh(d[i], e) - mp3_mulsh(d[8 + i], o);
            b += mp3_mulsh(d[15 - i], e) + mp3_mulsh(d[7 - i], o);
        }
        int n = j == 16 ? -8 : 0;
        a = (a + n / 2 + 32) >> 6;
        b = (b + 8 + 32) >> 6;
        out[j] = (int16_t)(a < -32768 ? -32768 : a > 32767 ? 32767 : a);
        if (j && j < 16)
            out[32 - j] = (int16_t)(b < -32768 ? -32768 : b > 32767 ? 32767 : b);
    }
}

/* The window against the slow one, to the bit, on values up to 2^28, many of which saturate. */
static void test_window(void)
{
    static int32_t v[32 * MP3_SLOTS];
    uint32_t seed = 17;
    int differ = 0;
    for (int round = 0; round < 4000; round++) {
        int shift = 3 + round % 16;
        for (int i = 0; i < 32 * MP3_SLOTS; i++)
            v[i] = round % 50 ? (int32_t)random32(&seed) >> shift
                              : (i & 1 ? -(1 << 28) : (1 << 28) - 1);
        for (int slot = 0; slot <= MP3_SLOTS - 16; slot++) {
            int16_t got[32], want[32];
            mp3_window(got, v, slot);
            slow_window(want, v, slot);
            differ += memcmp(got, want, sizeof got) != 0;
        }
    }
    CHECK_EQ(differ, 0);
}

/* Stereo frames built here, against a slow decoder that takes each channel through the formulas of
 * ISO/IEC 11172-3 and then averages them. The frames are MPEG-1 at 44.1 kHz and 256 kbit/s, left
 * and right or middle and side, and each granule of each channel has its own kind of block and its
 * own highest line. Values are -1, 0 and 1 in the count1 region of table B, so their spectrum is
 * plain to compute. That reaches the three ways the decoder takes: the middle channel alone, the
 * average of the spectra, and two IMDCTs. Every fourth frame is mono, as both channels alike, so
 * that the filter banks carry over a change between mono and stereo. */
enum { BUILT = 16, BUILT_SIZE = 835, GAIN = 186 };

typedef struct {
    uint8_t *p;
    size_t at;
} put_t;

static void put(put_t *b, uint32_t v, int n)
{
    for (; n--; b->at++)
        if (v >> n & 1)
            b->p[b->at >> 3] |= (uint8_t)(0x80 >> (b->at & 7));
}

/* Where value i of the bitstream goes in the spectrum: short bands at 44.1 kHz window by window,
 * the lines of a window three apart. A mixed block keeps the first 36 lines long. */
static int line_of(int i, int type, bool mixed)
{
    static const uint8_t width[13] = {4, 4, 4, 4, 6, 8, 10, 12, 14, 18, 22, 30, 56};
    if (type != 2 || (mixed && i < 36))
        return i;
    int start = mixed ? 12 : 0, sfb = mixed ? 3 : 0;
    for (i -= 3 * start; i >= 3 * width[sfb]; sfb++) {
        i -= 3 * width[sfb];
        start += width[sfb];
    }
    return 3 * (start + i % width[sfb]) + i / width[sfb];
}

typedef struct {
    double overlap[576], v[1024];
} slow_t;

/* One granule of one channel from its spectrum, added at `share` of full scale to `out`. */
static void slow_granule(slow_t *s, double *x, int type, bool mixed, const double *d, double share,
                         double *out)
{
    for (int sb = 1; sb <= (type != 2 ? 31 : mixed); sb++) {
        for (int i = 0; i < 8; i++) {
            double c = sqrt(1 + ci[i] * ci[i]), u = x[18 * sb - 1 - i], w = x[18 * sb + i];
            x[18 * sb - 1 - i] = (u - w * ci[i]) / c;
            x[18 * sb + i] = (w + u * ci[i]) / c;
        }
    }
    for (int sb = 0; sb < 32; sb++) {
        double y[36] = {0}, *in = x + 18 * sb;
        if (type == 2 && !(mixed && sb < 2)) {
            for (int w = 0; w < 3; w++) {
                for (int i = 0; i < 12; i++) {
                    double a = 0;
                    for (int k = 0; k < 6; k++)
                        a += in[3 * k + w] * cos(PI / 24 * (2 * i + 7) * (2 * k + 1));
                    y[6 + 6 * w + i] += a * sin(PI / 12 * (i + 0.5));
                }
            }
        } else {
            for (int i = 0; i < 36; i++) {
                double a = 0;
                for (int k = 0; k < 18; k++)
                    a += in[k] * cos(PI / 72 * (2 * i + 19) * (2 * k + 1));
                y[i] = a * window(mixed ? 0 : type, i);
            }
        }
        for (int i = 0; i < 18; i++) {
            in[i] = (sb & i & 1 ? -1 : 1) * (y[i] + s->overlap[18 * sb + i]);
            s->overlap[18 * sb + i] = y[18 + i];
        }
    }
    for (int t = 0; t < 18; t++) {
        memmove(s->v + 64, s->v, 960 * sizeof *s->v);
        for (int i = 0; i < 64; i++) {
            s->v[i] = 0;
            for (int k = 0; k < 32; k++)
                s->v[i] += cos((16 + i) * (2 * k + 1) * PI / 64) * x[18 * k + t];
        }
        for (int j = 0; j < 32; j++) {
            double sum = 0;
            for (int i = 0; i < 8; i++)
                sum +=
                    d[64 * i + j] * s->v[128 * i + j] + d[64 * i + 32 + j] * s->v[128 * i + 96 + j];
            out[32 * t + j] += sum * share;
        }
    }
}

/* Builds the frames into `work` and what they sound like into `want`. Counts the granules that
 * should take each way. */
static void build(double *want, int *ways)
{
    static slow_t slow[2];
    static double d[512];
    uint32_t seed = 13;
    window_d(d);
    memset(slow, 0, sizeof slow);
    memset(work, 0, BUILT * BUILT_SIZE);
    memset(want, 0, BUILT * 1152 * sizeof *want);
    for (int f = 0; f < BUILT; f++) {
        /* In frame 5 the side channel has scale factors of 2, half in bands 0 to 20, which
         * granule 1 takes over after granule 0 took the middle channel alone. */
        int channels = f % 4 == 2 ? 1 : 2;
        bool reuse = f == 5, ms = channels == 2 && (reuse || random32(&seed) & 1);
        uint8_t *p = work + f * BUILT_SIZE;
        put_t side = {p, 0}, body = {p + (channels == 2 ? 36 : 21), 0};
        put(&side, 0xfffbd0, 24); /* MPEG-1 Layer III, no CRC, 256 kbit/s, 44.1 kHz. */
        put(&side, channels == 1 ? 0xc0 : ms ? 0x60 : 0, 8);
        /* main_data_begin, private bits, scfsi. */
        put(&side, reuse ? 15 : 0, channels == 2 ? 20 : 18);
        for (int gr = 0; gr < 2; gr++) {
            static double x[2][576];
            int type[2], kind0 = 0;
            bool mixed[2];
            for (int ch = 0; ch < channels; ch++) {
                /* Half of the time the right channel has the blocks of the left. */
                int kind = ch && seed & 1 << 20 ? kind0 : (int)(random32(&seed) % 5);
                int top = (int[]){576, 200, 40, 0}[seed >> 8 & 3];
                bool scaled = reuse && ch;
                kind = reuse ? gr && !ch ? 2 : 0 : kind;
                kind0 = kind;
                type[ch] = kind == 4 ? 2 : kind;
                mixed[ch] = kind == 4;
                size_t from = body.at;
                for (int sfb = 0; scaled && !gr && sfb < 21; sfb++)
                    put(&body, 2, sfb < 11 ? 4 : 3);
                for (int i = 0; i < 576; i += 4) {
                    int v[4], flags = 0;
                    for (int j = 0; j < 4; j++) {
                        int line = line_of(i + j, type[ch], mixed[ch]);
                        uint32_t r = random32(&seed);
                        v[j] = line < top && r % 8 == 0 ? (r & 8 ? -1 : 1) : 0;
                        x[ch][line] =
                            v[j] * pow(2, (GAIN - 210) / 4.0) / (scaled && line < 418 ? 2 : 1);
                        flags |= (v[j] != 0) << (3 - j);
                    }
                    put(&body, (uint32_t)(15 - flags), 4);
                    for (int j = 0; j < 4; j++)
                        if (v[j])
                            put(&body, v[j] < 0, 1);
                }
                put(&side, (uint32_t)(body.at - from), 12);
                put(&side, GAIN, 9 + 8);        /* big_values 0, global_gain. */
                put(&side, scaled ? 15 : 0, 4); /* scalefac_compress: 4 and 3 bits. */
                if (type[ch])
                    put(&side, 1u << 22 | (uint32_t)type[ch] << 20 | mixed[ch] << 19, 23);
                else
                    put(&side, 0, 23);
                put(&side, 1, 3); /* Only count1table_select. */
            }
            for (int i = 0; ms && i < 576; i++) {
                double mid = x[0][i], sides = x[1][i];
                x[0][i] = (mid + sides) / sqrt(2);
                x[1][i] = (mid - sides) / sqrt(2);
            }
            if (channels == 1) {
                memcpy(x[1], x[0], sizeof x[1]);
                type[1] = type[0];
                mixed[1] = mixed[0];
            } else {
                bool same = type[0] == type[1] && mixed[0] == mixed[1];
                ways[same ? !ms : 2]++;
            }
            for (int ch = 0; ch < 2; ch++)
                slow_granule(&slow[ch], x[ch], type[ch], mixed[ch], d, 16384,
                             want + 1152 * f + 576 * gr);
        }
    }
}

static double slow_out[BUILT * 1152];

static void test_built(void)
{
    int ways[3] = {0, 0, 0};
    build(slow_out, ways);
    CHECK(ways[0] && ways[1] && ways[2]);
    for (size_t size = 0; size <= MP3_MIN_INPUT; size += MP3_MIN_INPUT) {
        result_t r = decode_new(work, BUILT * BUILT_SIZE, size, part);
        CHECK_EQ(r.samples, BUILT * 1152);
        double error = 0, worst = 0, loud = 0;
        for (int i = 0; i < BUILT * 1152; i++) {
            double e = part[i] - fmax(fmin(slow_out[i], 32767), -32768);
            error += e * e;
            worst = fmax(worst, fabs(e));
            loud = fmax(loud, fabs(slow_out[i]));
        }
        CHECK(loud > 3000 && loud < 30000);
        CHECK(sqrt(error / (BUILT * 1152)) < 0.3);
        CHECK(worst < 1);
    }
}

/* The tables that come from formulas. */
static void test_tables(void)
{
    for (int i = 0; i < 8; i++) {
        double c = sqrt(1 + ci[i] * ci[i]);
        CHECK(fabs(mp3_alias[2 * i] - 2147483648.0 / c) <= 1);
        CHECK(fabs(mp3_alias[2 * i + 1] - 2147483648.0 * ci[i] / c) <= 1);
    }
    for (int type = 0; type < 4; type++) {
        for (int i = 0; i < (type == 2 ? 12 : 36); i++) {
            double w = type == 2 ? sin(PI / 12 * (i + 0.5)) : window(type, i);
            int at = type == 2 ? 108 + i : 36 * (type == 3 ? 2 : type) + i;
            CHECK(fabs(mp3_imdct_window[at] - w * 1073741824.0) <= 1);
        }
    }
    for (int i = 0; i < 16; i++)
        CHECK(fabs(mp3_pow43_small[i] - pow(i, 4.0 / 3) * 33554432.0) <= 1);
    for (int i = 16; i <= 256; i++)
        CHECK(fabs(mp3_pow43[i - 16] - pow(i, 4.0 / 3) * 1048576.0) <= 1);
    for (int i = 0; i < 7; i++) {
        double t = i == 6 ? 1 : tan(i * PI / 12) / (1 + tan(i * PI / 12));
        CHECK(fabs(mp3_intensity[2 * i] - t * 1073741824.0) <= 1);
        CHECK(fabs(mp3_intensity[2 * i + 1] - (1 - t) * 1073741824.0) <= 1);
    }
    for (int rate = 0; rate < 9; rate++) {
        int sum = 0;
        for (int i = 0; i < 35; i++)
            sum += mp3_bands[rate][i];
        CHECK_EQ(sum, 576 + 192);
    }
}

/* Damaged files, the built frames and random bytes, in random windows: the decoder has to end each
 * and keep to its contract. Under the sanitizers, which catch the rest. */
static void test_fuzz(int rounds)
{
    enum { SOURCES = FILES + 1 };
    size_t start[SOURCES + 1] = {0};
    int ways[3] = {0, 0, 0};
    for (size_t i = 0; i < FILES; i++)
        start[i + 1] = start[i] + load(files[i].name, all + start[i], sizeof all - start[i]);
    build(slow_out, ways);
    memcpy(all + start[FILES], work, BUILT * BUILT_SIZE);
    start[SOURCES] = start[FILES] + BUILT * BUILT_SIZE;

    uint32_t seed = 11;
    for (int round = 0; round < rounds; round++) {
        /* A few frames from anywhere in a file, mostly from its start. */
        size_t f = random32(&seed) % SOURCES, n = start[f + 1] - start[f];
        size_t from = random32(&seed) % 2 ? 0 : random32(&seed) % (n / 2);
        n = n - from < 4000 ? n - from : 1500 + random32(&seed) % 2500;
        memcpy(work, all + start[f] + from, n);
        switch (random32(&seed) % 6) {
        case 0: /* Flipped bits. */
            for (uint32_t k = random32(&seed) % 64 + 1; k; k--)
                work[random32(&seed) % n] ^= (uint8_t)(1 << random32(&seed) % 8);
            break;
        case 1: { /* A run of junk. */
            size_t at = random32(&seed) % n, len = random32(&seed) % 600;
            junk(work + at, len < n - at ? len : n - at, &seed);
            break;
        }
        case 2: /* False headers. */
            for (uint32_t k = random32(&seed) % 32 + 1; k; k--) {
                size_t at = random32(&seed) % (n - 4);
                uint32_t h = random32(&seed) | 0xffe00000;
                for (int b = 0; b < 4; b++)
                    work[at + (size_t)b] = (uint8_t)(h >> (24 - 8 * b));
            }
            break;
        case 3: /* Cut. */
            n = random32(&seed) % n;
            break;
        case 4: { /* Part of another file in the middle. */
            size_t g = random32(&seed) % SOURCES, other = start[g + 1] - start[g];
            size_t at = random32(&seed) % n, len = random32(&seed) % other;
            memcpy(work + at, all + start[g] + random32(&seed) % (other - len), len);
            n = at + len > n ? at + len : n;
            break;
        }
        default: /* Nothing but junk. */
            n = random32(&seed) % 8000;
            junk(work, n, &seed);
        }
        decode_new(work, n, random32(&seed) % 2 ? 0 : MP3_MIN_INPUT, NULL);
        if (m.rate && random32(&seed) % 4 == 0) {
            size_t at = mp3_seek(&m, random32(&seed) % 40000);
            decode(work, n, at < n ? at : n, 0, NULL);
        }
    }
}

int main(int argc, char **argv)
{
    test_files();
    test_damage();
    test_seek();
    test_seek_tables();
    test_imdct();
    test_synthesis();
    test_dct();
    test_window();
    test_built();
    test_tables();
    test_fuzz(argc > 1 ? atoi(argv[1]) : 2000);
    TEST_END();
}
