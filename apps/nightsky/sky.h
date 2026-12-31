#pragma once
#include "sumios.h"
#include <math.h>

#define RAD      0.017453292519943295f
#define ITEMS(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef struct {
    float x, y, z;
} ray_t;

/* Local axes are east, north, zenith. A camera looks along +Y, out over the top
 * edge of the keyboard. X points right and Z comes out through the screen. */
typedef struct {
    ray_t x, y, z;
} frame_t;

static inline ray_t scale(ray_t v, float k)
{
    return (ray_t){v.x * k, v.y * k, v.z * k};
}

static inline ray_t add(ray_t a, ray_t b)
{
    return (ray_t){a.x + b.x, a.y + b.y, a.z + b.z};
}

static inline float dot(ray_t a, ray_t b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline ray_t cross(ray_t a, ray_t b)
{
    return (ray_t){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static inline ray_t unit(ray_t v)
{
    float l = dot(v, v);
    return l > 1e-12f ? scale(v, 1 / sqrtf(l)) : (ray_t){0};
}

static inline ray_t project(frame_t f, ray_t v)
{
    return (ray_t){dot(f.x, v), dot(f.y, v), dot(f.z, v)};
}

static inline ray_t expand(frame_t f, ray_t v)
{
    return add(scale(f.x, v.x), add(scale(f.y, v.y), scale(f.z, v.z)));
}

static inline float bound(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline float azimuth(ray_t v)
{
    float a = atan2f(v.x, v.y) / RAD;
    return a < 0 ? a + 360 : a;
}

static inline float altitude(ray_t v)
{
    return asinf(bound(v.z, -1, 1)) / RAD;
}

static inline frame_t look(float az, float alt)
{
    float a = az * RAD, b = alt * RAD;
    ray_t right = {cosf(a), -sinf(a), 0};
    ray_t forward = {-right.y * cosf(b), right.x * cosf(b), sinf(b)};
    return (frame_t){right, forward, cross(right, forward)};
}

enum { MOON, VENUS, JUPITER, MARS, SATURN, MERCURY, URANUS, NEPTUNE, BODIES };
typedef struct {
    frame_t horizon;         /* Rows in J2000 coordinates, for the fixed stars. */
    ray_t body[BODIES], sun; /* Local unit vectors. */
    float light;
} sky_t;

int64_t sky_utc(const os_time_t *time);
void sky_compute(sky_t *sky, int64_t utc, const os_place_t *place);
