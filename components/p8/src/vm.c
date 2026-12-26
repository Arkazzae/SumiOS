#include "internal.h"
#include <stdio.h>

value_t p8_real(float x)
{
    if (!(x >= -32768 && x < 32768))
        return val(NUM, x < 0 ? INT32_MIN : INT32_MAX);
    return val(NUM, (int32_t)(x * ONE));
}

value_t p8_math(int op, int32_t x, int32_t y)
{
    uint32_t a = x, b = y;
    int32_t n = 0;
    switch (op) {
    case PLUS:
        n = a + b;
        break;
    case MINUS:
        n = a - b;
        break;
    case TIMES:
        n = ((int64_t)x * y) >> 16;
        break;
    case DIVIDE:
    case IDIV:
        n = y ? (int32_t)(((int64_t)x * ONE) / y) : x < 0 ? -INT32_MAX : INT32_MAX;
        if (op == IDIV)
            n &= ~65535;
        break;
    case MOD:
        if (y && y != -1) {
            n = x % y;
            if (n && ((n < 0) != (y < 0)))
                n += y;
        }
        break;
    case POWER:
        return p8_real(powf((float)x / ONE, (float)y / ONE));
    case BAND:
        n = a & b;
        break;
    case BOR:
        n = a | b;
        break;
    case XOR:
        n = a ^ b;
        break;
    case SHL:
    case SHR: {
        int bits = (y >> 16) * (op == SHR ? -1 : 1);
        n = bits >= 32 ? 0u : bits >= 0 ? a << bits : (uint32_t)(x >> min(31, -bits));
        break;
    }
    }
    return val(NUM, n);
}

const char *p8_string(p8_t *p, value_t v, char buf[24])
{
    switch (v.type) {
    case NIL:
        return "nil";
    case STR:
        return v.n < 0 ? p->temp[-1 - v.n] : p->pool + v.n;
    case BOOL:
        return v.n ? "true" : "false";
    case TABLE:
        return "table";
    case NUM: {
        unsigned n = v.n < 0 ? 0u - v.n : (unsigned)v.n;
        unsigned fraction = ((n & 65535) * 10000 + 32768) >> 16;
        if (fraction == 10000) {
            n += ONE;
            fraction = 0;
        }
        snprintf(buf, 24, "%s%u.%04u", v.n < 0 ? "-" : "", n >> 16, fraction);
        char *end = buf + strlen(buf);
        while (end > buf && end[-1] == '0')
            *--end = 0;
        if (end > buf && end[-1] == '.')
            *--end = 0;
        return buf;
    }
    default:
        return "function";
    }
}

value_t p8_temp(p8_t *p, const char *s, size_t len)
{
    if (len >= sizeof p->temp[0])
        return fail(p, P8_FULL);
    while (p->next_string < COUNT(p->temp) && p->live[p->next_string])
        p->next_string++;
    if (p->next_string == COUNT(p->temp))
        return fail(p, P8_FULL);
    int i = p->next_string++;
    memcpy(p->temp[i], s, len);
    p->temp[i][len] = 0;
    return val(STR, -1 - i);
}

bool p8_equal(p8_t *p, value_t a, value_t b)
{
    if (a.type != b.type)
        return false;
    if (a.n == b.n)
        return true;
    if (a.type != STR)
        return false;
    char buf[24];
    return !strcmp(p8_string(p, a, buf), p8_string(p, b, buf));
}

value_t p8_get(p8_t *p, value_t table, value_t key)
{
    if (table.type != TABLE)
        return fail(p, P8_RUNTIME);
    for (unsigned i = p->tables[table.n]; i; i = p->cells[i].next) {
        if (!spend(p, 1))
            break;
        if (p8_equal(p, p->cells[i].key, key))
            return p->cells[i].value;
    }
    return (value_t){0};
}

static void release(p8_t *p, unsigned i)
{
    p->cells[i].next = p->free_cell;
    p->free_cell = i;
}

void p8_set(p8_t *p, value_t table, value_t key, value_t v)
{
    if (table.type != TABLE || key.type == NIL) {
        fail(p, P8_RUNTIME);
        return;
    }
    uint16_t *next = &p->tables[table.n];
    while (*next) {
        unsigned i = *next;
        if (!spend(p, 1))
            return;
        if (p8_equal(p, p->cells[i].key, key)) {
            if (v.type == NIL) {
                *next = p->cells[i].next;
                release(p, i);
            } else
                p->cells[i].value = v;
            return;
        }
        next = &p->cells[i].next;
    }
    if (v.type == NIL)
        return;
    if (!p->free_cell) {
        fail(p, P8_FULL);
        return;
    }
    *next = p->free_cell;
    p->free_cell = p->cells[*next].next;
    p->cells[*next] = (p8_cell_t){key, v, 0};
}

int p8_length(p8_t *p, value_t t)
{
    if (t.type == STR) {
        char buf[24];
        return (int)strlen(p8_string(p, t, buf));
    }
    if (t.type != TABLE) {
        fail(p, P8_RUNTIME);
        return 0;
    }
    int length = 0;
    for (unsigned i = p->tables[t.n]; i; i = p->cells[i].next) {
        if (!spend(p, 1))
            break;
        value_t k = p->cells[i].key;
        if (k.type == NUM && !(k.n & 65535))
            length = max(length, whole(k));
    }
    return length;
}

