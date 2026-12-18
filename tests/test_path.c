#include <dirent.h>
#include <math.h>
#include <string.h>

#include "gfx/color.h"
#include "gfx/path.h"
#include "test.h"

#define PI 3.14159265358979323846

enum { W = 64, H = 56 };

/* ---- Outlines in the form of brand/icons: M, L, Q and Z with whole numbers. */

typedef struct {
    double x0, y0, x1, y1;
} seg_t;

typedef struct {
    uint8_t data[2048];
    seg_t seg[8192];
    int segs;
} outline_t;

/* Fills both the byte form for gfx_icon and fine lines for the reference, in units of 256. */
static bool parse(const char *d, outline_t *o)
{
    size_t n = 0, head = 0;
    double sx = 0, sy = 0, px = 0, py = 0;
    char op = 0;
    o->segs = 0;
    while (*d && *d != '"') {
        if (strchr("MLQZ", *d)) {
            op = *d++;
            if (op == 'Z') {
                if (px != sx || py != sy)
                    o->seg[o->segs++] = (seg_t){px, py, sx, sy};
                px = sx, py = sy;
            }
            continue;
        }
        if (*d == ' ' || *d == ',') {
            d++;
            continue;
        }
        int v[4], k = op == 'Q' ? 4 : 2;
        for (int i = 0; i < k; i++) {
            char *end;
            v[i] = (int)strtol(d, &end, 10);
            if (end == d || v[i] < 0 || v[i] > 255)
                return false;
            d = end;
            while (*d == ' ' || *d == ',')
                d++;
        }
        int code = op == 'M' ? GFX_PATH_MOVE : op == 'L' ? GFX_PATH_LINE : GFX_PATH_QUAD;
        if (op == 'M' || o->data[head] >> 6 != code || (o->data[head] & 63) == 63) {
            if (op == 'M' && (px != sx || py != sy))
                o->seg[o->segs++] = (seg_t){px, py, sx, sy};
            head = n;
            o->data[n++] = (uint8_t)(code << 6);
        }
        o->data[head]++;
        for (int i = 0; i < k; i++)
            o->data[n++] = (uint8_t)v[i];
        if (op == 'M') {
            sx = px = v[0], sy = py = v[1];
            op = 'L';
        } else if (op == 'L') {
            o->seg[o->segs++] = (seg_t){px, py, v[0], v[1]};
            px = v[0], py = v[1];
        } else {
            double lx = px, ly = py;
            for (int i = 1; i <= 64; i++) {
                double t = i / 64.0, a = (1 - t) * (1 - t), b = 2 * t * (1 - t), c = t * t;
                double x = a * px + b * v[0] + c * v[2], y = a * py + b * v[1] + c * v[3];
                o->seg[o->segs++] = (seg_t){lx, ly, x, y};
                lx = x, ly = y;
            }
            px = v[2], py = v[3];
        }
    }
    if (px != sx || py != sy)
        o->seg[o->segs++] = (seg_t){px, py, sx, sy};
    o->data[n] = 0;
    return n > 0;
}

/* Coverage from the summed winding, exact across and 64 samples down each pixel. */
static int reference(const seg_t *seg, int n, double scale, double ox, double oy, double *out)
{
    int most = 0;
    memset(out, 0, sizeof(double) * W * H);
    for (int row = 0; row < H * 64; row++) {
        double y = (row + 0.5) / 64;
        double xs[512];
        int dir[512], m = 0;
        for (int i = 0; i < n; i++) {
            double y0 = oy + seg[i].y0 * scale, y1 = oy + seg[i].y1 * scale;
            if ((y0 <= y) == (y1 <= y) || m == 512)
                continue;
            double x0 = ox + seg[i].x0 * scale, x1 = ox + seg[i].x1 * scale;
            xs[m] = x0 + (y - y0) * (x1 - x0) / (y1 - y0);
            dir[m++] = y1 > y0 ? 1 : -1;
        }
        for (int i = 1; i < m; i++)
            for (int j = i; j > 0 && xs[j - 1] > xs[j]; j--) {
                double t = xs[j];
                xs[j] = xs[j - 1], xs[j - 1] = t;
                int u = dir[j];
                dir[j] = dir[j - 1], dir[j - 1] = u;
            }
        int wind = 0;
        for (int i = 0; i + 1 < m; i++) {
            wind += dir[i];
            most = abs(wind) > most ? abs(wind) : most;
            if (!wind)
                continue;
            for (int c = (int)fmax(0, floor(xs[i])); c < W && c < xs[i + 1]; c++)
                out[row / 64 * W + c] += fmax(0, fmin(c + 1, xs[i + 1]) - fmax(c, xs[i])) / 64;
        }
    }
    return most;
}

