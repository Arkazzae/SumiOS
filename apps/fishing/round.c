/* A round as a function of time: what comes to the float and when, then the fight on the line. */
#include "fishing.h"

enum {
    BITE_TIME = 900000, /* To strike, against the weakest. */
    BITE_LESS = 200000, /* So much less against the strongest. */
    /* Millimetres per second. */
    WIND_SPEED = 4000,
    GIVE_SPEED = 3000,
    PULL_SPEED = 2000, /* The strongest, while it swims off. */
    LINE_MOST = 80000,
    /* Spells of pulling and the calm between them. */
    CALM_LEAST = 1500000,
    CALM_MORE = 2000000,
    SPELL_LEAST = 1000000,
    SPELL_MORE = 1000000,
    PULL_RISE = 300000,
    PULL_FALL = 500000,
    /* Strain per second: winding against the weakest, more against the strongest, less while giving
     * line or doing nothing. */
    STRAIN_GAIN = 400,
    STRAIN_MORE = 400,
    STRAIN_GIVE = 2500,
    STRAIN_EASE = 600,
    STEP_MOST = 100000, /* A longer step counts as this. */
};

static uint32_t random_below(uint32_t n)
{
    return os_random() % n;
}

int fish_pick(int metres, hour_t hour, uint32_t random)
{
    int total = 0;
    for (int k = 0; k < KINDS; k++)
        total += kinds[k].metres <= metres && kinds[k].hours & 1 << hour ? kinds[k].often : 0;
    int at = (int)(random % (uint32_t)total);
    for (int k = 0; k < KINDS; k++) {
        if (kinds[k].metres > metres || !(kinds[k].hours & 1 << hour))
            continue;
        if (at < kinds[k].often)
            return k;
        at -= kinds[k].often;
    }
    return 0;
}

fish_t fish_next(int64_t from, int metres, hour_t hour)
{
    fish_t f = {0};
    f.kind = (uint8_t)fish_pick(metres, hour, os_random());
    const kind_t *k = &kinds[f.kind];
    /* Big ones are rare. */
    uint32_t r = random_below(1001);
    f.cm = (uint16_t)(k->cm_least + (k->cm_most - k->cm_least) * r * r / 1000000);
    int64_t wait = WAIT_LEAST + random_below(WAIT_MOST - WAIT_LEAST + 1);
    f.bite_at = from + wait;
    f.bite_end = f.bite_at + BITE_TIME - BITE_LESS * k->pull / 100;
    int nibbles = 1 + (int)random_below(3), room = (int)((wait - 1000000) / NIBBLE_GAP);
    f.nibbles = (uint8_t)(nibbles < room ? nibbles : room);
    int64_t near = f.bite_at - f.nibbles * NIBBLE_GAP - NEAR_TIME;
    f.near_at = near > from ? near : from;
    f.from_left = random_below(2);
    return f;
}

int64_t flight_time(int metres)
{
    return 400000 + 600000 * metres / 60;
}

int fish_nibble(const fish_t *f, int64_t at)
{
    for (int i = 1; i <= f->nibbles; i++) {
        int64_t start = f->bite_at - i * NIBBLE_GAP;
        if (at >= start && at < start + NIBBLE_TIME)
            return i;
    }
    return 0;
}

phase_t fish_phase(const fish_t *f, int64_t at)
{
    if (at >= f->bite_end)
        return GONE;
    if (at >= f->bite_at)
        return BITE;
    if (fish_nibble(f, at))
        return NIBBLE;
    return at >= f->near_at ? NEAR : QUIET;
}

int fish_dip(const fish_t *f, int64_t at)
{
    int i = fish_nibble(f, at);
    if (!i)
        return 0;
    int64_t x = (at - (f->bite_at - i * NIBBLE_GAP)) * 1000 / NIBBLE_TIME;
    return (int)(x < 300 ? x * 1000 / 300 : (1000 - x) * 1000 / 700);
}

int fish_size(const fish_t *f)
{
    const kind_t *k = &kinds[f->kind];
    return (f->cm - k->cm_least) * 1000 / (k->cm_most - k->cm_least);
}

static void next_spell(reel_t *r, int64_t from)
{
    r->spell_at = from + CALM_LEAST + random_below(CALM_MORE);
    r->spell_end = r->spell_at + SPELL_LEAST + random_below(SPELL_MORE);
}

void reel_start(reel_t *r, int metres, int kind, int64_t at)
{
    *r = (reel_t){metres * 1000, 0, at, 0, 0, at - PULL_FALL, kinds[kind].pull};
    next_spell(r, at);
}

reel_end_t reel_step(reel_t *r, int64_t now, int wind)
{
    if (now <= r->at)
        return REELING;
    int64_t dt = now - r->at < STEP_MOST ? now - r->at : STEP_MOST;
    r->at = now;
    if (now >= r->spell_end) {
        r->ended = r->spell_end;
        next_spell(r, now);
    }
    bool pulling = now >= r->spell_at;
    int64_t strain = r->strain, left = r->left;
    if (wind > 0 && pulling)
        strain += (int64_t)wind * (STRAIN_GAIN + STRAIN_MORE * r->pull / 100) * dt / 1000000000;
    else
        strain -= (wind < 0 ? STRAIN_GIVE : STRAIN_EASE) * dt / 1000000;
    if (wind < 0)
        left -= (int64_t)wind * GIVE_SPEED * dt / 1000000000;
    if (pulling && wind <= 0)
        left += (int64_t)PULL_SPEED * r->pull * dt / 100000000;
    if (!pulling && wind > 0)
        left -= (int64_t)wind * WIND_SPEED * dt / 1000000000;
    r->strain = (int32_t)(strain < 0 ? 0 : strain > 1000 ? 1000 : strain);
    r->left = (int32_t)(left > LINE_MOST ? LINE_MOST : left);
    if (r->strain >= 1000)
        return BROKE;
    return r->left <= 0 ? LANDED : REELING;
}

int reel_pulling(const reel_t *r, int64_t now)
{
    if (now >= r->spell_at && now < r->spell_end) {
        int64_t x = (now - r->spell_at) * 1000 / PULL_RISE;
        return (int)(x < 1000 ? x : 1000);
    }
    int64_t x = 1000 - (now - r->ended) * 1000 / PULL_FALL;
    return (int)(x > 0 && now >= r->ended ? x : 0);
}
