#include "gb_internal.h"

/* Two pulse channels, the first with a sweep, a wave channel that plays 32 samples from its RAM,
 * and noise. A frame sequencer clocks their lengths, sweep and envelopes as bit 12 of the divider
 * falls.
 *
 * Nothing here runs by the cycle. When the CPU touches a register, or a frame ends, the channels
 * jump from one step of theirs to the next, and each adds up its output over the time of a sample.
 * That sum is the sample: an average over its time, like the 48 kHz path this was made from. */

/* Sums count half cycles, which the wave channel steps by. */
#define HALVES 2

/* Bits of FF10-FF2F that always read as 1. */
static const uint8_t read_masks[0x20] = {
    0x80, 0x3f, 0x00, 0xff, 0xbf, 0xff, 0x3f, 0x00, 0xff, 0xbf, 0x7f, 0xff, 0x9f, 0xff, 0xbf, 0xff,
    0xff, 0x00, 0x00, 0xbf, 0x00, 0x00, 0x70, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
};

/* The eight steps of each duty, the first in the lowest bit. */
static const uint8_t duties[4] = {0x80, 0x81, 0xe1, 0x7e};

/* False when the channel stops. */
static bool length_clock(gb_length_t *l)
{
    return !l->enabled || !l->count || --l->count;
}

/* A write to NRx4. Enabling the counter in the half of the sequencer's period that does not clock
 * it next clocks it once more. A trigger fills an empty one, with one less in that half. False when
 * the channel stops. */
static bool length_write(gb_length_t *l, uint8_t value, uint16_t max, bool first_half)
{
    bool was_enabled = l->enabled, running = true;
    l->enabled = value & 0x40;
    if (first_half && !was_enabled && l->enabled && l->count)
        running = --l->count;
    if (value & 0x80 && !l->count)
        l->count = l->enabled && first_half ? max - 1 : max;
    return running || value & 0x80;
}

/* The channel's DAC is on. */
static bool envelope_dac(const gb_envelope_t *e)
{
    return e->reg & 0xf8;
}

static uint8_t envelope_period(const gb_envelope_t *e)
{
    return e->reg & 7 ? e->reg & 7 : 8;
}

static void envelope_trigger(gb_envelope_t *e)
{
    e->volume = e->reg >> 4;
    e->timer = envelope_period(e);
}

static void envelope_clock(gb_envelope_t *e)
{
    if (!(e->reg & 7))
        return;
    /* A timer that never started runs out at once. */
    if (e->timer > 1) {
        e->timer--;
        return;
    }
    e->timer = envelope_period(e);
    if (e->reg & 8 && e->volume < 15)
        e->volume++;
    else if (!(e->reg & 8) && e->volume)
        e->volume--;
}

static uint16_t pulse_period(const gb_pulse_t *p)
{
    return 2048 - p->freq;
}

/* The next frequency of the sweep. Past 2047 the channel stops. */
static uint16_t sweep_target(gb_pulse_t *p)
{
    uint16_t delta = p->shadow >> (p->sweep & 7), target;
    if (p->sweep & 8) {
        p->negated = true;
        target = p->shadow - delta;
    } else {
        target = p->shadow + delta;
    }
    if (target > 2047)
        p->on = false;
    return target;
}

static uint8_t sweep_period(const gb_pulse_t *p)
{
    return p->sweep & 0x70 ? p->sweep >> 4 & 7 : 8;
}

static void sweep_clock(gb_pulse_t *p)
{
    if (p->sweep_timer > 1) {
        p->sweep_timer--;
        return;
    }
    p->sweep_timer = sweep_period(p);
    if (!p->sweep_on || !(p->sweep & 0x70))
        return;
    uint16_t target = sweep_target(p);
    if (target <= 2047 && p->sweep & 7) {
        p->shadow = p->freq = target;
        sweep_target(p);
    }
}

static void pulse_trigger(gb_pulse_t *p)
{
    p->on = envelope_dac(&p->envelope);
    p->timer = pulse_period(p);
    envelope_trigger(&p->envelope);
    p->shadow = p->freq;
    p->sweep_timer = sweep_period(p);
    p->sweep_on = p->sweep & 0x77;
    p->negated = false;
    if (p->sweep & 7)
        sweep_target(p);
}