typedef struct {
    double mean, worst;
} miss_t;

/* Pixels are compared as the panel shows them: through the blend, in the 6 bits of green, here
 * turned back to 0 to 255. */
static double shown(double coverage)
{
    unsigned t = (unsigned)lround(fmin(fmax(coverage, 0), 1) * 255);
    return (gfx_mix565(0, 0xffff, (uint8_t)t) >> 5 & 63) * 255 / 63.0;
}

static miss_t compare(const uint8_t *got, const double *want)
{
    double sum = 0, worst = 0;
    int touched = 0;
    for (int i = 0; i < W * H; i++) {
        double e = fabs(got[i] - shown(want[i]));
        if (got[i] || want[i] > 0) {
            sum += e;
            touched++;
        }
        worst = fmax(worst, e);
    }
    return (miss_t){touched ? sum / touched : 0, worst};
}

static uint16_t pixels[240 * H];
static gfx_surface_t surface;

static void begin(int w, int h)
{
    memset(pixels, 0, sizeof pixels);
    gfx_surface_init(&surface, pixels, w, h, GFX_RGB565);
}

static void read_back(uint8_t *out)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            out[y * W + x] = (uint8_t)lround((pixels[y * surface.w + x] >> 5 & 63) * 255 / 63.0);
}

static const gfx_ink_t white = {0xffff, 255};

/* ---- Tests */

static outline_t icon_buf;

static void all_icons_match_a_fine_reference(void)
{
    static const int sizes[] = {12, 15, 17, 22, 29, 42};
    static double want[W * H];
    uint8_t got[W * H];
    DIR *dir = opendir("brand/icons");
    CHECK(dir);
    if (!dir)
        return;
    double mean = 0, worst = 0, overlap = 0;
    int count = 0, files = 0;
    char path[512], text[8192];
    for (struct dirent *e; (e = readdir(dir));) {
        size_t len = strlen(e->d_name);
        if (len < 5 || strcmp(e->d_name + len - 4, ".svg"))
            continue;
        snprintf(path, sizeof path, "brand/icons/%s", e->d_name);
        FILE *f = fopen(path, "rb");
        size_t got_bytes = f ? fread(text, 1, sizeof text - 1, f) : 0;
        if (f)
            fclose(f);
        text[got_bytes] = 0;
        const char *d = strstr(text, " d=\"");
        CHECK(d && parse(d + 4, &icon_buf));
        if (!d)
            continue;
        files++;
        for (int i = 0; i < 6; i++) {
            gfx_fx_t size = GFX_FX(sizes[i]);
            gfx_fx_t cx = GFX_FX(30.37) + i * 9, cy = GFX_FX(26.61) - i * 13;
            begin(W, H);
            gfx_icon(&surface, &(gfx_icon_t){icon_buf.data}, cx, cy, size, white);
            read_back(got);
            double scale = size / 256.0 / 256;
            int wind = reference(icon_buf.seg, icon_buf.segs, scale, (cx - size / 2) / 256.0,
                                 (cy - size / 2) / 256.0, want);
            miss_t err = compare(got, want);
            mean += err.mean;
            if (wind == 1)
                worst = fmax(worst, err.worst);
            else
                overlap = fmax(overlap, err.worst);
            count++;
        }
    }
    closedir(dir);
    CHECK_EQ(files, 34);
    printf("icons: mean %.2f/255 over touched pixels, worst %.0f/255, %.0f/255 where contours "
           "overlap\n",
           mean / count, worst, overlap);
    CHECK(mean / count <= 6);
    /* One step of the blend's 1/32 can come on top of the error itself. */
    CHECK(worst <= 24 + 8);
}

