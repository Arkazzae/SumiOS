// Classes, inheritance, fields and accessors.
class A {
    x = 1; ['y' + 1] = this.x + 1; static s = 'st'; static t = A.s + 'u'; #p = 7; static #q = 8;
    constructor(a) { this.a = a }
    m() { return 'A.m' + this.a } get v() { return this.x * 10 } set v(n) { this.x = n }
    static make(a) { return new this(a) } getP() { return this.#p } setP(v) { this.#p = v; return this.#p++ + this.#p }
    static q() { return A.#q } #priv() { return 'priv' + this.a } callPriv() { return this.#priv() } has(o) { return #p in o }
    static { this.block = 'ran' + this.s } 'quoted name'() { return 1 } 42() { return 42 }
}
const a = new A(5);
print(a.x, a.y1, A.s, A.t, a.a, a.m(), a.v, (a.v = 4, a.v), A.make(3).a, a.getP(), a.setP(20), A.q(), a.callPriv(), a.has(a), a.has({}), A.block, a['quoted name'](), a[42]());
print(Object.keys(a), a.constructor === A, A.name, A.length, typeof A, Object.getOwnPropertyNames(A.prototype).length);
class B extends A {
    z = this.a + 'z';
    constructor(a, b) { super(a * 2); this.b = b }
    m() { return 'B.' + super.m() } get v() { return super.v + 1 } static make(a) { return super.make(a) } n() { return (() => super.m())() }
}
const b = new B(1, 2);
print(b.a, b.b, b.z, b.m(), b.v, b.n(), b instanceof B, b instanceof A, B.make(4).a, B.s, Object.getPrototypeOf(B) === A);
class C extends B {} class D extends C { constructor(...r) { super(...r) } }
const d = new D(3, 4); print(d.a, d.b, d.m(), d instanceof A, D.name, new C(2, 3).b);
try { A() } catch (e) { print(e instanceof TypeError, e.message) }
try { class E extends A { constructor() { } } new E() } catch (e) { print(e.name) }
try { class E extends A { constructor() { this.x = 1; super() } } new E() } catch (e) { print(e.name) }
const Named = class Inner { static who() { return Inner.name } }; print(Named.who(), Named.name, (class {}).name, [class {}][0].name);
class Err extends Error { constructor(m) { super(m); this.name = 'Err' } }
try { throw new Err('bad') } catch (e) { print(e instanceof Err, e instanceof Error, e.message, String(e), e.name) }
class Arr extends Array { sum() { let s = 0; for (const x of this) s += x; return s } }
const arr = new Arr(); arr.push(1, 2, 3); print(arr.length, arr.sum(), arr instanceof Arr, Array.isArray(arr));
const mix = Base => class extends Base { mixed() { return 'mixed' + this.a } }; print(new (mix(A))(6).mixed());
class G { static #count = 0; static inc() { return ++G.#count } } G.inc(); print(G.inc());
let acc = {_v: 1, get v() { return this._v }, set v(x) { this._v = x * 2 }}; acc.v = 5; acc.v += 1; acc.v++; print(acc.v, Object.keys(acc));
class Get { get only() { return 1 } } const g = new Get(); g.only = 5; print(g.only); (() => { 'use strict'; try { g.only = 5 } catch (e) { print(e.name) } })();
function Old() {} Old.prototype = {constructor: Old, hi() { return 'hi' }}; class New extends Old {} print(new New().hi());
class N extends null { static s() { return 1 } } print(N.s(), Object.getPrototypeOf(N.prototype));
const objs = {m() { return super.toString() }}; print(objs.m());
const proto = {hi() { return 'proto hi' }}, child = {__proto__: proto, hi() { return super.hi() + '!' }}; print(child.hi(), Object.getPrototypeOf(child) === proto);
class S { static [Symbol.hasInstance](x) { return x === 1 } } print(1 instanceof S, 2 instanceof S);
class P { toString() { return 'P!' } } print(`${new P()}`, new P() + '', [new P(), 1]);
class V { valueOf() { return 42 } } print(new V() + 1, new V() * 2, new V() > 41, new V() == 42, `${new V()}`);
class TP { [Symbol.toPrimitive](h) { return h } } print(new TP() + '', `${new TP()}`, +new TP());
