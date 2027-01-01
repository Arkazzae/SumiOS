// Errors, finally and what leaves it.
function t(f) { try { return f() } catch (e) { return e.name + ': ' + e.message } }
print(t(() => missing), t(() => null.x), t(() => undefined.x), t(() => null.f()), t(() => (void 0)[0]), t(() => { const c = 1; c = 2 })); print((() => { try { x; let x } catch (e) { return e.name } })());
print(t(() => { throw new Error('mine') }), t(() => { throw new RangeError('r') }), t(() => new Array(-1)), t(() => Symbol() + 1), t(() => 1 in 'a').slice(0, 30));
for (const f of [() => ({}).f(), () => 5(), () => new 5(), () => { null.x = 1 }, () => [...1], () => { const [a] = {} }, () => { const {a} = null }, () => new (() => {})(), () => { 'use strict'; undeclaredx = 1 }, () => ({}) instanceof 5]) try { f(); print('no') } catch (e) { print(e.name) }
function fin(how) { const log = []; const r = (() => { try { log.push('try'); if (how == 1) return 'ret'; if (how == 2) throw 'thr'; log.push('end') } catch (e) { log.push('catch ' + e); if (how == 2) return 'fromcatch' } finally { log.push('fin') } return 'after' })(); return log.concat(r).join() }
print(fin(0), fin(1), fin(2));
print((() => { try { return 1 } finally { return 2 } })(), (() => { for (;;) { try { return 1 } finally { break } } return 3 })(), (() => { l: try { return 1 } finally { break l } return 4 })());
print((() => { let n = 0; for (let i = 0; i < 5; i++) { try { if (i == 1) continue; if (i == 3) break; n += 10 } finally { n++ } } return n })());
print((() => { try { try { throw 1 } finally { print('inner') } } catch (e) { return 'outer ' + e } })());
print((() => { try { throw 1 } catch { return 'nobinding' } })(), (() => { try { throw {a: 1, b: [2]} } catch ({a, b: [c]}) { return a + c } })());
print((() => { let x = 1; try { return x } finally { x = 2 } })(), (() => { try { } finally { return 'f' } })());
try { try { throw new Error('one') } finally { throw new Error('two') } } catch (e) { print(e.message) }
try { try { throw 'a' } catch (e) { throw e + 'b' } } catch (e) { print(e) }
const deep = n => { if (n) { try { deep(n - 1) } finally { cnt++ } } else throw 'bottom' }; let cnt = 0; try { deep(50) } catch (e) { print(e, cnt) }
const rec = () => rec() + 1; print(t(() => { try { rec() } catch (e) { return e instanceof RangeError } }));
print(new Error('m').toString(), new TypeError().toString(), Error('no new').message, new Error('c', {cause: 5}).cause, Object.keys(new Error('x')), 'message' in new Error(), new Error().hasOwnProperty('message'));
let e1 = new Error('x'); e1.name = 'Custom'; e1.code = 5; print(String(e1), e1.code, e1 instanceof Error);
function gen() { try { for (const x of [1, 2, 3]) { try { if (x == 2) return 'r' + x } finally { print('leave', x) } } } finally { print('last') } } print(gen());
const it = {[Symbol.iterator]() { let n = 0; return {next() { return {value: n++, done: n > 5} }, return() { print('closed'); return {} }} }};
for (const x of it) { if (x == 2) break } for (const x of it) print(x); const [p, q] = it; print(p, q); const [...all] = it; print(all); print([...it], Math.max(...it));
(() => { for (const x of it) if (x == 1) return print('returning') })(); lbl: for (const a of it) for (const b of it) if (b == 1) { if (a == 1) break lbl; continue lbl }
try { for (const x of {[Symbol.iterator]() { return {next() { throw 'n' }} }}) ; } catch (e) { print(e) } try { for (const x of {[Symbol.iterator]: 5}); } catch (e) { print(e.name) }
const [d1 = 'x', d2 = 'y', [d3] = [3]] = [undefined, null]; print(d1, d2, d3); const [, , third] = it; print(third); const [s1, s2, ...s3] = 'añ😀b'; print(s1, s2, s3, s3.length);
for (const [k, v] of Object.entries({a: 1})) print(k, v); for (const [i, v] of ['x', 'y'].entries()) print(i, v); for (const {a, b = 2} of [{a: 1}]) print(a, b); let ex; for (ex of [1, 2]); print(ex); const oo = {}; for (oo.p of [3]); for (oo['q'] in {z: 1}); print(oo.p, oo.q);
const iter = [1, 2][Symbol.iterator](); print(iter.next().value, iter.next().value, iter.next().done, iter[Symbol.iterator]() === iter, [...[1, 2].keys()], [...[5, 6].values()]);
var tag = (s, ...v) => s.raw.join('|') + v.join() + s.length; print(tag`a${1}\n${2}c`, tag``, tag`x`); const ts = s => s; print(ts`q` === ts`q`, ((f) => f() === f())(() => ts`same`));
