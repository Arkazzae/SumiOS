#include "api.h"
#include <stdlib.h>

int p8_api(const char *s)
{
#define NAME(name) #name,
    static const char *const functions[] = {P8_FUNCTIONS(NAME)};
#undef NAME
    for (unsigned i = 0; i < COUNT(functions); i++)
        if (!strcmp(functions[i], s))
            return i;
    return -1;
}

static value_t read_bytes(p8_t *p, unsigned at, unsigned n)
{
    uint32_t result = 0;
    for (unsigned i = 0; i < n; i++)
        result |= (uint32_t)p->ram[(at + i) & 32767] << (8 * i);
    return n == 4 ? val(NUM, result) : num(result);
}

static void write_bytes(p8_t *p, unsigned at, unsigned n, value_t v)
{
    uint32_t bits = n == 4 ? v.n : whole(v);
    for (unsigned i = 0; i < n; i++) {
        unsigned addr = (at + i) & 32767;
        p->ram[addr] = (uint8_t)(bits >> (8 * i));
        if (addr >= P8_DATA && addr < P8_DATA + P8_SAVE)
            p->dirty = true;
    }
}

static value_t list(p8_t *p, int id, const value_t *v, int argc)
{
    value_t t = V(0);
    int size = p8_length(p, t);
    if (p->error)
        return (value_t){0};
    if (id == A_count && argc < 2)
        return num(size);
    if (id == A_add) {
        int at = argc > 2 ? bound(I(2), 1, size + 1) : size + 1;
        for (int i = size; i >= at && !p->error; i--)
            p8_set(p, t, num(i + 1), p8_get(p, t, num(i)));
        p8_set(p, t, num(at), V(1));
        return V(1);
    }
    int at = argc > 1 ? I(1) : size;
    if (id != A_deli) {
        int n = 0;
        for (at = 1; at <= size && !p->error; at++) {
            if (p8_equal(p, p8_get(p, t, num(at)), V(1))) {
                n++;
                if (id == A_del)
                    break;
            }
        }
        if (id == A_count)
            return num(n);
    }
    if (at < 1 || at > size)
        return (value_t){0};
    value_t result = p8_get(p, t, num(at));
    for (int i = at; i < size && !p->error; i++)
        p8_set(p, t, num(i), p8_get(p, t, num(i + 1)));
    p8_set(p, t, num(size), (value_t){0});
    return result;
}

