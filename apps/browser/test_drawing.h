/* PNG files made here, as wide as the decoder takes them. The palette lies behind the row in the
 * same room (decode.h), so the widest row with a palette and the widest without one are what
 * counts. */
enum { MADE_H = 32, MADE_MOST = (PNG_ROW_MAX + 1) * MADE_H };
static uint8_t made_rows[MADE_MOST], made_png[MADE_MOST + 2048];

static uint8_t *chunk(uint8_t *out, const char *type, const uint8_t *data, size_t n)
{
    const uint8_t size[4] = {(uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n};
    memcpy(out, size, 4);
    memcpy(out + 4, type, 4);
    memmove(out + 8, data, n);
    memset(out + 8 + n, 0, 4); /* The browser does not look at the sums. */
    return out + 12 + n;
}

/* `w` by MADE_H pixels from rows that are all like `row`. Each has the next filter, and the first
 * takes from the row above it, which has to be empty. */
static size_t make_png(int w, int depth, int colour, const uint8_t *row, int bytes, int step,
                       const uint8_t *palette)
{
    static const uint8_t magic[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    const uint8_t head[13] = {0, 0,      (uint8_t)(w >> 8), (uint8_t)w,     0, 0,
                              0, MADE_H, (uint8_t)depth,    (uint8_t)colour};
    uint8_t *to = made_rows;
    for (int y = 0; y < MADE_H; y++) {
        int filter = (y + 2) % 5;
        *to++ = (uint8_t)filter;
        for (int x = 0; x < bytes; x++) {
            int left = x >= step ? row[x - step] : 0, up = y ? row[x] : 0;
            int corner = y && x >= step ? row[x - step] : 0;
            int a = abs(up - corner), b = abs(left - corner), c = abs(left + up - 2 * corner);
            int guess = filter == 1   ? left
                        : filter == 2 ? up
                        : filter == 3 ? (left + up) / 2
                        : filter == 4 ? (a <= b && a <= c ? left
                                         : b <= c         ? up
                                                          : corner)
                                      : 0;
            *to++ = (uint8_t)(row[x] - guess);
        }
    }
    memcpy(made_png, magic, 8);
    uint8_t *out = chunk(made_png + 8, "IHDR", head, sizeof head), *z = out + 8;
    if (palette)
        z = (out = chunk(out, "PLTE", palette, 768)) + 8;
    if (colour == 3) { /* Its second colour is clear. */
        static const uint8_t clear[2] = {255, 0};
        z = (out = chunk(out, "tRNS", clear, sizeof clear)) + 8;
    }
    /* Stored, not compressed. */
    *z++ = 0x78;
    *z++ = 1;
    for (const uint8_t *from = made_rows; from < to;) {
        size_t n = to - from < 65535 ? (size_t)(to - from) : 65535;
        const uint8_t block[5] = {from + n == to, (uint8_t)n, (uint8_t)(n >> 8), (uint8_t)~n,
                                  (uint8_t)(~n >> 8)};
        memcpy(z, block, 5);
        memcpy(z + 5, from, n);
        from += n;
        z += 5 + n;
    }
    out = chunk(out, "IDAT", out + 8, (size_t)(z - out - 8));
    return (size_t)(chunk(out, "IEND", out, 0) - made_png);
}

/* The pixels of the small picture. Returns its width, or 0. */
static int drawn(size_t size, int w, uint16_t out[LARGE_W])
{
    static drawing_t drawing;
    drawing_take_t take = {0};
    os_file_t *f = os_open("", OS_TEMP);
    bool fine = true;
    for (size_t at = 0, n; fine && at < size; at += n) {
        n = size - at < 777 ? size - at : 777;
        fine = drawing_take(&take, made_png + at, n, f);
    }
    picture_job_t job = {.in = f,
                         .out = f,
                         .size = take.size,
                         .to = take.size,
                         .paper = 0x1234,
                         .w = (uint8_t)w,
                         .h = LARGE_H};
    flow_t flow = fine && take.ended && drawing_start(&drawing, &job) ? GOES_ON : FAILED;
    while (flow == GOES_ON)
        flow = drawing_step(&drawing);
    fine = flow == ENDED && job.h == 1 && os_seek(f, job.to) &&
           os_read(f, out, job.w * sizeof *out) == job.w * sizeof *out;
    os_close(f);
    return fine ? job.w : 0;
}

static void drawings(void)
{
    uint8_t row[PNG_ROW_MAX], palette[256][3];
    uint16_t out[LARGE_W], want[256];
    /* Colours that the screen has exactly, all of them different. */
    for (int i = 0; i < 256; i++) {
        int r = i & 31, g = i * 5 & 63, b = i >> 3;
        palette[i][0] = (uint8_t)(r << 3 | r >> 2);
        palette[i][1] = (uint8_t)(g << 2 | g >> 4);
        palette[i][2] = (uint8_t)(b << 3 | b >> 2);
        want[i] = (uint16_t)(r << 11 | g << 5 | b);
    }
    /* A pixel of the screen for 32 of the picture, with every other colour and the last one. */
    for (int x = 0; x < PICTURE_MAX; x++)
        row[x] = (uint8_t)(x / 32 * 2 + 1);
    size_t size = make_png(PICTURE_MAX, 8, 3, row, PICTURE_MAX, 1, palette[0]);
    CHECK_EQ(drawn(size, 128, out), 128);
    for (int x = 0; x < 128; x++)
        CHECK_EQ(out[x], x ? want[2 * x + 1] : 0x1234);
    for (int x = 0; x < PICTURE_MAX / 2; x++)
        row[x] = (uint8_t)(x / 16 % 16 * 17);
    size = make_png(PICTURE_MAX, 4, 3, row, PICTURE_MAX / 2, 1, palette[0]);
    CHECK_EQ(drawn(size, 128, out), 128);
    for (int x = 0; x < 128; x++)
        CHECK_EQ(out[x], x % 16 == 1 ? 0x1234 : want[x % 16]);
    CHECK_EQ(
        drawn(make_png(PICTURE_MAX + 1, 1, 3, row, PICTURE_MAX / 8 + 1, 1, palette[0]), 128, out),
        0);
    /* A file in full colour may have a palette too, as a hint. None of it may show in the long row.
     */
    for (int x = 0; x < 1216; x++) {
        memcpy(row + 4 * x, palette[x / 32 * 6 + 3], 3);
        row[4 * x + 3] = 255;
    }
    size = make_png(1216, 8, 6, row, 1216 * 4, 4, palette[0]);
    CHECK_EQ(drawn(size, 38, out), 38);
    for (int x = 0; x < 38; x++)
        CHECK_EQ(out[x], want[6 * x + 3]);
    /* Broken files. What counts is that nothing goes past the row, which the sanitizers see. */
    unsigned seed = 1;
    for (int i = 0; i < 600; i++) {
        if (!(i % 2))
            size = make_png(i % 4 ? 1216 : PICTURE_MAX, 8, i % 4 ? 6 : 3, row,
                            i % 4 ? 4864 : PICTURE_MAX, i % 4 ? 4 : 1, palette[0]);
        for (int k = 0; k < 3; k++) {
            seed = seed * 1103515245 + 12345;
            made_png[8 + (seed >> 8) % (k ? 40 : 900)] = (uint8_t)(seed >> 24);
        }
        drawn(size, 128, out);
    }
}
