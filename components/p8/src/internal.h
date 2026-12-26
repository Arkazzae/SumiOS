#pragma once
#include "p8/p8.h"
#include <math.h>
#include <string.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
typedef p8_value_t value_t;
typedef p8_ins_t ins_t;
enum { NIL, NUM, BOOL, STR, TABLE, FUNCTION, API };
enum { INIT, UPDATE, UPDATE60, DRAW };
enum {
    CONST,
    INTEGER,
    TEXT,
    LITERAL,
    GLOBAL,
    LOCAL,
    SET_GLOBAL,
    SET_LOCAL,
    NEW,
    INDEX,
    STORE,
    DUP,
    PAIR,
    POP,
    CALL,
    ENTER,
    RETURN,
    JUMP,
    FALSE_JUMP,
    AND,
    OR,
    NEG,
    NOT,
    LEN,
    BNOT,
    PLUS,
    MINUS,
    TIMES,
    DIVIDE,
    IDIV,
    MOD,
    POWER,
    CONCAT,
    EQ,
    NE,
    LT,
    GT,
    LE,
    GE,
    BAND,
    BOR,
    XOR,
    SHL,
    SHR,
    FOR_TEST,
    ITERATE,
    METHOD
};
enum { ONE = 65536, BUDGET = 120000 };
static inline value_t val(int type, int32_t n)
{
    return (value_t){n, type};
}
static inline value_t num(int n)
{
    return val(NUM, (uint32_t)n << 16);
}
static inline value_t boolean(bool b)
{
    return val(BOOL, b);
}
static inline bool truth(value_t v)
{
    return v.type != NIL && (v.type != BOOL || v.n);
}
static inline int whole(value_t v)
{
    return v.n >> 16;
}
static inline int min(int a, int b)
{
    return a < b ? a : b;
}
static inline int max(int a, int b)
{
    return a > b ? a : b;
}
static inline int bound(int n, int lo, int hi)
{
    return min(max(n, lo), hi);
}
static inline value_t fail(p8_t *p, p8_result_t reason)
{
    if (!p->error)
        p->error = reason;
    return (value_t){0};
}
static inline bool spend(p8_t *p, int cost)
{
    if (p->budget < cost) {
        fail(p, P8_BUDGET);
        return false;
    }
    p->budget -= cost;
    return true;
}
bool p8_png(p8_t *p, size_t size);
void p8_compile(p8_t *p);
int p8_api(const char *s);
value_t p8_call(p8_t *p, int id, const value_t *v, int argc);
value_t p8_math(int op, int32_t x, int32_t y);
value_t p8_real(float x);
const char *p8_string(p8_t *p, value_t v, char buf[24]);
value_t p8_temp(p8_t *p, const char *s, size_t len);
value_t p8_get(p8_t *p, value_t table, value_t key);
void p8_set(p8_t *p, value_t table, value_t key, value_t v);
bool p8_equal(p8_t *p, value_t a, value_t b);
int p8_length(p8_t *p, value_t t);
void p8_palette(p8_t *p);
void p8_sfx(p8_t *p, int id, int channel, int offset, int length);
void p8_music(p8_t *p, int pattern);
void p8_audio(p8_t *p, int16_t *out, int samples);
