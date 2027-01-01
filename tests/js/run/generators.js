const q = (...a) => print(a.map(v => typeof v === 'string' ? v : v instanceof Error ? v.name + ': ' + v.message : typeof v === 'function' ? 'f' : JSON.stringify(v)).join(' | '));
const step = (i, how, v) => { try { q(how, i[how](v)) } catch (e) { q(how + ' threw', e) } };
function* three(a, b = a + 1) { const x = yield a; const y = yield [x, b]; return x + y }
let i = three(1); step(i, 'next', 'not heard'); step(i, 'next', 5); step(i, 'next', 6); step(i, 'next', 7); step(i, 'return', 8); step(i, 'throw', new Error('over'));
i = three(1); step(i, 'return', 1); step(i, 'next'); i = three(1); step(i, 'throw', 'early'); step(i, 'next');
q([...three(1)], Array.from(three(3)), Math.max(...three(4)), i[Symbol.iterator]() === i, typeof i.next, three.constructor === undefined, i instanceof three, Object.prototype.hasOwnProperty.call(i, 'next'));
const [p, ...r] = three(7); q(p, r); const [o] = three(8); q(o);
// try, catch and finally around yield
function* careful() { try { yield 1; yield 2 } catch (e) { q('caught', e); yield 3 } finally { q('finally'); yield 4; q('behind') } yield 5 }
for (const how of ['next', 'throw', 'return']) { i = careful(); step(i, 'next'); step(i, how, how); for (let k = 0; k < 4; k++) step(i, 'next') }
function* nested() { try { try { yield 1 } finally { yield 2 } } finally { yield 3 } }
i = nested(); i.next(); step(i, 'return', 'r'); step(i, 'next'); step(i, 'next'); step(i, 'next');
i = nested(); i.next(); step(i, 'throw', 'a'); step(i, 'throw', 'b'); step(i, 'next'); step(i, 'next');
function* keeps() { while (true) try { yield 1 } finally { continue } } i = keeps(); i.next(); step(i, 'return', 1); step(i, 'next');
function* fails() { yield 1; null.x } i = fails(); i.next(); step(i, 'next'); step(i, 'next');
// loops that stop early tell it
function* tells(n) { try { for (let k = 0; k < n; k++) yield k } finally { q('told') } }
for (const v of tells(5)) { if (v > 1) break; q(v) } for (const v of tells(2)) q(v);
out: for (const a of tells(3)) for (const b of tells(3)) { if (b) continue out; if (a) break out; q(a, b) }
(() => { for (const v of tells(3)) return v })(); const [only] = tells(3); const [x1, x2, x3] = tells(2); q(only, x1, x2, x3);
// yield*
function* inner(n) { try { yield n; yield n + 1; return 'result' } finally { q('inner ends') } }
function* outer() { const v = yield* inner(1); q('v', v); yield* [7, 8]; yield* 'żó'; q(yield* []); return yield* inner(3) }
q([...outer()]); i = outer(); i.next(); step(i, 'return', 'stop'); step(i, 'next');
function* tree(t) { if (!t) return; yield* tree(t[0]); yield t[1]; yield* tree(t[2]) } q([...tree([[[, 1], 2], 3, [[, 4], 5]])]);
i = (function* () { yield* {[Symbol.iterator]() { let n = 0; return {next: () => ({value: n++, done: n > 3}), return(v) { q('return asked'); return {value: 5, done: true} }} }} })(); i.next(); step(i, 'next'); step(i, 'return', 5);
// where yield can stand
function* places() {
    q('sum', (yield 1) + (yield 2) * (yield 3)); q([yield, yield 'b'], {a: yield 'c', [yield 'd']: yield 'e'}, `${yield 'f'}`);
    const {a = yield 'default'} = {}; q(a, (yield 1) ? yield 2 : yield 3, Math.max(yield, yield, 5)); let n = 1; n += yield n; q(n);
    for (let k = yield 'from'; k < (yield 'to'); k += 2) q('k', k); switch (yield 'switch') { case yield 'case': q('same'); break; default: q('other') } return yield yield 'last'
}
i = places(); for (let k = 0, v = {}; !v.done; k++) { v = i.next(k); q(v) }
// methods, this, arguments, closures, scope
class C { constructor() { this.list = [1, 2, 3] } *[Symbol.iterator]() { for (const v of this.list) yield v * 2 } static *all() { yield this.name } *pairs() { let k = 0; yield* this.list.map(v => [k++, v]) } }
q([...new C], [...C.all()], [...new C().pairs()], new Map(new C().pairs()).get(2), new Set(new C).size);
const g = {*a() { yield this.b }, b: 1, 'x': function* () { yield arguments.length; yield arguments[1] }, *'c d'() { yield 2 }, *[`e${1}`]() { yield 3 }};
q([...g.a(), ...g.x(5, 6), ...g['c d'](), ...g.e1()]);
function* closes() { for (let k = 0; k < 3; k++) { let m = k * 10; yield () => k + m++ } } const fs = [...closes()]; q(fs.map(f => f()), fs.map(f => f()));
function* count() { let n = 0; for (;;) { const r = yield n++; if (r) n = r } } i = count(); q(i.next().value, i.next().value, i.next(10).value, i.next().value);
function* deep(n) { if (n) yield* deep(n - 1); yield n } q([...deep(12)].length);
three.prototype.more = function () { return 'more' }; q(three(1).more()); const bound = three.bind(null, 9); q([...bound()]);
function* takes(n, it) { let k = 0; for (const v of it) { if (k++ >= n) return; yield v } } function* maps(f, it) { for (const v of it) yield f(v) } q([...takes(4, maps(v => v * v, count()))]);
// an old way to write async
const run = g => new Promise((ok, no) => { const i = g(), go = (how, v) => { let r; try { r = i[how](v) } catch (e) { return no(e) } r.done ? ok(r.value) : Promise.resolve(r.value).then(v => go('next', v), e => go('throw', e)) }; go('next') });
run(function* () { const a = yield 1, b = yield Promise.resolve(2); try { yield Promise.reject('no') } catch (e) { q(a, b, e) } return 'run' }).then(q);
