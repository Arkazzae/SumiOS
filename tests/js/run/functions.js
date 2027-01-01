// Functions, closures, arguments and what `this` is.
function add(a, b) { return a + b }
print(add(1, 2), add(1), add(1, 2, 3), add.name, add.length);
const counter = () => { let n = 0; return {up: () => ++n, down: () => --n, get n() { return n }} };
const c = counter(), d = counter();
c.up(); c.up(); d.down();
print(c.n, d.n);
print((function () { return typeof this })(), (function () { 'use strict'; return typeof this })(), (() => typeof this)());
const o = {x: 5, f() { return this.x }, g: () => typeof this, h: function () { return (() => this.x)() }, 'two words'() { return 2 }, 12: 'n', ['c' + 1]: 3};
print(o.f(), o.g(), o.h(), (o.f)(), (0, o.f)(), o['two words'](), o[12], o['12'], o.c1);
function defaults(a, b = a + 1, {c, d = 4} = {}, [e, , f = 6] = [5], ...g) { return [a, b, c, d, e, f, g.length, g] }
print(defaults(1), defaults(1, undefined, {c: 3}, [7, 8, 9], 10, 11));
print(defaults.length, ((...a) => a.length)(1, 2, 3), (function (a, b = 1, c) {}).length);
function args() { arguments[0] = 9; return [arguments.length, arguments[0], arguments[1], typeof arguments, (() => arguments[2])()] }
print(args(1, 2, 3));
function outer() { return inner(); function inner() { return 'hoisted' } }
print(outer(), typeof later, later2()); var later = 1; function later2() { return typeof later }
const fact = function me(n) { return n < 2 ? 1 : n * me(n - 1) };
print(fact(10), fact(20), fact(25));
const fib = n => n < 2 ? n : fib(n - 1) + fib(n - 2);
print(fib(18));
var fs = [];
for (var i = 0; i < 3; i++) fs.push(() => i);
for (let j = 0; j < 3; j++) fs.push(() => j);
for (const k of [7, 8]) fs.push(() => k);
for (const k in {a: 1, b: 2}) fs.push(() => k);
print(fs.map(f => f()));
{ let a = 1; { let a = 2; fs.push(() => a) } fs.push(() => a) }
print(fs[fs.length - 2](), fs[fs.length - 1]());
print(add.call(null, 4, 5), add.apply(null, [6, 7]), add.bind(null, 8)(9), add.call.call(add, 0, 1, 2), add.apply(0, {length: 2, 0: 'a', 1: 'b'}));
print(Math.max.apply(null, [3, 9, 4]), Math.max(...[1, 2], 7, ...[5]), [...'héllo'].length, [...[1, 2], ...'ab', 3]);
function F(x) { this.x = x; if (x > 5) return {x: 'other'} }
F.prototype.get = function () { return this.x };
print(new F(3).get(), new F(9).x, new F(1) instanceof F, new F(8) instanceof F, F.prototype.constructor === F);
function T() { return new.target === T } 
print(typeof new T(), T());
const B = F.bind(null, 4); print(new B().x, new B() instanceof F);
print((a => b => c => a + b + c)(1)(2)(3), (() => ({a: 1}))().a, (() => {})());
let shadow = 1; { shadow; let inner = shadow + 1; print(inner) } (function (shadow) { print(shadow) })(7);
print(typeof (function () {}).prototype, (() => {}).prototype, typeof (class {}).prototype);
var self = this; print(self === globalThis, typeof globalThis.add, globalThis.later);
function swap(a, b) { [a, b] = [b, a]; return [a, b] } print(swap(1, 2));
print((function (a, a) { return a })(1, 2), (function () { return a; var a = 1 })(), (function (x) { var x; return x })(5));
label: for (let a = 0; a < 3; a++) { for (let b = 0; b < 3; b++) { if (b == 1) continue label; if (a == 2) break label; print(a, b) } }
let r = 0; do { r++; if (r == 3) continue; if (r > 5) break } while (r < 10); print(r);
let w = 0; while (true) { if (++w > 4) break } print(w);
for (let a = 0, b = 10; a < b; a += 3, b -= 3) print(a, b);
function sw(x) { let r = ''; switch (x) { case 1: r += 'one'; case 2: r += 'two'; break; default: r += 'def'; case 3: r += 'three'; break; case 'a': { let q = 'block'; r = q } } return r }
print(sw(1), sw(2), sw(3), sw(4), sw('a'));
switch (3) { case 1: print('no') } switch (1) { default: print('only') } switch (2) { case 2: let zz = 5; print(zz) }
print(eval2(3)); function eval2(x) { if (x) { function inBlock() { return 'b' } } return inBlock() }
print(((a, {b}) => a + b)(1, {b: 2}), (([a, [b]]) => a + b)([1, [2]]), (async => async + 1)(1), (of => of)(2));
var let_ = 1, async = 2, of = 3, get = 4, set = 5, static_ = 6; print(let_ + async + of + get + set);
