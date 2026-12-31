#include "motion.h"

/* Rotate the camera basis in world space with a single axis-angle step. */
static ray_t rotate(ray_t v, ray_t axis, float sn, float versine)
{
    ray_t r = cross(axis, v);
    return add(v, add(scale(r, sn), scale(cross(axis, r), versine)));
}

static void turn_frame(frame_t *f, ray_t w, float dt)
{
    float speed = sqrtf(dot(w, w));
    if (speed < .00001f)
        return;
    ray_t axis = scale(w, 1 / speed);
    float sn = sinf(speed * dt), versine = 1 - cosf(speed * dt);
    f->x = rotate(f->x, axis, sn, versine);
    f->y = rotate(f->y, axis, sn, versine);
    f->z = rotate(f->z, axis, sn, versine);
}

static void integrate(tracker_t *t, ray_t measured, ray_t rate, float dt, bool gravity_ok)
{
    frame_t f = t->view;
    ray_t w = expand(f, scale(add(rate, t->previous), .5f * RAD));
    turn_frame(&f, w, dt);
    /* Compare the accelerometer with the predicted attitude at THIS sample.
     * Using the previous frame adds a tilt error proportional to turn speed.
     * Gravity feedback leaves yaw to the user's sighting. */
    if (gravity_ok) {
        ray_t error = cross(expand(f, measured), (ray_t){0, 0, 1});
        turn_frame(&f, error, 2.4f * dt);
    }
    f.y = unit(f.y);
    f.z = unit(cross(f.x, f.y));
    f.x = cross(f.y, f.z);
    t->view = f;
}

void sky_sample(tracker_t *t, os_tilt_t acc, const int16_t rate[3], int64_t now)
{
    /* os_tilt is the direction down in screen axes. os_turn uses the native
     * right-handed chip axes. See components/system/src/axes.h. */
    ray_t raw = {rate[0] / 16.4f, rate[1] / 16.4f, rate[2] / 16.4f};
    ray_t up = {-acc.x * .001f, acc.y * .001f, acc.z * .001f};
    float g2 = dot(up, up);
    bool valid = g2 > .90f && g2 < 1.10f;
    up = unit(up);
    int64_t elapsed = now - t->last;
    if (t->last && !elapsed)
        return; /* Two draws in the same tick share the sensor reading. */
    float dt = (float)elapsed * .000001f;
    if (!t->last || elapsed > GAP_US || elapsed <= 0) {
        t->tracking = false;
        t->samples = 0;
        t->gravity = up;
        dt = 0;
    }
    t->last = now;
    if (valid)
        t->gravity =
            unit(add(t->gravity, scale(add(up, scale(t->gravity, -1)), dt / (dt + .055f))));
    ray_t delta = add(raw, scale(t->bias, -1));
    float speed2 = dot(delta, delta);
    bool quiet = valid && (t->ready ? speed2 < .04f : dot(raw, raw) < 2.25f);
    if (!quiet || !t->samples || dot(t->rest, up) < .9997f) {
        t->samples = 0;
        t->still = now;
        t->rest = up;
    }
    if (quiet) {
        ++t->samples;
        if (!t->ready) {
            t->bias = add(t->bias, scale(delta, 1.f / t->samples));
            if (now - t->still >= SETTLE_US && t->samples >= 32)
                t->ready = true;
        } else if (now - t->still > 800000) {
            /* Zero-rate updates while resting, slow enough to leave hand
             * motion alone. Do not integrate sub-threshold noise at rest. */
            t->bias = add(t->bias, scale(delta, dt * .35f));
            delta = (ray_t){0};
        }
    }
    t->steady = valid && t->ready && speed2 < 16 && dot(up, t->gravity) > .999f;
    if (t->tracking)
        integrate(t, up, delta, dt, valid);
    t->previous = delta;
}

bool sky_aimable(const tracker_t *t, ray_t target)
{
    /* Azimuth becomes ill-conditioned close to the zenith. */
    return t->steady && target.z > .05f && target.z < .99f &&
           fabsf(asinf(bound(t->gravity.y, -1, 1)) - asinf(target.z)) < 3 * RAD;
}

bool sky_align(tracker_t *t, ray_t target)
{
    if (!sky_aimable(t, target))
        return false;
    /* Gravity fixes pitch and roll. Rotate about the vertical to match
     * the azimuth of the object sighted over the top edge. */
    ray_t up = t->gravity;
    ray_t right = unit(cross((ray_t){0, 1, 0}, up));
    frame_t body = {right, cross(up, right), up};
    frame_t level = look(azimuth(target), 0);
    t->view = (frame_t){expand(level, (ray_t){body.x.x, body.y.x, body.z.x}),
                        expand(level, (ray_t){body.x.y, body.y.y, body.z.y}),
                        expand(level, (ray_t){body.x.z, body.y.z, body.z.z})};
    t->tracking = true;
    return true;
}
