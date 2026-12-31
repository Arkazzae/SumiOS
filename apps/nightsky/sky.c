/* Low-precision orbital elements and perturbations from Paul Schlyter,
 * https://stjarnhimlen.se/comp/ppcomp.html . Angles in radians internally.
 * Time and secular motion need double precision, the small angles do not. */
#include "sky.h"

int64_t sky_utc(const os_time_t *t)
{
    int y = t->year - (t->month <= 2);
    int m = t->month + (t->month <= 2 ? 9 : -3);
    int days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + t->day - 719469;
    return (int64_t)days * 86400 + (t->hour * 60 + t->minute - t->zone) * 60 + t->second;
}

typedef struct {
    float node, node_rate, inc, inc_rate, peri, peri_rate, axis, axis_rate, e, e_rate;
    double mean, motion;
} orbit_t;

enum { SUN = BODIES };
static const orbit_t orbits[] = {
    [SUN] = {0, 0, 0, 0, 282.9404f, 4.70935e-5f, 1, 0, .016709f, -1.151e-9f, 356.047, .9856002585},
    [MOON] = {125.1228f, -.0529538083f, 5.1454f, 0, 318.0634f, .1643573223f, 60.2666f, 0, .0549f, 0,
              115.3654, 13.0649929509},
    [VENUS] = {76.6799f, 2.4659e-5f, 3.3946f, 2.75e-8f, 54.891f, 1.38374e-5f, .72333f, 0, .006773f,
               -1.302e-9f, 48.0052, 1.6021302244},
    [JUPITER] = {100.4542f, 2.76854e-5f, 1.303f, -1.557e-7f, 273.8777f, 1.64505e-5f, 5.20256f, 0,
                 .048498f, 4.469e-9f, 19.895, .0830853001},
    [MARS] = {49.5574f, 2.11081e-5f, 1.8497f, -1.78e-8f, 286.5016f, 2.92961e-5f, 1.523688f, 0,
              .093405f, 2.516e-9f, 18.6021, .5240207766},
    [SATURN] = {113.6634f, 2.3898e-5f, 2.4886f, -1.081e-7f, 339.3939f, 2.97661e-5f, 9.55475f, 0,
                .055546f, -9.499e-9f, 316.967, .0334442282},
    [MERCURY] = {48.3313f, 3.24587e-5f, 7.0047f, 5e-8f, 29.1241f, 1.01444e-5f, .387098f, 0,
                 .205635f, 5.59e-10f, 168.6562, 4.0923344368},
    [URANUS] = {74.0005f, 1.3978e-5f, .7733f, 1.9e-8f, 96.6612f, 3.0565e-5f, 19.18171f, -1.55e-8f,
                .047318f, 7.45e-9f, 142.5905, .011725806},
    [NEPTUNE] = {131.7806f, 3.0173e-5f, 1.77f, -2.55e-7f, 272.8461f, -6.027e-6f, 30.05826f,
                 3.313e-8f, .008606f, 2.15e-9f, 260.2471, .005995147},
};

static ray_t spin(ray_t p, float angle)
{
    float c = cosf(angle), s = sinf(angle);
    return (ray_t){p.x * c - p.y * s, p.y * c + p.x * s, p.z};
}

static ray_t tilt(ray_t p, float angle)
{
    float c = cosf(angle), s = sinf(angle);
    return (ray_t){p.x, p.y * c - p.z * s, p.z * c + p.y * s};
}

static ray_t lunar(ray_t v, float m, float sun, float f, float elong)
{
    float d = 2 * elong;
    float lon = atan2f(v.y, v.x) +
                RAD * (-1.274f * sinf(m - d) + .658f * sinf(d) - .186f * sinf(sun) -
                       .059f * sinf(2 * m - d) - .057f * sinf(m - d + sun) + .053f * sinf(m + d) +
                       .046f * sinf(d - sun) + .041f * sinf(m - sun) - .035f * sinf(elong) -
                       .031f * sinf(m + sun) - .015f * sinf(2 * f - d) + .011f * sinf(m - 2 * d));
    float r = sqrtf(dot(v, v));
    float lat = asinf(v.z / r) +
                RAD * (-.173f * sinf(f - d) - .055f * sinf(m - f - d) - .046f * sinf(m + f - d) +
                       .033f * sinf(f + d) + .017f * sinf(2 * m + f));
    r -= .58f * cosf(m - d) + .46f * cosf(d);
    return spin((ray_t){r * cosf(lat), 0, r * sinf(lat)}, lon);
}

