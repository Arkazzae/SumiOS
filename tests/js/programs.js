// node programs.js ENGINE [--seed N] [--count N] [-- args of the engine]: writes random programs, runs
// them in Node and in the engine, and keeps the first one that does not print the same.
process.env.TZ = 'Etc/GMT+3'; // the zone of machine.c
const fs = require('fs'), path = require('path'), vm = require('vm'), {spawnSync} = require('child_process');
let args = process.argv.slice(2), more = [];
if (args.includes('--')) { more = args.slice(args.indexOf('--') + 1); args = args.slice(0, args.indexOf('--')) }
const option = (name, or) => args.includes(name) ? +args[args.indexOf(name) + 1] : or;
let seed = option('--seed', 1) >>> 0 || 1;
const count = option('--count', 200), engine = args[0], dir = path.join(path.dirname(engine), 'programs');
const random = n => { seed ^= seed << 13; seed >>>= 0; seed ^= seed >>> 17; seed ^= seed << 5; seed >>>= 0; return seed % n };
const pick = a => a[random(a.length)];
const chance = n => random(100) < n;

let depth, vars, functions, labels, inLoop, inFunction, inCase, generated;
const some = (n, f) => Array.from({length: random(n + 1)}, f);
const name = () => 'v' + generated++;
const known = () => vars.length ? pick(vars).name : '0';
const settable = () => { const v = vars.filter(v => !v.constant); return v.length ? pick(v).name : null };
const key = () => pick(['a', 'b', 'c', 'length', '0', '1', 'x y']);
const member = o => { const k = key(); return /^[a-z]+$/.test(k) && chance(70) ? `${o}.${k}` : `${o}[${JSON.stringify(k)}]` };
const atom = () => pick([
    () => String(random(5)), () => String(random(5)), () => pick(['-1', '0.5', '1e9', '1073741823', '-1073741824', '2147483647', '4294967296', '1e21', '-0', 'NaN', 'Infinity']),
    () => pick(["''", "'a'", "'abc'", "'5'", "'ż'", "'x\\n😀'", "'length'", '`t`']), () => pick(['true', 'false', 'null', 'undefined']),
    known, known, known, known, () => '[]', () => '{}'.replace('{}', '({})')])();
