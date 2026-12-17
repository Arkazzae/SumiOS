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
 * of our output. Outside the repository it was never more than 1 from the rounded output of mpg123,
 * or for the random files of a slow decoder in double precision. */
typedef struct {
    const char *name;
    uint32_t rate, channels, samples, sum;
} expect_t;

static const expect_t files[] = {
    {"cbr128", 44100, 2, 22050, 0x64660e37},    {"vbr48", 48000, 2, 24000, 0x16d388ba},
    {"mono32crc", 32000, 1, 16000, 0x152db5f2}, {"s320", 44100, 2, 22050, 0xbe67546e},
    {"short96", 32000, 2, 16000, 0xdfb72379},   {"lsf22", 22050, 2, 12672, 0x84d5ab4b},
    {"lsf16", 16000, 1, 9216, 0x46675789},      {"lsf24vbr", 24000, 2, 12000, 0x45110c63},
    {"m25_11", 11025, 2, 6912, 0x2e003ea8},     {"m25_8", 8000, 1, 5184, 0xabcb04cb},
    {"random1", 44100, 2, 13824, 0x7f610ed0},   {"random2", 22050, 2, 9216, 0x6bee7194},
    {"random25", 11025, 2, 6912, 0x7fc81d0b},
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
static int16_t pcm[2 * MP3_MAX_SAMPLES], full[2 * 24000], part[2 * 24000];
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
 * MP3_MIN_INPUT up for 0. Keeps up to 24000 samples per channel in `out`. */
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
        size_t values = (size_t)got * m.channels;
        r.sum = hash(r.sum, pcm, values);
        if (out && r.samples + (uint32_t)got <= 24000)
            memcpy(out + r.samples * m.channels, pcm, values * sizeof *pcm);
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
        CHECK_EQ(m.channels, e->channels);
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
    size_t before = from * 2 * sizeof *full;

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
    for (uint32_t i = 2 * from; i < 2 * marks[k + 1].sample; i++)
        CHECK_EQ(part[i], 0);

    /* A file cut anywhere gives the frames before the cut. */
    for (size_t cut = 1; cut < n; cut += 37) {
        int last = 0;
        while (last < frames && (last + 1 < frames ? marks[last + 1].at : n) <= cut)
            last++;
        r = decode_new(data, cut, 0, part);
        CHECK_EQ(r.samples, last < frames ? marks[last].sample : whole.samples);
        CHECK(!memcmp(part, full, r.samples * 2 * sizeof *part));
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
        uint32_t ch = m.channels, step = m.rate < 32000 ? 576 : 1152, skip = 2 * step;
        uint32_t targets[] = {0, 1, 3000, 7777, whole.samples / 2, whole.samples - 3 * step};
        for (int t = 0; t < (i < 3 ? 6 : 5); t++) {
            uint32_t x = targets[t];
            result_t r = seek(n, x);
            int lag = 99;
            for (int d = -1; d <= 1; d++) {
                uint32_t a = x + skip + (uint32_t)d * step;
                if (a + 500 <= whole.samples && skip + 500 <= r.samples &&
                    !memcmp(part + skip * ch, full + a * ch, 500 * ch * sizeof *part))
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

/* The synthesis of ISO/IEC 11172-3 annex A, figure A.2: a 64-row matrix into V, then the window D.
 * D is rebuilt from the table, so this checks how the fast code arranges the work. The values of
 * D were checked against the output of other decoders. */
static void test_synthesis(void)
{
    static int32_t v[32 * MP3_SLOTS], x[576];
    static double d[512], big[1024];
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
        mp3_window(out, 1, v, slot);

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

/* The tables that come from formulas. */
static void test_tables(void)
{
    static const double ci[8] = {-0.6, -0.535, -0.33, -0.185, -0.095, -0.041, -0.0142, -0.0037};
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

/* Damaged files and random bytes, in random windows: the decoder has to end each and keep to its
 * contract. Under the sanitizers, which catch the rest. */
static void test_fuzz(int rounds)
{
    size_t start[FILES + 1] = {0};
    for (size_t i = 0; i < FILES; i++)
        start[i + 1] = start[i] + load(files[i].name, all + start[i], sizeof all - start[i]);

    uint32_t seed = 11;
    for (int round = 0; round < rounds; round++) {
        /* A few frames from anywhere in a file, mostly from its start. */
        size_t f = random32(&seed) % FILES, n = start[f + 1] - start[f];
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
            size_t g = random32(&seed) % FILES, other = start[g + 1] - start[g];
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
    test_tables();
    test_fuzz(argc > 1 ? atoi(argv[1]) : 2000);
    TEST_END();
}