static void winding_is_non_zero(void)
{
    /* Two squares drawn the same way round overlap and stay solid; the third goes the other way
     * round and cuts a hole. */
    static const uint8_t data[] = {
        GFX_PATH_MOVE << 6 | 1, 16,  16,  GFX_PATH_LINE << 6 | 3, 160, 16,  160, 160, 16, 160,
        GFX_PATH_MOVE << 6 | 1, 96,  96,  GFX_PATH_LINE << 6 | 3, 240, 96,  240, 240, 96, 240,
        GFX_PATH_MOVE << 6 | 1, 32,  32,  GFX_PATH_LINE << 6 | 3, 32,  64,  64,  64,  64,  32,
        0,
    };
    uint8_t got[W * H];
    begin(W, H);
    gfx_icon(&surface, &(gfx_icon_t){data}, GFX_FX(32), GFX_FX(32), GFX_FX(64), white);
    read_back(got);
    CHECK_EQ(got[5 * W + 5], 255);
    CHECK_EQ(got[30 * W + 26], 255);
    CHECK_EQ(got[25 * W + 33], 255);
    CHECK_EQ(got[12 * W + 12], 0);
    CHECK_EQ(got[2 * W + 2], 0);
    CHECK_EQ(got[10 * W + 50], 0);
}

/* The same shape gives the same pixels however it is cut by the clip and into bands. */
static void clipping_changes_nothing_inside(void)
{
    static uint8_t full[W * H], part[W * H];
    const char *gear =
        "M102 51Q109 49 109 41L109 27Q108 19 116 19L140 19Q148 19 147 27L147 41Q147 49 154 "
        "51L164 56Q171 58 176 53L186 43Q191 37 196 42L214 60Q219 65 213 70L203 80Q198 85 200 "
        "92L205 102Q207 109 215 109L229 109Q237 108 237 116L237 140Q237 148 229 147L215 "
        "147Q207 147 205 154L200 164Q198 171 203 176L213 186Q219 191 214 196L196 214Q191 219 "
        "186 213L176 203Q171 198 164 200L154 205Q147 207 147 215L147 229Q148 237 140 237L116 "
        "237Q108 237 109 229L109 215Q109 207 102 205L92 200Q85 198 80 203L70 213Q65 219 60 "
        "214L42 196Q37 191 43 186L53 176Q58 171 56 164L51 154Q49 147 41 147L27 147Q19 148 19 "
        "140L19 116Q19 108 27 109L41 109Q49 109 51 102L56 92Q58 85 53 80L43 70Q37 65 42 60L60 "
        "42Q65 37 70 43L80 53Q85 58 92 56ZM128 91Q113 91 102 102Q91 113 91 128Q91 143 102 "
        "154Q113 165 128 165Q143 165 154 154Q165 143 165 128Q165 113 154 102Q143 91 128 91Z";
    CHECK(parse(gear, &icon_buf));
    gfx_icon_t icon = {icon_buf.data};
    gfx_point_t tri[] = {
        {GFX_FX(-40), GFX_FX(3.3)}, {GFX_FX(61.7), GFX_FX(20)}, {GFX_FX(5), GFX_FX(80)}};
    for (int shape = 0; shape < 4; shape++) {
        for (int k = 0; k < 40; k++) {
            int w = k ? 240 : W;
            gfx_rect_t clip = {(int16_t)(rand() % W), (int16_t)(rand() % H), (int16_t)(rand() % W),
                               (int16_t)(rand() % H)};
            for (int pass = 0; pass < 2; pass++) {
                begin(w, H);
                if (pass)
                    gfx_surface_clip(&surface, &clip);
                if (shape == 0)
                    gfx_icon(&surface, &icon, GFX_FX(20.3), GFX_FX(30.8), GFX_FX(70.6), white);
                else if (shape == 1)
                    gfx_polygon(&surface, tri, 3, white);
                else if (shape == 2)
                    gfx_arc(&surface, GFX_FX(30.2), GFX_FX(25.5), GFX_FX(24), GFX_FX(9), 50000,
                            40000, white);
                else
                    gfx_polyline(&surface, tri, 3, GFX_FX(5.5), white);
                read_back(pass ? part : full);
            }
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    bool in = x >= clip.x && x < clip.x + clip.w && y >= clip.y &&
                              y < clip.y + clip.h;
                    if (abs(part[y * W + x] - (in ? full[y * W + x] : 0)) > 9) {
                        CHECK_EQ(part[y * W + x], in ? full[y * W + x] : 0);
                        return;
                    }
                }
        }
    }
}

