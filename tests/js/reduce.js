// node reduce.js ENGINE FILE [-- args]: makes a program that the engine runs wrongly as short as it can.
const fs = require('fs'), vm = require('vm'), path = require('path'), {spawnSync} = require('child_process');
const [engine, file, , ...more] = process.argv.slice(2);
const at = path.join(path.dirname(engine), 'reduced.js');
// The engine has the functions of a block too early, see js_engine.md. That is known: a function that
// is not among the first things of a block, or stands in a case, says nothing new.
function tooEarly(src) {
    const open = [{first: true}];
    for (let i = 0, from = 0; i < src.length; i++) {
        const c = src[i], top = open[open.length - 1];
        if (/\s/.test(c)) continue;
        if (c === '(' || c === '[' || c === '{') {
            if (!top.call) top.first = false;
            open.push({first: true, call: top.call, in: c, choice: c === '{' && /switch\s*\((?:[^()]|\([^()]*\))*\)\s*$/.test(src.slice(0, i))});
            if (c === '{') top.call = false;
        } else if (c === ')' || c === ']' || c === '}') {
            const was = open.pop();
            if (!open.length) return true;
            if (was.back) open[open.length - 1].first = true;
        } else if (/^function v\d/.test(src.slice(i, i + 11)) && /[{};:)]\s*$|^$/.test(src.slice(0, i))) {
            if (top.choice || !top.first || top.in !== '{' && open.length > 1) return true;
            // Goes on behind its body.
            let deep = 0, j = src.indexOf('(', i);
            for (let body = false; j < src.length; j++) {
                if ('([{'.includes(src[j])) { body = body || !deep && src[j] === '{'; deep++ }
                if (')]}'.includes(src[j]) && !--deep && body) break;
            }
            const from = src.indexOf('{', i) + 1;
            if (!from || from > j || tooEarly(src.slice(from, j))) return true;
            i = j;
        } else top.first = false;
    }
    return open.length > 1;
}
function differs(src) {
    if (!early && tooEarly(src)) return false;
    let out = '';
    try { new vm.Script(src) } catch (e) { return false }
    const context = vm.createContext({print: (...a) => { out += a.map(String).join(' ') + '\n' }}, {microtaskMode: 'afterEvaluate'});
    try { vm.runInContext(src, context, {timeout: 500}) } catch (e) { return false }
    if (/=>|function|class /.test(out)) return false; // The text of a function is not always the same.
    fs.writeFileSync(at, src);
    const r = spawnSync(engine, ['-t', '200', ...more, at], {encoding: 'utf8', timeout: 10000, env: {...process.env, ASAN_OPTIONS: 'detect_leaks=0'}});
    const plain = s => s.replace(/(\w*Error): .*/g, '$1');
    const a = plain(out).split('\n'), b = plain(r.stdout).split('\n'), i = a.findIndex((l, i) => l !== b[i]);
    if (i < 0) return a.length != b.length;
    // The first line that differs has to stay the same, or this ends at some other difference.
    const now = a[i] + '\n' + b[i];
    return (first ??= now) === now;
}
let src = fs.readFileSync(file, 'utf8');
const early = tooEarly(src);
let first;
const end = Date.now() + 90000;
if (!differs(src)) { console.log('the same'); process.exit(1) }
for (let again = true; again && Date.now() < end;) {
    again = false;
    for (let size = src.length >> 1; size >= 1; size = size >> 1)
        for (let i = 0; i + size <= src.length && Date.now() < end;) {
            const next = src.slice(0, i) + src.slice(i + size);
            if (differs(next)) { src = next; again = true } else i += size > 40 ? size : Math.max(1, size >> 1);
        }
    // What stands between two brackets that belong together.
    for (let i = 0; i < src.length; i++) {
        const close = {'(': ')', '{': '}', '[': ']'}[src[i]];
        if (!close) continue;
        let deep = 0, j = i;
        for (; j < src.length; j++) { if ('([{'.includes(src[j])) deep++; if (')]}'.includes(src[j]) && !--deep) break }
        for (const inner of [src.slice(i + 1, j), '', src[i] + close, '0']) {
            const next = src.slice(0, i) + inner + src.slice(j + 1);
            if (next.length < src.length && differs(next)) { src = next; again = true; break }
        }
    }
}
differs(src);
console.log(src);
