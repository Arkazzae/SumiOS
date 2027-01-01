const q = (...a) => print(a.map(v => typeof v === 'string' ? v : v instanceof Error ? v.name + ': ' + v.message : typeof v === 'function' ? 'f' : JSON.stringify(v)).join(' | '));
// the order in which jobs run
const tick = (name, n) => { let p = Promise.resolve(); for (let i = 1; i <= n; i++) p = p.then(() => q(name + i)) };
async function plain(v) { q('plain in'); const r = await v; q('plain out', r); return r }
async function empty() {}
async function gives(v) { return v }
async function throws(v) { throw v }
tick('a', 9);
plain(1).then(v => q('plain', v));
empty().then(v => q('empty', v));
gives(2).then(v => q('gives', v));
gives(Promise.resolve(3)).then(v => q('gives a promise', v));
gives(gives(gives(4))).then(v => q('gives three', v));
gives({then(ok) { q('then is asked'); ok(5) }}).then(v => q('gives a thenable', v));
throws(new TypeError('no')).catch(e => q(e));
throws(Promise.resolve(6)).catch(e => q('a promise as an error', e instanceof Promise));
plain({then(ok, no) { no('refused') }}).catch(e => q(e));
plain(Promise.reject('rejected')).then(() => q('wrong'), e => q(e));
q('end of the script', plain(7) instanceof Promise, typeof plain, plain.length, plain.name, 'prototype' in plain);
// where await can stand
const later = (v, n = 1) => { let p = Promise.resolve(v); while (--n) p = p.then(x => x); return p };
const no = v => Promise.reject(new Error(v));
const places = async () => {
    q('sum', 1 + await later(2) * await later(3, 3) - (await later(1)));
    q([await 1, await later(2), ...await later([3, 4])], {a: await 5, [await 'b']: await later(6), ...await {c: 7}});
    const {x = await later('default'), y: [z = await 'deep'] = []} = await later({});
    q(x, z, `${await 'text'} ${await later('two')}`, await later(1) ? await later('yes') : await no('not here'));
    q(Math.max(await 1, await later(5), ...[await 3]), (await later(s => s + 1))(await 2), await (await later({f() { return this.v }, v: 8})).f());
    let n = 1; n += await later(n++); q(n); const o = {n: 1}; o.n += await later(5); o[await 'k'] = await 'v'; q(o);
    q(await null ?? 'nothing', await undefined || 'or', await later(0) && 'never', typeof await later('s'), !await false, void await 1);
    q(await later(1) === 1, new (await later(Date))(0).getTime(), (await later([1, 2, 3])).length, (await later({a: {b: 9}}))?.a?.b);
    label: for (const a of await later([1, 2, 3])) for (const b of [1, 2]) { if (await later(a) === 2) continue label; if (a === 3) break label; q('pair', a, await b) }
    for (let i = await 0; i < await later(3); i += await 1) { if (i === 1) continue; q('for', i, await i) }
    let i = 3; while (await later(i--)) q('while', i); do q('do', i); while (await later(i++ < 0));
    for (const k in await later({a: 1, b: 2})) q('in', k, await k);
    switch (await later('b')) { case await 'a': q('wrong'); case await 'b': q('case b'); case 'c': q('falls', await 'c'); break; default: q('wrong') }
    const fs = []; for (let j = 0; j < 3; j++) { await j; fs.push(async () => (await j) * 2) } q(await Promise.all(fs.map(f => f())));
    return await later('done', 4)
};
// errors
const errors = async () => {
    try { await no('first'); q('wrong') } catch (e) { q(e, await later('in catch')) } finally { q('finally', await later('in finally')) }
    try { try { await no('inner') } finally { q('before', await 1) } } catch ({message}) { q(message) }
    try { await (async () => { await 1; null.x })() } catch (e) { q(e) }
    const f = async n => { try { if (n) return await later('value'); await no('thrown') } catch (e) { return e.message } finally { q('on the way out', await n) } };
    q(await f(1), await f(0));
    const over = async () => { try { return 'lost' } finally { await 1; return 'kept' } }; q(await over());
    const again = async n => { for (let i = 0; ; i++) try { if (i < n) await no('try ' + i); return i } catch (e) { q(e.message) } }; q(await again(2));
    const last = async (a = (() => { throw new Error('in a parameter') })()) => a; q(await last().catch(e => e));
    await later(1).then(async () => { await 2; throw new RangeError('from a then') }).catch(async e => q(await e));
    try { await {get then() { throw 'getter' }} } catch (e) { q(e) }
    for (const x of [1, 2, 3]) { try { if (x === 2) break; await x } finally { q('leaves', x, await x) } }
    throw await later('thrown at the end')
};
// this, arguments, classes, closures, recursion
class A {
    #p = 4; static async make(v) { const a = new this; a.v = await v; return a }
    async read(n) { await null; return [this.v, this.#p, n, arguments.length] }
    get soon() { return (async () => { await 1; return this.v })() }
    async *never() {}
}
class B extends A { async read(n) { const r = await super.read(n); return ['B', ...r] } }
const others = async function (a) {
    q(arguments.length, a); await 1; a = 3; q(arguments.length, arguments[1], a, this.name);
    const b = await B.make(later(1)); q(await b.read(2, 3), await b.soon);
    const fib = async n => n < 2 ? n : await fib(n - 1) + await fib(n - 2); q('fib', await fib(9));
    let n = 0; const count = async () => { for (let i = 0; i < 5; i++) { const was = n; await null; n = was + 1 } }; await Promise.all([count(), count()]); q('count', n);
    const o = {async: 1, await: 2, async get() { return this.async }, async 'a b'() { return 3 }, async [`c${1}`]() { return 4 }, async async() { return 5 }};
    q(await o.get === o.get, await o['a b'](), await o.c1(), await o.async());
    const rest = async (x, ...more) => { await x; return more }; q(await rest(1, 2, 3), rest.length);
    async function named(n) { await 1; return n ? named(n - 1) : typeof named } q(await named(3));
    { async function inside() { return n } q(await inside()) }
    q(await Promise.race([later('slow', 9), later('fast', 2)]), await new Promise(ok => queueMicrotask(() => ok('job'))));
    try { new (async () => {}) } catch (e) { q(e.name) } try { new plain } catch (e) { q(e.name) }
    const async = 7, yield_ = async => async + async; q(async, yield_(2));
};
let chain = Promise.resolve(); for (let i = 0; i < 12; i++) chain = chain.then(() => 0);
chain.then(places).then(q).then(errors).catch(q).then(() => others.call({name: 'this'}, 1, 2)).catch(q).then(() => q('all done'));