static uint32_t noise_period(const gb_noise_t *n)
{
    uint32_t code = n->reg & 7;
    return (code ? code * 4 : 2) << (n->reg >> 4);
}

/* Each run function moves a channel on by `n` cycles, at least 1, and returns the sum of its output
 * over their halves. A timer is the number of the cycle that steps next, and that cycle already has
 * the new output. 0 counts as 1. */

GB_HOT static uint32_t pulse_run(gb_pulse_t *p, uint32_t n)
{
    if (!p->on)
        return 0;
    uint32_t volume = p->envelope.volume, timer = p->timer ? p->timer : 1;
    uint32_t steps = duties[p->duty], step = p->step;
    if (n < timer) {
        p->timer = (uint16_t)(timer - n);
        return (steps >> step & 1) * volume * n * HALVES;
    }
    uint32_t period = pulse_period(p), high = (steps >> step & 1) * (timer - 1);
    n -= timer - 1;
    if (!volume) {
        uint32_t whole = (n - 1) / period;
        step += whole + 1;
        n -= whole * period;
    } else {
        for (;;) {
            step++;
            if (n <= period)
                break;
            high += (steps >> (step & 7) & 1) * period;
            n -= period;
        }
        high += (steps >> (step & 7) & 1) * n;
    }
    p->step = step & 7;
    p->timer = (uint16_t)(period - (n - 1));
    return high * volume * HALVES;
}

GB_HOT static uint32_t wave_run(gb_apu_t *a, uint32_t n)
{
    gb_wave_t *w = &a->wave;
    w->read_now = false;
    if (!w->on)
        return 0;
    n *= HALVES;
    uint32_t timer = w->timer, position = w->position;
    uint32_t output = (position & 1 ? w->sample & 15 : w->sample >> 4) >> w->shift;
    if (n < timer) {
        w->timer = (uint16_t)(timer - n);
        return output * n;
    }
    uint32_t period = 2048u - w->freq, sum = output * (timer - 1);
    n -= timer - 1;
    if (w->shift == 4) {
        uint32_t whole = (n - 1) / period;
        position += whole + 1;
        n -= whole * period;
    } else {
        for (;;) {
            position++;
            uint32_t byte = a->wave_ram[position >> 1 & 15];
            output = (position & 1 ? byte & 15 : byte >> 4) >> w->shift;
            if (n <= period)
                break;
            sum += output * period;
            n -= period;
        }
        sum += output * n;
    }
    w->position = position & 31;
    w->sample = a->wave_ram[w->position >> 1];
    w->timer = (uint16_t)(period - (n - 1));
    w->read_now = n == 1;
    return sum;
}

GB_HOT static uint32_t noise_run(gb_noise_t *c, uint32_t n)
{
    if (!c->on)
        return 0;
    uint32_t volume = c->envelope.volume, timer = c->timer ? c->timer : 1, lfsr = c->lfsr;
    if (n < timer) {
        c->timer = timer - n;
        return (~lfsr & 1) * volume * n * HALVES;
    }
    uint32_t period = noise_period(c), high = (~lfsr & 1) * (timer - 1);
    n -= timer - 1;
    /* Shifts 14 and 15 stop the generator. A channel that has faded out keeps its place in the
     * sequence instead of running through it unheard. */
    if (c->reg >> 4 >= 14 || (!volume && !(c->envelope.reg & 8))) {
        high += (~lfsr & 1) * n;
        n = (n - 1) % period + 1;
    } else {
        uint32_t narrow = c->reg >> 3 & 1;
        for (;;) {
            uint32_t bit = (lfsr ^ lfsr >> 1) & 1;
            lfsr = lfsr >> 1 | bit << 14;
            if (narrow)
                lfsr = (lfsr & ~0x40u) | bit << 6;
            if (n <= period)
                break;
            high += (~lfsr & 1) * period;
            n -= period;
        }
        high += (~lfsr & 1) * n;
        c->lfsr = (uint16_t)lfsr;
    }
    c->timer = period - (n - 1);
    return high * volume * HALVES;
}