/* Dominant terms in the mutual perturbations. */
static float adjustment(int i, const float *mean)
{
    float j = mean[JUPITER], s = mean[SATURN], u = mean[URANUS];
    if (i == JUPITER)
        return -.332f * sinf(2 * j - 5 * s - 67.6f * RAD) - .056f * sinf(2 * j - 2 * s + 21 * RAD) +
               .042f * sinf(3 * j - 5 * s + 21 * RAD) - .036f * sinf(j - 2 * s) +
               .022f * cosf(j - s) + .023f * sinf(2 * j - 3 * s + 52 * RAD) -
               .016f * sinf(j - 5 * s - 69 * RAD);
    if (i == SATURN)
        return .812f * sinf(2 * j - 5 * s - 67.6f * RAD) - .229f * cosf(2 * j - 4 * s - 2 * RAD) +
               .119f * sinf(j - 2 * s - 3 * RAD) + .046f * sinf(2 * j - 6 * s - 69 * RAD) +
               .014f * sinf(j - 3 * s + 32 * RAD);
    if (i == URANUS)
        return .040f * sinf(s - 2 * u + 6 * RAD) + .035f * sinf(s - 3 * u + 33 * RAD) -
               .015f * sinf(j - u + 20 * RAD);
    return 0;
}

static ray_t orbit(int i, float d, const float *mean)
{
    const orbit_t *o = &orbits[i];
    float e = o->e + d * o->e_rate, a = o->axis + d * o->axis_rate, E = mean[i];
    for (int k = 0; k < 3; ++k)
        E -= (E - e * sinf(E) - mean[i]) / (1 - e * cosf(E));
    ray_t p = {a * (cosf(E) - e), a * sqrtf(1 - e * e) * sinf(E), 0};
    float n = (o->node + d * o->node_rate) * RAD, peri = (o->peri + d * o->peri_rate) * RAD;
    p = spin(tilt(spin(p, peri), (o->inc + d * o->inc_rate) * RAD), n + adjustment(i, mean) * RAD);
    if (i == MOON) {
        float f = mean[i] + peri;
        float sun = mean[SUN] + (orbits[SUN].peri + d * orbits[SUN].peri_rate) * RAD;
        p = lunar(p, mean[i], mean[SUN], f, f + n - sun);
    }
    return p;
}

/* Inverse precession, applied to three axes once instead of every moving frame.
 * J2000 to date, IAU 1976, retaining terms through T squared. */
static ray_t j2000(ray_t v, float t)
{
    float k = t * (RAD / 3600);
    float theta = k * (2004.311f - .427f * t);
    v = spin(v, -k * (2306.218f + 1.095f * t));
    v = (ray_t){v.x * cosf(theta) + v.z * sinf(theta), v.y, v.z * cosf(theta) - v.x * sinf(theta)};
    return spin(v, -k * (2306.218f + .302f * t));
}

void sky_compute(sky_t *sky, int64_t utc, const os_place_t *place)
{
    double days = (utc - 946728000) / 86400.; /* J2000.0, noon UT. */
    float sidereal =
        (float)fmod(280.46061837 + 360.98564736629 * days + place->longitude * .001, 360.) * RAD;
    float lat = place->latitude * (RAD * .001f);
    ray_t east = {-sinf(sidereal), cosf(sidereal), 0};
    ray_t up = {east.y * cosf(lat), -east.x * cosf(lat), sinf(lat)};
    frame_t local = {east, cross(up, east), up};
    float t = (float)(days / 36525);
    sky->horizon = (frame_t){j2000(east, t), j2000(local.y, t), j2000(up, t)};

    double epoch = days + 1.5; /* Orbital elements start at 1999-12-31 00:00 UT. */
    float d = (float)epoch, mean[BODIES + 1];
    for (int i = 0; i <= SUN; i++)
        mean[i] = (float)fmod(orbits[i].mean + orbits[i].motion * epoch, 360.) * RAD;
    float oblique = (23.4393f - 3.563e-7f * d) * RAD;
    ray_t sun = orbit(SUN, d, mean);
    sky->sun = unit(project(local, tilt(sun, oblique)));
    for (int i = 0; i < BODIES; i++) {
        ray_t p = orbit(i, d, mean);
        if (i != MOON)
            p = add(p, sun);
        p = project(local, tilt(p, oblique));
        if (i == MOON)
            p.z -= 1; /* Topocentric parallax. Lunar distance is in Earth radii. */
        sky->body[i] = unit(p);
    }
    sky->light = bound((1 - dot(sky->body[MOON], sky->sun)) * .5f, 0, 1);
}