static double sampled(bool (*inside)(const double *, double, double), const double *q, int x, int y)
{
    int n = 0;
    for (int i = 0; i < 16; i++)
        for (int j = 0; j < 16; j++)
            n += inside(q, x + (j + 0.5) / 16, y + (i + 0.5) / 16);
    return n / 256.0;
}

static double distance_to_segment(double px, double py, double x0, double y0, double x1, double y1)
{
    double dx = x1 - x0, dy = y1 - y0, l = dx * dx + dy * dy;
    double t = l ? fmax(0, fmin(1, ((px - x0) * dx + (py - y0) * dy) / l)) : 0;
    return hypot(px - x0 - t * dx, py - y0 - t * dy);
}

/* q: cx cy r width start sweep, angles in turns. */
static bool in_arc(const double *q, double x, double y)
{
    double dx = x - q[0], dy = y - q[1], d = hypot(dx, dy), half = q[3] / 2;
    double a = fmod(atan2(dx, -dy) / (2 * PI) - q[4] + 2, 1);
    if (fabs(d - q[2]) <= half && (a <= q[5] || q[5] >= 1))
        return true;
    for (int i = 0; i < 2; i++) {
        double t = (q[4] + i * q[5]) * 2 * PI;
        if (hypot(x - q[0] - q[2] * sin(t), y - q[1] + q[2] * cos(t)) <= half)
            return true;
    }
    return false;
}

/* q: width, then points. */
static int line_points;
static bool in_line(const double *q, double x, double y)
{
    for (int i = 0; i + 1 < line_points; i++)
        if (distance_to_segment(x, y, q[1 + 2 * i], q[2 + 2 * i], q[3 + 2 * i], q[4 + 2 * i]) <=
            q[0] / 2)
            return true;
    return false;
}

static bool in_circle(const double *q, double x, double y)
{
    return hypot(x - q[0], y - q[1]) <= q[2];
}

static miss_t against(bool (*inside)(const double *, double, double), const double *q)
{
    static double want[W * H];
    uint8_t got[W * H];
    read_back(got);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            want[y * W + x] = sampled(inside, q, x, y);
    return compare(got, want);
}

static void note(miss_t e, double *mean, double *worst)
{
    *mean = fmax(*mean, e.mean);
    *worst = fmax(*worst, e.worst);
}