/* Lengths on even steps, the sweep on 2 and 6, envelopes on 7. */
static void sequencer_step(gb_apu_t *a)
{
    uint8_t step = a->step;
    a->step = (step + 1) & 7;
    if (!(step & 1)) {
        a->pulse[0].on &= length_clock(&a->pulse[0].length);
        a->pulse[1].on &= length_clock(&a->pulse[1].length);
        a->wave.on &= length_clock(&a->wave.length);
        a->noise.on &= length_clock(&a->noise.length);
    }
    if (step == 2 || step == 6)
        sweep_clock(&a->pulse[0]);
    if (step == 7) {
        envelope_clock(&a->pulse[0].envelope);
        envelope_clock(&a->pulse[1].envelope);
        envelope_clock(&a->noise.envelope);
    }
}

/* What each channel adds to the mix. A DAC turns 0-15 into 15 to -15. A side multiplies its
 * channels by its volume, 1-8, and the mono mix is both sides together, so a gain is up to 16 and
 * the mix up to 960 each way. */
static void set_gains(gb_apu_t *a)
{
    bool dac[4] = {envelope_dac(&a->pulse[0].envelope), envelope_dac(&a->pulse[1].envelope),
                   a->wave.dac, envelope_dac(&a->noise.envelope)};
    uint8_t volume = a->regs[0x14], panning = a->regs[0x15];
    a->bias = 0;
    for (int i = 0; i < 4; i++) {
        int gain = (panning >> (i + 4) & 1 ? (volume >> 4 & 7) + 1 : 0) +
                   (panning >> i & 1 ? (volume & 7) + 1 : 0);
        a->gain[i] = (uint8_t)(dac[i] ? gain : 0);
        a->bias += 15 * a->gain[i];
    }
}

/* Cycles until the phase is over a whole sample. */
static uint32_t sample_cycles(const gb_apu_t *a)
{
    return a->whole + (a->phase + a->whole * a->rate < CYCLE_HZ);
}

/* A finished sample goes through the capacitor at the console's output, a high-pass filter. The
 * mix is in 1/65536 here, and the full swing of 960 becomes 30720. */
GB_HOT static void sample(gb_t *gb)
{
    gb_apu_t *a = &gb->apu;
    int32_t x = a->sum * (256 / HALVES) / (int32_t)a->count * 256;
    int32_t y = x - a->capacitor;
    a->capacitor += (int32_t)((int64_t)y * a->leak >> 32);
    a->phase += a->count * a->rate - CYCLE_HZ;
    a->sum = 0;
    a->count = 0;
    a->left = sample_cycles(a);
    if (gb->pcm_count < gb->pcm_room) {
        y >>= 11;
        gb->link.pcm[gb->pcm_count++] =
            (int16_t)(y > INT16_MAX ? INT16_MAX : y < INT16_MIN ? INT16_MIN : y);
    }
}

/* Brings the APU up to the CPU's cycle. */
GB_HOT void gb_apu_sync(gb_t *gb)
{
    gb_apu_t *a = &gb->apu;
    uint32_t n = gb->now / 2 - a->at;
    if (!n)
        return;
    /* The cycle in which bit 12 falls next, counted from 1. */
    uint32_t to_step = (0x2000 - ((a->div + a->at * 4) & 0x1fff)) / 4;
    if (a->step_due) {
        a->step_due = false;
        if (a->power)
            sequencer_step(a);
    }
    a->at = gb->now / 2;
    while (n) {
        /* The sequencer's step comes first in its cycle. */
        if (to_step == 1 && a->power)
            sequencer_step(a);
        if (to_step == 1)
            to_step = 0x2000 / 4 + 1;
        uint32_t run = n;
        if (run > to_step - 1)
            run = to_step - 1;
        if (run > a->left)
            run = a->left;
        int32_t mix = a->bias * (int32_t)(run * HALVES);
        if (a->power) {
            mix -= 2 * a->gain[0] * (int32_t)pulse_run(&a->pulse[0], run);
            mix -= 2 * a->gain[1] * (int32_t)pulse_run(&a->pulse[1], run);
            mix -= 2 * a->gain[2] * (int32_t)wave_run(a, run);
            mix -= 2 * a->gain[3] * (int32_t)noise_run(&a->noise, run);
        }
        a->sum += mix;
        a->count += run;
        a->left -= run;
        to_step -= run;
        n -= run;
        if (!a->left)
            sample(gb);
    }
}