static void mark(p8_t *p, value_t v, int *n)
{
    if (v.type == STR && v.n < 0)
        p->live[-1 - v.n] = 1;
    else if (v.type == TABLE && !p->marked[v.n]) {
        p->pending[(*n)++] = v.n;
        p->marked[v.n] = 1;
    }
}

/* Collect only between frames. flip() can leave an entire call chain live.
 * Iterative marking also handles cycles without touching the native stack. */
static void collect(p8_t *p)
{
    memset(p->live, 0, sizeof p->live);
    memset(p->marked, 0, sizeof p->marked);
    int n = 0;
    for (unsigned i = 1; i < p->names; i++)
        mark(p, p->globals[i], &n);
    for (int i = 0; i < p->sp; i++)
        mark(p, p->stack[i], &n);
    while (n) {
        int id = p->pending[--n];
        for (unsigned i = p->tables[id]; i; i = p->cells[i].next) {
            mark(p, p->cells[i].key, &n);
            mark(p, p->cells[i].value, &n);
        }
    }
    for (unsigned i = 1; i < COUNT(p->tables); i++) {
        if (p->marked[i])
            continue;
        while (p->tables[i]) {
            int k = p->tables[i];
            p->tables[i] = p->cells[k].next;
            release(p, k);
        }
    }
    p->next_table = 1;
    p->next_string = 0;
}

static value_t binary(p8_t *p, int op, value_t a, value_t b)
{
    if (op == EQ || op == NE)
        return boolean(p8_equal(p, a, b) == (op == EQ));
    if (op == CONCAT) {
        char x[24], y[24], s[sizeof p->temp[0]];
        const char *l = p8_string(p, a, x), *r = p8_string(p, b, y);
        size_t m = strlen(l), n = strlen(r);
        if (m + n >= sizeof s)
            return fail(p, P8_FULL);
        memcpy(s, l, m);
        memcpy(s + m, r, n);
        return p8_temp(p, s, m + n);
    }
    if (op >= LT && op <= GE) {
        if (a.type != b.type || (a.type != NUM && a.type != STR))
            return fail(p, P8_RUNTIME);
        char x[24], y[24];
        int cmp = a.type == NUM ? (a.n > b.n) - (a.n < b.n)
                                : strcmp(p8_string(p, a, x), p8_string(p, b, y));
        return boolean(op == LT ? cmp < 0 : op == GT ? cmp > 0 : op == LE ? cmp <= 0 : cmp >= 0);
    }
    if (a.type != NUM || b.type != NUM)
        return fail(p, P8_RUNTIME);
    return p8_math(op, a.n, b.n);
}

static bool call(p8_t *p, int pc, int argc, int base)
{
    if ((unsigned)pc >= p->count || p->code[pc].op != ENTER)
        return false;
    int locals = p->code[pc].arg;
    if (base + locals >= (int)COUNT(p->stack))
        return false;
    int first = min(argc, p->code[pc].extra);
    memset(p->stack + base + first, 0, (locals - first) * sizeof(value_t));
    p->pc = pc + 1;
    p->base = base;
    p->sp = base + locals;
    return true;
}

