// Objects and arrays.
const o = {a: 1, b: {c: [1, 2, {d: 'deep'}]}, 'e-f': 2, 5: 'five', 1: 'one'};
print(o.a, o.b.c[2].d, o['e-f'], o[5], o[1], Object.keys(o), 'a' in o, 'z' in o, delete o.a, 'a' in o, o.a);
o.new = 1; o.b.c.push(4); print(o.new, o.b.c.length, o.b.c);
const {b: {c: [first, ...others]}, missing = 'dflt', ...rest} = o;
print(first, others.length, missing, Object.keys(rest));
let x, y, obj = {}; [x, y] = [1, 2]; [x, y] = [y, x]; ({p: obj.q, r: obj['s']} = {p: 1, r: 2}); [obj.t, ...obj.u] = 'xyz'; print(x, y, obj.q, obj.s, obj.t, obj.u);
const {length} = 'hello', {[`k${1}`]: k1, 0: zero} = {k1: 'v1', 0: 'z'}; print(length, k1, zero);
const sp = {...{a: 1, b: 2}, b: 3, ...null, ...'hi', ...[9]}; print(Object.keys(sp), sp.b, sp[0], sp[1]);
const a = [3, 1, 2]; a[5] = 9; print(a.length, a[4], a, 3 in a, 5 in a); a.length = 2; print(a, a.length); a[a.length] = 7; print(a);
print(a.indexOf(1), a.includes(7), a.slice(1), a.slice(-1), a.concat([1, [2]], 3), a.join('-'), a.reverse(), a.pop(), a.shift(), a.unshift(5, 6), a);
const b = [1, 2, 3, 4, 5]; print(b.splice(1, 2), b, b.splice(1, 0, 'x', 'y'), b, b.splice(-1), b, b.splice(0), b.length);
print([1, 2, 3].map(x => x * 2), [1, 2, 3].filter(x => x & 1), [1, 2, 3].reduce((a, b) => a + b), [1, 2].reduce((a, b) => a + b, 'i')); [1, 2].forEach((x, i, all) => print(x, i, all.length));
for (const k in {x: 1, y: 2}) print(k); for (const k in [7, 8]) print(k, typeof k); for (const k in 'ab') print(k); for (const k in null) print('never');
function Par() { this.own = 1 } Par.prototype.inh = 2; const ks = []; for (const k in new Par()) ks.push(k); print(ks);
const del = {a: 1, b: 2, c: 3}; for (const k in del) { print(k); delete del.b; del.z = 1 }
const big = {}; for (let i = 0; i < 100; i++) big['k' + i] = i; let sum = 0; for (const k in big) sum += big[k]; print(sum, big.k50, Object.keys(big).length); for (let i = 0; i < 90; i++) delete big['k' + i]; big.n = 1; print(Object.keys(big), big.k95, big.k5);
print(Object.entries({a: 1, b: 2}), Object.values({a: 1, b: 2}), Object.assign({a: 1}, {b: 2}, null, {a: 3}).a);
const fz = Object.freeze({a: 1, n: {}}); fz.a = 2; fz.b = 3; delete fz.a; fz.n.x = 1; print(fz.a, fz.b, fz.n.x, Object.isFrozen(fz), Object.isFrozen({})); (() => { 'use strict'; try { fz.a = 3 } catch (e) { print(e.name) } })();
const dp = {}; Object.defineProperty(dp, 'h', {value: 1}); Object.defineProperty(dp, 'g', {get() { return this.h + 1 }, enumerable: true, configurable: true}); dp.h = 5; print(dp.h, dp.g, Object.keys(dp), delete dp.h, delete dp.g, dp.g);
const ds = Object.getOwnPropertyDescriptor({get a() { return 1 }}, 'a'), d2 = Object.getOwnPropertyDescriptor([1], 'length'); print(typeof ds.get, ds.set, ds.enumerable, d2.value, d2.writable, d2.enumerable);
const cr = Object.create({up: 1}, {own: {value: 2, enumerable: true}}); print(cr.up, cr.own, cr.hasOwnProperty('up'), cr.hasOwnProperty('own'), Object.getPrototypeOf(Object.create(null)));
print({}.toString(), [].toString(), (() => {}).toString(), (function f(a) { return a }).toString(), Object.prototype.toString.call([]), Object.prototype.toString.call(null), toString.call(1));
const sy = Symbol('s'), so = {[sy]: 1, t: 2}; print(so[sy], Object.keys(so), sy.toString(), sy.description, sy in so, {...so}[sy]);
print([[1, 2], [3]].length, [..."ab"].entries().next().value, Array(3).length, Array(1, 2), new Array(2).length, Array.isArray([]), Array.isArray({length: 0}));
let chain = {f() { this.n = (this.n || 0) + 1; return this }}; print(chain.f().f().f().n);
const g = {get [`comp${1}`]() { return 'cg' }}; print(g.comp1); print([1, 2, 3].length = 5, [3, 4][1], [[1, 2, 3][1]][0]);
var gl = 5; globalThis.gm = 6; print(gl, gm, globalThis.gl, delete globalThis.gm, typeof gm); undeclared = 4; print(undeclared, delete globalThis.undeclared);
print('abc'.indexOf('c'), 'abcabc'.indexOf('c', 3), 'żółw'.indexOf('w'), 'abc'.slice(-2), 'abc'.substring(2, 0), 'a,b,,c'.split(','), 'abc'.split(''), 'abc'.split(), 'a-b'.split('-', 1), 'x'.charAt(3) === '', 'żółw'.slice(1, 3));
var nested = {a: [{b: {c: [[1, 2], [3, {d: 4}]]}}]}; print(nested.a[0].b.c[1][1].d); nested.a[0].b.c[1][1].d += 5; print(nested.a[0].b.c[1][1].d); nested.a[0].b.c[0][1]++; print(nested.a[0].b.c[0]);
print([10, 9, 1].toString(), [undefined, null, NaN, -0].join(), [[], [[]], [1, [2]]].join(';'), [true, 1.5, 'x'].join(''), ['ż', 'ó'].join('ł'));
const num = {}; num[5] = 1; num[5] = 2; num[5]++; num[10] = 'ten'; num[2] = 'two'; num.a = 0; num[7] = 1; delete num[7]; Object.defineProperty(num, 6, {value: 3}); num[6] = 4; Object.defineProperty(num, 3, {get() { return this.a++ }, enumerable: true}); print(num[5], num[6], num[3], num[3], Object.keys(num)); for (const k in num) print(k, num[k]);
const ids = {}; for (let i = 0; i < 300; i++) ids[i * 7 % 300] = i; let order = 0; for (const k in ids) order = order * 31 % 65521 + ids[k] + +k; print(order, Object.keys(ids).length, ids[299]);
print(Object.values([5, 6]), Object.entries('ab').join(';'), Object.keys({...[7, 8]}), Object.assign([1], [2, 3]), {...'xy'}[1]); let holes = []; holes.length = 9; holes[7] = 1; print(holes.join('-'), holes.indexOf(undefined), holes.includes(undefined), holes.concat(holes).length, Object.keys(holes), 3 in holes);
const round = [1, [2], {}]; round[3] = round; round[1][1] = round; print(round, round.join('-'), String(round), [round, round].join(';')); try { [{toString() { throw 1 }}, round].join() } catch (e) { print(e, round) }