/* DIV is about to be cleared. If the sequencer's bit was set, it falls in the next cycle. */
void gb_apu_divider_reset(gb_t *gb)
{
    gb->apu.step_due |= ((gb->apu.div + gb->apu.at * 4) & 0x1000) != 0;
    gb->apu.div = (uint16_t)(0 - gb->apu.at * 4);
}

uint8_t gb_apu_read(gb_t *gb, uint16_t addr)
{
    gb_apu_t *a = &gb->apu;
    gb_apu_sync(gb);
    if (addr == 0xff76) {
        uint8_t pcm = 0;
        for (int i = 0; i < 2; i++) {
            gb_pulse_t *p = &a->pulse[i];
            if (p->on && (duties[p->duty] >> p->step & 1))
                pcm |= p->envelope.volume << (4 * i);
        }
        return pcm;
    }
    if (addr == 0xff77) {
        gb_wave_t *w = &a->wave;
        uint8_t wave = w->position & 1 ? w->sample & 15 : w->sample >> 4;
        uint8_t noise = a->noise.on && !(a->noise.lfsr & 1) ? a->noise.envelope.volume : 0;
        return (w->on ? wave >> w->shift : 0) | noise << 4;
    }
    if (addr >= 0xff30) {
        /* While playing, only the current byte is visible, and on DMG only as it is read. */
        if (!a->wave.on)
            return a->wave_ram[addr & 15];
        if (a->wave.read_now || gb->link.host.color)
            return a->wave_ram[a->wave.position >> 1];
        return 0xff;
    }
    if (addr == 0xff26)
        return (uint8_t)(0x70 | a->power << 7 | a->noise.on << 3 | a->wave.on << 2 |
                         a->pulse[1].on << 1 | a->pulse[0].on);
    return a->regs[addr - 0xff10] | read_masks[addr - 0xff10];
}

/* The channel starts from the first sample after a delay. Triggered on DMG as it reads its RAM, it garbles
 * the first bytes there with those it reads. */
static void wave_trigger(gb_apu_t *a, bool color)
{
    gb_wave_t *w = &a->wave;
    if (!color && w->on && w->timer == 1) {
        int next = ((w->position + 1) & 31) >> 1;
        if (next < 4)
            a->wave_ram[0] = a->wave_ram[next];
        else
            memcpy(a->wave_ram, a->wave_ram + (next & 12), 4);
    }
    w->on = w->dac;
    w->position = 0;
    w->timer = 2048 - w->freq + 3;
}

/* Off, the registers are cleared but for the wave RAM and on DMG the length counters. On, the sequencer
 * starts over. */
static void set_power(gb_apu_t *a, bool on, bool color)
{
    if (on == a->power)
        return;
    a->power = on;
    if (on) {
        a->step = 0;
        a->pulse[0].timer = a->pulse[1].timer = a->wave.timer = 2048;
        a->noise.timer = noise_period(&a->noise);
        return;
    }
    uint16_t lengths[4] = {a->pulse[0].length.count, a->pulse[1].length.count,
                           a->wave.length.count, a->noise.length.count};
    memset(a->regs, 0, sizeof a->regs);
    memset(a->pulse, 0, sizeof a->pulse);
    memset(&a->wave, 0, sizeof a->wave);
    memset(&a->noise, 0, sizeof a->noise);
    a->noise.lfsr = 0x7fff;
    a->noise.timer = 2;
    if (color)
        return;
    a->pulse[0].length.count = lengths[0];
    a->pulse[1].length.count = lengths[1];
    a->wave.length.count = lengths[2];
    a->noise.length.count = lengths[3];
}

