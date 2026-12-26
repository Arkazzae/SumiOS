#pragma once
#include "internal.h"

// clang-format off
#define P8_FUNCTIONS(X) \
 X(cls) X(color) X(cursor) X(pset) X(pget) X(line) X(rect) X(rectfill) X(circ) X(circfill) \
 X(oval) X(ovalfill) X(print) X(camera) X(clip) X(pal) X(palt) X(spr) X(sspr) X(sget) X(sset) \
 X(mget) X(mset) X(fget) X(fset) X(map) X(mapdraw) X(fillp) \
 X(btn) X(btnp) X(time) X(t) X(stat) X(flip) X(stop) X(sfx) X(music) X(cartdata) X(dget) X(dset) \
 X(peek) X(peek2) X(peek4) X(poke) X(poke2) X(poke4) X(memset) X(memcpy) \
 X(flr) X(ceil) X(abs) X(min) X(max) X(mid) X(sgn) X(sin) X(cos) X(atan2) X(sqrt) X(rnd) X(srand) \
 X(band) X(bor) X(bxor) X(bnot) X(shl) X(shr) X(lshr) X(add) X(del) X(deli) X(count) \
 X(type) X(tostr) X(tonum) X(sub) X(ord) X(chr) X(printh) X(menuitem)
// clang-format on
#define ID(name) A_##name,
enum { P8_FUNCTIONS(ID) };
#undef ID

#define V(i) ((i) < argc ? v[i] : (value_t){0})
#define N(i) ((i) < argc ? v[i].n : 0)
#define I(i) (N(i) >> 16)
#define B(i) ((i) < argc && truth(v[i]))
value_t p8_graphics(p8_t *p, int id, const value_t *v, int argc);