static void run(p8_t *p)
{
    while (!p->error && !p->yielded && !p->stopped && spend(p, 1)) {
        if (p->sp + 2 > (int)COUNT(p->stack)) {
            fail(p, P8_FULL);
            return;
        }
        ins_t in = p->code[p->pc++];
        value_t *s = p->stack + p->sp, *locals = p->stack + p->base;
        int a = in.arg;
        switch (in.op) {
        case CONST:
            *s = val(NUM, p->constants[a]);
            p->sp++;
            break;
        case INTEGER:
            *s = num(a);
            p->sp++;
            break;
        case TEXT:
            *s = val(STR, a);
            p->sp++;
            break;
        case LITERAL:
            *s = a >= 3 ? val(FUNCTION, a - 3) : a ? boolean(a == 2) : (value_t){0};
            p->sp++;
            break;
        case GLOBAL:
            *s = p->globals[a];
            p->sp++;
            break;
        case LOCAL:
            *s = locals[a];
            p->sp++;
            break;
        case SET_GLOBAL:
            p->globals[a] = s[-1];
            p->sp--;
            break;
        case SET_LOCAL:
            locals[a] = s[-1];
            p->sp--;
            break;
        case NEW:
            while (p->next_table < COUNT(p->tables) && p->marked[p->next_table])
                p->next_table++;
            if (p->next_table >= COUNT(p->tables)) {
                fail(p, P8_FULL);
                return;
            }
            *s = val(TABLE, p->next_table++);
            p->sp++;
            break;
        case INDEX:
            s[-2] = p8_get(p, s[-2], s[-1]);
            p->sp--;
            break;
        case METHOD:
            *s = s[-1];
            s[-1] = p8_get(p, *s, val(STR, a));
            p->sp++;
            break;
        case STORE:
            p8_set(p, s[-3], s[-2], s[-1]);
            p->sp -= 3;
            break;
        case DUP:
            *s = s[-1];
            p->sp++;
            break;
        case PAIR:
            s[0] = s[-2];
            s[1] = s[-1];
            p->sp += 2;
            break;
        case POP:
            p->sp--;
            break;
        case CALL: {
            int base = p->sp - a;
            value_t *f = p->stack + base - 1;
            if (f->type == API) {
                *f = p8_call(p, f->n, f + 1, a);
                p->sp = base;
            } else if (f->type == FUNCTION) {
                if (p->depth >= (int)COUNT(p->calls)) {
                    fail(p, P8_FULL);
                    return;
                }
                int i = p->depth++;
                p->calls[i].pc = p->pc;
                p->calls[i].base = p->base;
                p->calls[i].sp = base;
                if (!call(p, f->n, a, base)) {
                    fail(p, P8_FULL);
                    return;
                }
            } else
                fail(p, P8_RUNTIME);
            break;
        }
        case RETURN: {
            value_t result = a ? s[-1] : (value_t){0};
            if (!p->depth) {
                p->sp = 0;
                p->pc = 0;
                return;
            }
            int i = --p->depth;
            p->pc = p->calls[i].pc;
            p->base = p->calls[i].base;
            p->sp = p->calls[i].sp;
            p->stack[p->sp - 1] = result;
            break;
        }
        case JUMP:
            p->pc = a;
            break;
        case FALSE_JUMP:
            if (!truth(s[-1]))
                p->pc = a;
            p->sp--;
            break;
        case AND:
        case OR:
            if (truth(s[-1]) == (in.op == OR))
                p->pc = a;
            else
                p->sp--;
            break;
        case NEG:
            s[-1] = val(NUM, 0u - s[-1].n);
            break;
        case BNOT:
            s[-1] = val(NUM, ~s[-1].n);
            break;
        case NOT:
            s[-1] = boolean(!truth(s[-1]));
            break;
        case LEN:
            s[-1] = num(p8_length(p, s[-1]));
            break;
        case FOR_TEST:
            *s = boolean(locals[a + 2].n >= 0 ? locals[a].n <= locals[a + 1].n
                                              : locals[a].n >= locals[a + 1].n);
            p->sp++;
            break;
        case ITERATE: {
            value_t *it = locals + a;
            int index = whole(it[1]);
            if (!index || p8_equal(p, p8_get(p, it[0], it[1]), it[2]))
                index++;
            it[1] = num(index);
            it[2] = p8_get(p, it[0], it[1]);
            *s = boolean(it[2].type != NIL);
            p->sp++;
            break;
        }
        default:
            s[-2] = binary(p, in.op, s[-2], s[-1]);
            p->sp--;
            break;
        }
    }
}

p8_result_t p8_frame(p8_t *p, uint8_t buttons, int16_t pcm[P8_SAMPLES], size_t *samples)
{
    if (samples)
        *samples = 0;
    if (p->error || p->stopped)
        return p->error;
    p->budget = BUDGET;
    p->buttons = buttons;
    p->pressed = 0;
    for (int i = 0; i < 6; i++) {
        if (!(buttons & (1 << i))) {
            p->held[i] = 0;
            continue;
        }
        int delay = 15 * (p->fps / 30), interval = 4 * (p->fps / 30);
        if (!p->held[i] || p->held[i] >= delay) {
            p->pressed |= 1 << i;
            if (p->held[i])
                p->held[i] -= interval;
        }
        p->held[i]++;
    }
    p->yielded = false;
    while (p->phase < 4 && !p->error && !p->stopped) {
        if (!p->pc) {
            int entry = 0;
            if (p->phase) {
                p->fps = p->globals[p->hooks[UPDATE60]].type == FUNCTION ? 60 : 30;
                int hook = p->phase == 1   ? INIT
                           : p->phase == 3 ? DRAW
                           : p->fps == 60  ? UPDATE60
                                           : UPDATE;
                value_t f = p->globals[p->hooks[hook]];
                if (f.type == NIL) {
                    p->phase++;
                    continue;
                }
                if (f.type != FUNCTION)
                    return p->error = P8_RUNTIME;
                entry = f.n;
            }
            if (!call(p, entry, 0, 0))
                return p->error = P8_FULL;
        }
        run(p);
        if (p->yielded)
            break;
        p->phase++;
    }
    if (p->error)
        return p->error;
    if (p->phase == 4)
        p->phase = 2;
    /* A cart can replace _update60 while running. Keep both clocks in
     * sixtieths so the partial sample survives a change of frame rate. */
    unsigned ticks = p->fps == 60 ? 1 : 2;
    p->ticks += ticks;
    p->samples += P8_RATE * ticks;
    unsigned count = p->samples / 60;
    p->samples %= 60;
    p8_audio(p, pcm, count);
    if (samples)
        *samples = count;
    if (p->next_table > 1 || p->next_string)
        collect(p);
    return P8_OK;
}