void gb_apu_write(gb_t *gb, uint16_t addr, uint8_t value)
{
    gb_apu_t *a = &gb->apu;
    gb_apu_sync(gb);
    if (addr >= 0xff30) {
        if (!a->wave.on)
            a->wave_ram[addr & 15] = value;
        else if (a->wave.read_now || gb->link.host.color)
            a->wave_ram[a->wave.position >> 1] = value;
        return;
    }
    if (addr == 0xff26) {
        set_power(a, value & 0x80, gb->link.host.color != NULL);
        set_gains(a);
        return;
    }
    gb_pulse_t *p = &a->pulse[addr >= 0xff15];
    gb_noise_t *c = &a->noise;
    /* Without power only the DMG length counters can be written. */
    if (a->power)
        a->regs[addr - 0xff10] = value;
    else if (gb->link.host.color)
        return;
    else if (addr == 0xff11 || addr == 0xff16)
        value &= 0x3f;
    else if (addr != 0xff1b && addr != 0xff20)
        return;
    /* The sequencer's next step does not clock lengths. */
    bool first_half = a->step & 1;
    switch (addr & 0xff) {
    case 0x10:
        /* Leaving subtraction after the sweep has subtracted stops the channel. */
        if (p->negated && p->sweep & 8 && !(value & 8))
            p->on = false;
        p->sweep = value;
        break;
    case 0x11:
    case 0x16:
        p->duty = value >> 6;
        p->length.count = 64 - (value & 0x3f);
        break;
    case 0x12:
    case 0x17:
        p->envelope.reg = value;
        p->on &= envelope_dac(&p->envelope);
        break;
    case 0x13:
    case 0x18:
        p->freq = (p->freq & 0x700) | value;
        break;
    case 0x14:
    case 0x19:
        p->freq = (uint16_t)((p->freq & 0xff) | (value & 7) << 8);
        p->on &= length_write(&p->length, value, 64, first_half);
        if (value & 0x80)
            pulse_trigger(p);
        break;
    case 0x1a:
        a->wave.dac = value & 0x80;
        a->wave.on &= a->wave.dac;
        break;
    case 0x1b:
        a->wave.length.count = 256 - value;
        break;
    case 0x1c:
        a->wave.shift = value & 0x60 ? (value >> 5 & 3) - 1 : 4;
        break;
    case 0x1d:
        a->wave.freq = (a->wave.freq & 0x700) | value;
        break;
    case 0x1e:
        a->wave.freq = (uint16_t)((a->wave.freq & 0xff) | (value & 7) << 8);
        a->wave.on &= length_write(&a->wave.length, value, 256, first_half);
        if (value & 0x80)
            wave_trigger(a, gb->link.host.color != NULL);
        break;
    case 0x20:
        c->length.count = 64 - (value & 0x3f);
        break;
    case 0x21:
        c->envelope.reg = value;
        c->on &= envelope_dac(&c->envelope);
        break;
    case 0x22:
        c->reg = value;
        break;
    case 0x23:
        c->on &= length_write(&c->length, value, 64, first_half);
        if (value & 0x80) {
            c->on = envelope_dac(&c->envelope);
            envelope_trigger(&c->envelope);
            c->lfsr = 0x7fff;
            c->timer = noise_period(c);
        }
        break;
    default:
        break;
    }
    set_gains(a);
}

/* In a clock the capacitor keeps 0.999958 of its charge. This is 1 less that, to the power of the
 * clocks in a sample. */
static uint32_t capacitor_leak(uint32_t rate)
{
    uint64_t keep = NEVER, factor = 4294786906u;
    for (uint32_t clocks = (4 * CYCLE_HZ + rate / 2) / rate; clocks; clocks >>= 1) {
        if (clocks & 1)
            keep = keep * factor >> 32;
        factor = factor * factor >> 32;
    }
    return NEVER - (uint32_t)keep;
}

/* The boot ROM has played its chime on the first channel, which is still on at volume 0. */
void gb_apu_init(gb_t *gb, uint32_t rate)
{
    gb_apu_t *a = &gb->apu;
    a->rate = rate;
    a->div = gb->div;
    a->whole = CYCLE_HZ / rate;
    a->left = sample_cycles(a);
    a->leak = capacitor_leak(rate);
    a->noise.lfsr = 0x7fff;
    a->noise.timer = 2;
    static const uint8_t writes[][2] = {
        {0x26, 0x80}, {0x11, 0x80}, {0x12, 0xf3}, {0x25, 0xf3}, {0x24, 0x77}};
    for (size_t i = 0; i < sizeof writes / sizeof *writes; i++)
        gb_apu_write(gb, 0xff00 | writes[i][0], writes[i][1]);
    gb_pulse_t *p = &a->pulse[0];
    p->freq = 0x7c1;
    p->timer = pulse_period(p);
    p->on = true;
    p->envelope.timer = 3;
}