static void circles_arcs_and_lines(void)
{
    double mean[3] = {0}, worst[3] = {0};
    srand(3);
    for (int i = 0; i < 30; i++) {
        double cx = 20 + rand() % 2000 / 100.0, cy = 18 + rand() % 2000 / 100.0;
        double r = 0.6 + rand() % 1700 / 100.0, w = 0.8 + rand() % 900 / 100.0;
        double start = rand() % 65536 / 65536.0, sweep = rand() % 80000 / 65536.0;
        begin(W, H);
        gfx_circle(&surface, GFX_FX(cx), GFX_FX(cy), GFX_FX(r), white);
        note(against(in_circle, (double[]){cx, cy, r}), &mean[0], &worst[0]);

        /* Rings no thicker than their radius. */
        double ring = fmin(w, r);
        begin(W, H);
        gfx_arc(&surface, GFX_FX(cx), GFX_FX(cy), GFX_FX(r), GFX_FX(ring), (int32_t)(start * 65536),
                (int32_t)(sweep * 65536), white);
        double qa[] = {cx, cy, r, GFX_FX(ring) / 256.0, start, fmin(sweep, 1)};
        note(against(in_arc, qa), &mean[1], &worst[1]);

        double q[1 + 2 * 6] = {w};
        gfx_point_t p[6];
        /* Like a graph: the line goes on to the right and never folds back over itself. */
        line_points = 2 + rand() % 5;
        for (int j = 0; j < line_points; j++) {
            q[1 + 2 * j] = 6 + j * 52.0 / line_points + rand() % 600 / 100.0;
            q[2 + 2 * j] = 8 + rand() % 4000 / 100.0;
            p[j] = (gfx_point_t){GFX_FX(q[1 + 2 * j]), GFX_FX(q[2 + 2 * j])};
            q[1 + 2 * j] = p[j].x / 256.0, q[2 + 2 * j] = p[j].y / 256.0;
        }
        begin(W, H);
        gfx_polyline(&surface, p, line_points, GFX_FX(w), white);
        note(against(in_line, q), &mean[2], &worst[2]);
    }
    const char *name[] = {"circles", "arcs", "lines"};
    for (int i = 0; i < 3; i++) {
        printf("%s: mean at most %.2f/255, worst %.0f/255\n", name[i], mean[i], worst[i]);
        CHECK(mean[i] <= 6);
        CHECK(worst[i] <= 24 + 8);
    }
}

static void polygon_matches_area(void)
{
    gfx_point_t sq[] = {{GFX_FX(3.25), GFX_FX(2.5)}, {GFX_FX(40.75), GFX_FX(2.5)},
                        {GFX_FX(40.75), GFX_FX(30.125)}, {GFX_FX(3.25), GFX_FX(30.125)}};
    uint16_t px[W * H] = {0};
    gfx_surface_t s;
    gfx_surface_init(&s, px, W, H, GFX_RGB565);
    gfx_polygon(&s, sq, 4, (gfx_ink_t){0xffff, 255});
    CHECK_EQ(px[10 * W + 10], 0xffff);
    CHECK_EQ(px[10 * W + 3] & 31, 23);  /* 3/4 */
    CHECK_EQ(px[2 * W + 10] & 31, 16);  /* 1/2 */
    CHECK_EQ(px[2 * W + 40] & 31, 12);  /* 3/8 */
    CHECK_EQ(px[30 * W + 10] & 31, 4);  /* 1/8 */
    CHECK_EQ(px[31 * W + 10], 0);
    CHECK_EQ(px[10 * W + 41], 0);
    /* The same square the other way round. */
    memset(px, 0, sizeof px);
    gfx_point_t rev[] = {sq[3], sq[2], sq[1], sq[0]};
    gfx_polygon(&s, rev, 4, (gfx_ink_t){0xffff, 255});
    CHECK_EQ(px[10 * W + 10], 0xffff);
    CHECK_EQ(px[10 * W + 3] & 31, 23);
    gfx_polygon(&s, sq, 2, (gfx_ink_t){0, 255});
    gfx_polygon(&s, sq, 0, (gfx_ink_t){0, 255});
    CHECK_EQ(px[10 * W + 10], 0xffff);
}

/* How far x y is inside one side of the pixel at px py. */
static double within(int side, int px, int py, double x, double y)
{
    double d[4] = {x - px, px + 1 - x, y - py, py + 1 - y};
    return d[side];
}

/* The area of a triangle inside the pixel at x y: the triangle cut to the pixel's square. */
static double area_in_pixel(const double *tx, const double *ty, int x, int y)
{
    double px[9], py[9], qx[9], qy[9];
    int n = 3;
    memcpy(px, tx, 3 * sizeof *px);
    memcpy(py, ty, 3 * sizeof *py);
    for (int side = 0; side < 4 && n; side++) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            double a = within(side, x, y, px[i], py[i]), b = within(side, x, y, px[j], py[j]);
            if (a >= 0) {
                qx[m] = px[i];
                qy[m++] = py[i];
            }
            if ((a < 0) != (b < 0)) {
                qx[m] = px[i] + (px[j] - px[i]) * a / (a - b);
                qy[m++] = py[i] + (py[j] - py[i]) * a / (a - b);
            }
        }
        n = m;
        memcpy(px, qx, (size_t)n * sizeof *px);
        memcpy(py, qy, (size_t)n * sizeof *py);
    }
    double sum = 0;
    for (int i = 0; i < n; i++)
        sum += px[i] * py[(i + 1) % n] - px[(i + 1) % n] * py[i];
    return fabs(sum) / 2;
}