function scope(f) { const old = vars; vars = vars.slice(); const r = f(); vars = old; return r }
function expression() {
    if (--depth < 0) { depth++; return atom() }
    const e = expression, r = pick([
        atom, atom,
        () => `(${e()} ${pick(['+', '+', '-', '*', '/', '%', '|', '&', '^', '<<', '>>', '>>>', '**'].filter(o => o !== '**'))} ${e()})`,
        () => `(${e()} ${pick(['<', '>', '<=', '>=', '==', '!=', '===', '!=='])} ${e()})`,
        () => `(${e()} ${pick(['&&', '||'])} ${e()})`, () => `(${e()} ?? ${e()})`,
        () => `(${e()} ? ${e()} : ${e()})`, () => `(${pick(['!', '-', '+', '~', 'typeof ', 'void '])}${e()})`,
        () => `[${some(3, () => chance(15) ? '...A(' + e() + ')' : e()).join()}]`,
        () => `({${some(3, () => pick([() => `${pick(['a', 'b', 'c', '0'])}: ${e()}`, () => `['a' + ${random(3)}]: ${e()}`, () => `...${e()}`, () => `get c() {return ${e()}}`, () => `a() {return ${e()}}`])()).join()}})`,
        () => member(`(${e()})`) .replace(/^/, '') , () => `(${e()})?.${pick(['a', 'b?.c', '[0]', 'length'])}`,
        () => { const v = settable(); return v ? `(${v} ${pick(['=', '+=', '-=', '*=', '||=', '&&=', '??=', '|='])} ${e()})` : e() },
        () => { const v = settable(); return v ? pick([`${v}++`, `++${v}`, `${v}--`, `--${v}`]).replace(/^.*$/, '($&)') : e() },
        () => { const o = known(); return `(O(${o}).${pick('abc')} ${pick(['=', '+=', '||='])} ${e()})` },
        () => `(O(${known()})[${pick([random(6), random(300), "'a' + " + random(3), e()])}] ${pick(['=', '=', '+=', '??='])} ${e()})`, () => `O(${known()})[${random(6)}]${pick(['++', '--', ''])}`,
        () => functions.length ? call() : e(), () => functions.length ? call() : e(),
        () => '`' + some(3, () => pick(['x', ' ', '${' + e() + '}'])).join('') + '`',
        () => `${arrow()}(${some(3, e).join()})`, () => `(${e()}, ${e()})`,
        () => `T(() => ${e()})`, () => `A(${e()}).${pick(['length', 'slice(1)', "join('-')", 'concat(' + e() + ')', 'map(x => x + 1)', 'indexOf(1)', 'reverse()', `indexOf(${e()}, ${random(4)})`, `includes(${e()})`, `splice(${random(3)}, ${random(3)}, ${e()})`, 'shift()', `unshift(${e()})`, `push(${e()})`, 'pop()', `slice(${e()}, ${e()})`, 'filter(x => x)', 'reduce((a, b) => a + b, 0)', 'join()'])}`,
        () => `(a => { a.length = ${random(9)}; a[${random(12)}] = ${e()}; return ${pick(['a', "a.join('-')", 'a.indexOf(undefined)', 'a.includes(undefined)', 'a.concat(a)', 'Object.keys(a)', 'a.reverse()', 'a.shift()', 'a.slice(2)', '[...a]'])} })([${e()}])`,
        () => `Object.${pick(['keys', 'values', 'entries', 'getOwnPropertyNames'])}(O(${e()}))`, () => `Object.defineProperty({...O(${e()})}, ${pick(["'a'", '3', "'b'"])}, {${some(4, () => pick(['value: ' + e(), 'enumerable: true', 'writable: true', 'configurable: true'])).join()}})`,
        () => `Math.${pick(['floor', 'round', 'abs', 'trunc', 'max', 'min', 'sign'])}(${some(3, e).join()})`, () => `Number(${e()})`, () => `parseInt(${e()}, ${pick([10, 16, 2, 0])})`, () => `(+${atom()}).toString(${pick(['', 2, 16, 36])})`,
        () => `String(${e()}).${pick(['length', 'slice(1)', 'charAt(1)', 'indexOf("a")', "split('')", 'charCodeAt(0)', 'substring(2, 0)', `slice(${random(9) - 4}, ${random(9) - 4})`, `indexOf(${e()}, ${random(5)})`, `split(${e()})`, `charCodeAt(${random(5)})`, `substring(${e()})`, 'concat'].filter(x => x != 'concat'))}`,
        () => `String(${e()}).${pick([`includes(${atom()})`, `startsWith(${atom()})`, `endsWith(${atom()}, ${random(5)})`, `lastIndexOf(${atom()})`, 'trim()', 'toLowerCase()', 'toUpperCase()', `repeat(${random(40)})`, `concat(${e()})`, `substr(${random(9) - 4}, ${random(4)})`, `at(${random(9) - 4})`, `padStart(${random(9)}, ${atom()})`, `padEnd(${random(30)})`, `replace(${atom()}, ${e()})`, `replaceAll('a', ${atom()})`, `match(${regex()})?.slice()`, `search(${regex()})`, `replace(${regex()}, ${pick(["'<$1$&>'", "''", '(...a) => a.length', e()])})`, `split(${regex()})`, `matchAll(${regex('g')}).next().value?.slice()`])}`,
        () => `A(${e()}).${pick([`find(x => x > ${atom()})`, 'findIndex(x => !x)', 'some(x => x)', 'every(x => x)', `lastIndexOf(${atom()})`, `fill(${e()}, ${random(3)})`, 'flat()', 'flat(2)', 'flatMap(x => [x, x])', `at(${random(5) - 2})`, "map(String).sort().join()", 'map(x => +x || 0).sort((a, b) => a - b)'])}`,
        () => `JSON.stringify(${pick([e(), e(), `O(${e()})`, `${e()}, null, 2`, `O(${e()}), ['a', 'c']`, `O(${e()}), (k, v) => typeof v == 'number' ? v + 1 : v`])})`, () => `JSON.parse(JSON.stringify(A(${e()})))`, () => `JSON.parse(String(${e()}))`,
        () => `[...new Set(A(${e()}))]`, () => `new Map(Object.entries(O(${e()}))).${pick(['size', "get('a')", "has('b')", "delete('a')"])}`, () => `(s => { s.add(${e()}).delete(${e()}); return [...s, s.size] })(new Set(A(${e()})))`,
        () => `${pick(['encodeURIComponent', 'encodeURI', 'escape', 'unescape', 'decodeURIComponent'])}(String(${e()}))`, () => `new Date(${pick([`Number(${e()})`, `2020, ${random(30)}, ${random(90)}`, `'2027-0${random(9) + 1}-1${random(9)}T10:${10 + random(49)}'`, `${random(1e9)} * 1000`])})${pick(['.getTime()', '.toISOString()', '.getDay()', '.getHours()', '.toUTCString()', ' - 1'])}`,
        () => `(Promise.${pick(['resolve', 'resolve', 'reject'])}(${e()}).${pick(['then', 'finally', 'catch'])}(${arrow()}).then(L, x => L(E(x))), 0)`, () => `(Promise.all(A(${e()})).then(L), 0)`, () => `${regex()}.${pick([`test(${e()})`, `exec(${e()})?.slice()`])}`,
        () => `(${JSON.stringify(key())} in O(${e()}))`, () => `delete O(${known()}).${pick('abc')}`,
    ])();
    depth++;
    return r;
}
// Patterns of a few letters, as only then something fits.
function regex(more = '') {
    const part = d => pick([() => pick('ab15ż.'), () => pick('ab.'), () => pick(['\\d', '\\w', '\\s', '\\W', '[a-c]', '[^a]', '[\\d.]', '\\b', '^', '$', '\\1', '[ż-ż]', '\\u0061']),
        () => d ? `${pick(['(', '(?:', '(?=', '(?!'])}${some(3, () => part(d - 1)).join(chance(30) ? '|' : '')})` : 'a', () => d ? part(d - 1).replace(/^(\\b|\^|\$|\(\?[=!].*)$/, 'a') + pick(['*', '+', '?', '{2}', '{1,2}', '*?', '+?', '??', '{0,}']) : 'b'])();
    return `/${some(4, () => part(2)).join('') || 'a'}/${more}${more ? '' : pick(['', '', 'g'])}${pick(['', 'i', 'm', 's'])}`;
}
function call() {
    const f = pick(functions), list = some(4, () => chance(10) ? '...A(' + expression() + ')' : expression()).join();
    return f.is === 'class' ? pick([`new ${f.name}(${list})`, `new ${f.name}(${list}).m(${list})`, `new ${f.name}(${list}).a`, `${f.name}.s(${list})`])
        : pick([`F(${f.name})(${list})`, `F(${f.name})(${list})`, `F(${f.name}).call(${expression()}${list && ', ' + list})`, `F(${f.name}).apply(null, A(${expression()}))`]);
}
function pattern(declare, constant) {
    const one = () => { const n = name(); declare.push({name: n, constant}); return n };
    const target = d => d > 0 && chance(30) ? pick([() => `[${some(3, () => chance(15) ? '' : target(d - 1) + (chance(30) ? ` = ${expression()}` : '')).join()}${chance(30) ? ',...' + one() : ''}]`.replace(/,\]$/, ',]'),
        () => `{${some(3, () => `${pick(['a', 'b', 'length', "'x y'"])}: ${target(d - 1)}${chance(30) ? ` = ${expression()}` : ''}`).join()}${chance(20) ? ', ...' + one() : ''}}`.replace('{, ', '{')])() : one();
    return target(2);
}
function parameters(list) {
    const r = some(3, () => pattern(list, false) + (chance(30) ? ` = ${atom()}` : ''));
    if (chance(20)) { const n = name(); list.push({name: n}); r.push('...' + n) }
    return r.join();
}
function inside(f) {
    const old = [labels, inLoop, inFunction];
    labels = []; inLoop = false; inFunction = true;
    const r = scope(f);
    [labels, inLoop, inFunction] = old;
    return r;
}
const body = list => { vars.push(...list); return `{ ${block(3, COUNT)} ${chance(70) ? `return ${expression()}` : ''} }` };
const arrow = () => inside(() => { const list = [], p = parameters(list); vars.push(...list); return chance(60) ? `((${p}) => ${expression().replace(/^\{/, '({').replace(/^\(\{\}\)$/, '({})')})` : `((${p}) => ${body([])})` });
const method = () => inside(() => { const list = [], p = parameters(list); return `(${p}) ${body(list)}` });
// The engine has the functions of a block from its start on for the whole function around it. In Node
// that is only so from the place on where they stand, so they stand first.
const functionsFirst = a => [...a.filter(s => /^\{? ?function/.test(s)), ...a.filter(s => !/^\{? ?function/.test(s))];
const block = (n, before) => scope(() => functionsFirst([...before ? [before] : [], ...some(n, statement)]).join(' '));
const COUNT = "if (++steps > 3000) throw 'much';";
function statement() {
    if (--depth < 0) { depth++; return `L(${atom()});` }
    const r = pick([
        () => `L(${expression()});`, () => `L(${expression()});`, () => expression().replace(/^(\{|function|class)/, '0,$1') + ';',
        () => { const how = pick(['let', 'const', 'var']), list = []; const v = chance(25) ? `${pattern(list, how == 'const')}` : (list.push({name: name(), constant: how == 'const'}), list[0].name); const simple = /^v/.test(v);
            const e = simple ? expression() : v[0] == '[' ? `A(${expression()})` : `O(${expression()})`; vars.push(...list); return `${how} ${v} = ${e};` },
        () => { const n = name(), old = functions; const m = method(); functions = [...old, {name: n, is: 'function'}];
            return inCase ? `{ function ${n}${m} }` : `function ${n}${m}` },
        () => { const n = name(), b = functions.filter(f => f.is == 'class'), up = b.length && chance(50) ? pick(b).name : null;
            const c = inside(() => `class ${n}${up ? ' extends ' + up : ''} { ${chance(50) ? `a = ${expression()};` : ''} ${chance(30) ? `#p = ${expression()}; q() { return this.#p }` : ''} ${chance(50) ? `constructor(...r) { ${up ? 'super(...r);' : ''} this.b = ${expression()} }` : ''} m${method()} static s${method()} get g() { return ${expression()} } }`);
            functions = [...functions, {name: n, is: 'class'}]; return c },
        () => `if (${expression()}) { ${block(2)} }${chance(50) ? ` else { ${block(2)} }` : ''}`,
        () => { const n = name(); return scope(() => { vars.push({name: n, constant: true}); return loop(`for (let ${n} = 0; ${n} < ${random(5)}; ${n}++)`) }) },
        () => scope(() => { const list = [], how = pick(['let', 'const', 'var']), p = pattern(list, how == 'const'); const values = p[0] == 'v' ? `A(${expression()})` : p[0] == '[' ? `[A(${expression()}), A(${expression()})]` : `[O(${expression()})]`; vars.push(...list); return loop(`for (${how} ${p} of ${values})`) }),
        () => scope(() => { const n = name(), e = expression(); vars.push({name: n}); return loop(`for (const ${n} in O(${e}))`) }).replace(/for \(const/, 'for (let'),
        () => { const n = name(); return `{ let ${n} = 0; ${loop(pick([`while (${n}++ < ${random(4)})`]))} }` },
        () => { const n = name(), b = loop(''); return `{ let ${n} = 0; do ${b} while (${n}++ < ${random(3)}) }` },
        () => { const c = name(); return `try { ${block(3)} } ${chance(80) ? `catch (${c}) { L(E(${c})); ${scope(() => { vars.push({name: c}); return block(2) })} }` + (chance(40) ? ` finally { ${block(2)} }` : '') : `finally { ${block(2)} }`}` },
        () => { const old = [inLoop, inCase]; inLoop = inLoop || 'switch'; inCase = true; const r = `switch (${expression()}) { ${some(3, () => `${chance(25) && !'' ? 'case ' + expression() : 'case ' + atom()}: ${some(2, statement).join(' ')} ${chance(50) ? 'break;' : ''}`).join(' ')} ${chance(50) ? `default: ${some(2, () => `L(${expression()});`).join(' ')}` : ''} }`.replace(/(let|const|class) /g, '$1 '); [inLoop, inCase] = old; return `{ ${r} }` },
        () => inLoop && chance(50) ? (inLoop === 'switch' ? 'break;' : pick(['break;', 'continue;'])) : labels.length ? pick([`break ${pick(labels)};`, `continue ${pick(labels)};`]) : `L(${expression()});`,
        () => inFunction ? `return ${expression()};` : `L(${expression()});`, () => `if (${expression()}) throw ${expression()};`,
    ])();
    depth++;
    return r;
}
function loop(head) {
    const old = [inLoop, labels];
    let label = '';
    if (chance(25) && head) { label = 'l' + generated++; labels = [...labels, label] }
    inLoop = true;
    const b = `{ ${block(3, COUNT)} }`;
    [inLoop, labels] = old;
    return `${label && label + ': '}${head} ${b}`;
}
const prelude = `var steps = 0, lines = 0;
const S = v => { try { return typeof v == 'function' ? 'function' : typeof v == 'symbol' ? 'symbol' : Array.isArray(v) ? '[' + v.map(x => typeof x == 'object' && x ? 'o' : S(x)).join() + ']' : typeof v == 'object' && v ? '{' + Object.keys(v).join() + '}' : typeof v + ' ' + (Object.is2(v) ? '-0' : v) } catch (e) { return 'S ' + E(e) } };
Object.is2 = v => v === 0 && 1 / v < 0;
const L = (...a) => { if (++lines < 200) print(a.map(S).join(' ')); return a[0] };
Error.prototype.toString = function () { return this.name };
const E = e => e instanceof Error ? e.name : S(e);
const A = v => Array.isArray(v) ? v : [v, 1, 'a'];
const O = v => typeof v == 'object' && v && !Object.isFrozen(v) ? v : {a: v, b: 2};
const F = f => typeof f == 'function' ? f : () => f;
const T = f => { if (++steps > 3000) return 0; try { return f() } catch (e) { return E(e) } };
`;
function program() {
    depth = 5; vars = []; functions = []; labels = []; inLoop = inFunction = inCase = false; generated = 0;
    const lines = [];
    for (let i = 0, n = 4 + random(8); i < n; i++) lines.push(statement());
    return `${prelude}try {\n${functionsFirst(lines).join('\n')}\n} catch (e) { print('end', E(e)) }\n`;
}

fs.mkdirSync(dir, {recursive: true});
for (const f of fs.readdirSync(dir)) fs.unlinkSync(path.join(dir, f));
const files = [], want = [];
while (files.length < count) {
    const src = program();
    try { new vm.Script(src) } catch (e) { continue } // Some names are declared twice.
    let out = '';
    const context = vm.createContext({print: (...a) => { out += a.map(String).join(' ') + '\n' }}, {microtaskMode: 'afterEvaluate'});
    try { vm.runInContext(src, context, {timeout: 1000}) } catch (e) { continue }
    const f = path.join(dir, files.length + '.js');
    fs.writeFileSync(f, src);
    files.push(f); want.push(out.toWellFormed());
}
let bad = 0, skipped = 0;
const r = spawnSync(engine, ['-n', ...more, ...files], {encoding: 'utf8', maxBuffer: 1 << 28, timeout: 300000, env: {...process.env, ASAN_OPTIONS: 'detect_leaks=0'}});
const got = r.stdout.split(/^== .*\n/m).slice(1);
files.forEach((f, i) => {
    if (got[i] === want[i]) return;
    if (got[i] && /! out of memory/.test(got[i])) { skipped++; return }
    if (bad++ < 3) {
        const a = want[i].split('\n'), b = (got[i] ?? 'nothing').split('\n');
        let n = 0;
        while (a[n] === b[n]) n++;
        console.log(`${f} line ${n + 1}\n  node   ${a[n]}\n  engine ${b[n]}`);
    }
});
if (r.stderr || r.signal) console.log(r.signal, r.stderr.slice(0, 2500));
console.log(`${count} programs, ${bad} wrong, ${skipped} without enough memory`);
process.exit(bad || r.signal ? 1 : 0);