value_t p8_call(p8_t *p, int id, const value_t *v, int argc)
{
    if (!spend(p, 5))
        return (value_t){0};
    if (id <= A_fillp)
        return p8_graphics(p, id, v, argc);
    int32_t x = N(0), y = N(1), z = N(2);
    int a = I(0), b = I(1), c = I(2);
    char buf[24];
    switch (id) {
    case A_btn:
    case A_btnp: {
        int bits = id == A_btn ? p->buttons : p->pressed;
        return !argc ? num(bits) : boolean(!b && (unsigned)a < 6 && (bits & (1 << a)));
    }
    case A_time:
    case A_t:
        return val(NUM, (uint64_t)p->ticks * ONE / 60);
    case A_stat:
        if (a == 7)
            return num(p->fps);
        if (a == 1)
            return val(NUM, (BUDGET - p->budget) * (int64_t)ONE / BUDGET);
        if (a >= 16 && a < 20)
            return num(p->voice[a - 16].id);
        if (a == 24)
            return num(p->pattern);
        return num(0);
    case A_flip:
        p->yielded = true;
        break;
    case A_stop:
        p->stopped = true;
        break;
    case A_sfx:
        p8_sfx(p, a, argc > 1 ? b : -1, c, I(3));
        break;
    case A_music:
        p8_music(p, argc ? a : -1);
        break;
    case A_cartdata:
        return boolean(p->saved);
    case A_dget:
        return (unsigned)a < 64 ? read_bytes(p, P8_DATA + 4 * a, 4) : num(0);
    case A_dset:
        if ((unsigned)a < 64)
            write_bytes(p, P8_DATA + 4 * a, 4, V(1));
        break;
    case A_peek:
    case A_peek2:
    case A_peek4:
        return read_bytes(p, a, 1u << (id - A_peek));
    case A_poke:
    case A_poke2:
    case A_poke4: {
        unsigned n = 1u << (id - A_poke);
        for (int i = 1; i < argc; i++)
            write_bytes(p, a + (i - 1) * n, n, v[i]);
        break;
    }
    case A_memset:
    case A_memcpy:
        if (a < 0 || c <= 0 || a + c > 32768 || !spend(p, c / 8))
            break;
        if (id == A_memset)
            memset(p->ram + a, b, c);
        else if (b >= 0 && b + c <= 32768)
            memmove(p->ram + a, p->ram + b, c);
        if (a < P8_DATA + P8_SAVE && a + c > P8_DATA)
            p->dirty = true;
        break;
    case A_flr:
        return num(a);
    case A_ceil:
        return num(a + !!(x & 65535));
    case A_abs:
        return val(NUM, x < 0 ? 0u - x : (uint32_t)x);
    case A_min:
        return val(NUM, min(x, y));
    case A_max:
        return val(NUM, max(x, y));
    case A_mid:
        return val(NUM, bound(y, min(x, z), max(x, z)));
    case A_sgn:
        return num(x < 0 ? -1 : 1);
    case A_sin:
    case A_cos: {
        float angle = (x & 65535) * (6.28318530718f / ONE);
        return p8_real(id == A_sin ? -sinf(angle) : cosf(angle));
    }
    case A_atan2: {
        float angle = atan2f(-(float)y, (float)x) / 6.28318530718f;
        return p8_real(angle < 0 ? 1 + angle : angle);
    }
    case A_sqrt:
        return p8_real(sqrtf((float)max(0, x) / ONE));
    case A_rnd: {
        p->seed = p->seed * 1664525u + 1013904223u;
        if (V(0).type == TABLE) {
            unsigned n = p8_length(p, v[0]);
            return n ? p8_get(p, v[0], num(1 + p->seed % n)) : (value_t){0};
        }
        return val(NUM, ((int64_t)(p->seed >> 16) * (argc ? x : ONE)) >> 16);
    }
    case A_srand:
        p->seed = x;
        break;
    case A_band:
    case A_bor:
    case A_bxor:
        return p8_math(BAND + id - A_band, x, y);
    case A_bnot:
        return val(NUM, ~x);
    case A_shl:
    case A_shr:
        return p8_math(id == A_shl ? SHL : SHR, x, y);
    case A_lshr:
        return val(NUM, (unsigned)b < 32 ? (uint32_t)x >> b : 0);
    case A_add:
    case A_del:
    case A_deli:
    case A_count:
        return list(p, id, v, argc);
    case A_type: {
        static const char *const names[] = {"nil",   "number",   "boolean", "string",
                                            "table", "function", "function"};
        const char *s = names[V(0).type];
        return p8_temp(p, s, strlen(s));
    }
    case A_tostr: {
        const char *s = p8_string(p, V(0), buf);
        return p8_temp(p, s, strlen(s));
    }
    case A_tonum: {
        const char *s = p8_string(p, V(0), buf);
        char *end;
        float f = strtof(s, &end);
        if (end != s && !*end)
            return p8_real(f);
        break;
    }
    case A_sub:
    case A_ord: {
        const char *s = p8_string(p, V(0), buf);
        int n = (int)strlen(s);
        int start = argc > 1 ? b < 0 ? n + b : b - 1 : 0;
        if (id == A_ord) {
            if (start >= 0 && start < n)
                return num((unsigned char)s[start]);
            break;
        }
        int end = argc > 2 ? c < 0 ? n + c + 1 : c : n;
        start = bound(start, 0, n);
        return p8_temp(p, s + start, bound(end, start, n) - start);
    }
    case A_chr: {
        char s[96];
        if (argc >= (int)sizeof s)
            return fail(p, P8_FULL);
        for (int i = 0; i < argc; i++)
            s[i] = (char)whole(v[i]);
        return p8_temp(p, s, argc);
    }
    }
    return (value_t){0};
}