/* Long shallow and steep edges, on a surface wider than one band, against the exact area of each
 * pixel. */
static void triangles_match_exact_area(void)
{
    enum { TW = 400, TH = 100 };
    static uint16_t big[TW * TH];
    gfx_surface_t s;
    gfx_surface_init(&s, big, TW, TH, GFX_RGB565);
    srand(5);
    double worst = 0;
    for (int i = 0; i < 12; i++) {
        memset(big, 0, sizeof big);
        gfx_point_t p[3];
        double x[3], y[3];
        for (int j = 0; j < 3; j++) {
            p[j] = (gfx_point_t){rand() % GFX_FX(TW + 40) - GFX_FX(20),
                                 rand() % GFX_FX(TH + 40) - GFX_FX(20)};
            x[j] = p[j].x / 256.0;
            y[j] = p[j].y / 256.0;
        }
        gfx_polygon(&s, p, 3, white);
        for (int py = 0; py < TH; py++)
            for (int px = 0; px < TW; px++) {
                double got = (big[py * TW + px] >> 5 & 63) * 255 / 63.0;
                worst = fmax(worst, fabs(got - shown(area_in_pixel(x, y, px, py))));
            }
    }
    printf("triangles: worst %.1f/255 against the exact area\n", worst);
    /* No more than one step of the blend's 1/32. */
    CHECK(worst < 8.2);
}

static int32_t wild(void)
{
    switch (rand() % 5) {
    case 0:
        return (int32_t)((uint32_t)rand() << 17 ^ (uint32_t)rand());
    case 1:
        return rand() % 2 ? INT32_MAX - rand() % 1000 : INT32_MIN + rand() % 1000;
    default:
        return rand() % GFX_FX(200) - GFX_FX(70);
    }
}

/* Nothing is drawn outside the clip, whatever the numbers. */
static void fuzz(void)
{
    srand(11);
    static const uint8_t data[] = {
        GFX_PATH_MOVE << 6 | 1, 0, 0, GFX_PATH_QUAD << 6 | 2, 255, 0, 255, 128, 0, 255, 128, 255, 0,
    };
    for (int i = 0; i < 3000; i++) {
        begin(W, H);
        gfx_rect_t clip = {8, 6, 40, 30};
        gfx_surface_clip(&surface, &clip);
        gfx_point_t p[5];
        for (int j = 0; j < 5; j++)
            p[j] = (gfx_point_t){wild(), wild()};
        switch (i % 5) {
        case 0:
            gfx_polygon(&surface, p, 2 + rand() % 4, white);
            break;
        case 1:
            gfx_polyline(&surface, p, 1 + rand() % 5, wild(), white);
            break;
        case 2:
            gfx_circle(&surface, wild(), wild(), wild(), white);
            break;
        case 3:
            gfx_arc(&surface, wild(), wild(), wild(), wild(), wild(), wild(), white);
            break;
        default:
            gfx_icon(&surface, &(gfx_icon_t){data}, wild(), wild(), wild(), white);
        }
        uint8_t got[W * H];
        read_back(got);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                if (got[y * W + x] && (x < 8 || x >= 48 || y < 6 || y >= 36)) {
                    CHECK(!"drawn outside the clip");
                    return;
                }
    }
}

int main(void)
{
    all_icons_match_a_fine_reference();
    winding_is_non_zero();
    clipping_changes_nothing_inside();
    circles_arcs_and_lines();
    polygon_matches_area();
    triangles_match_exact_area();
    fuzz();
    TEST_END();
}
