/* The parser of apps/browser/js.c against Node, by hand and not in `make test`:
 *
 *     node tests/js/fuzz.js [-m] [--seed N] [--count N] [FOLDER...]
 *
 * It takes the cases in cases.txt, programs made at random, and the scripts of each folder, whole
 * and damaged. -m takes them as modules. What Node accepts has to be accepted here, and Node has to
 * make the same bytecode of what batch.c prints from the nodes as of the source. What only Node
 * refuses is counted and does not fail. */
'use strict'
const { spawnSync } = require('child_process')
const fs = require('fs')
const path = require('path')
const vm = require('vm')

const root = path.join(__dirname, '../..'), build = path.join(root, 'build/js_fuzz')
const args = process.argv.slice(2), folders = []
let module_ = false, seed = 1, count = 2000
while (args.length) {
    const arg = args.shift()
    if (arg === '-m') module_ = true
    else if (arg === '--seed') seed = +args.shift()
    else if (arg === '--count') count = +args.shift()
    else folders.push(arg)
}
if (module_ && !vm.SourceTextModule) {
    const again = ['--experimental-vm-modules', '--no-warnings', __filename, ...process.argv.slice(2)]
    process.exit(spawnSync(process.execPath, again, { stdio: 'inherit' }).status ?? 1)
}

/* --- Random choice --- */

let state = seed
function random(n) {
    state = (Math.imul(state, 1664525) + 1013904223) >>> 0
    return Math.floor((state >>> 8) * n / 16777216)
}
const pick = list => list[random(list.length)]
const chance = percent => random(100) < percent

/* --- Programs made at random ---
 * Each part is put next to the others without brackets, so Node decides what belongs together. Many
 * are wrong, and only those that Node takes count. */

let depth = 0, inFunction = false, inGenerator = false, inAsync = false, fresh = 0
function deeper(make) {
    depth++
    const made = make()
    depth--
    return made
}
function within(make, generator, async) {
    const was = [inFunction, inGenerator, inAsync];
    [inFunction, inGenerator, inAsync] = [true, generator, async]
    const made = make();
    [inFunction, inGenerator, inAsync] = was
    return made
}
function list(make, most) {
    return Array.from({ length: random(most + 1) }, make).join(',')
}

const plain = ['a', 'b', 'c', 'x1', '$', '_y']
const odd = ['of', 'get', 'set', 'async', 'let', 'static', 'from', 'as', 'ab\u0107', 'in_', 'new_', '\\u0061z']
const signs = ['+', '-', '*', '/', '%', '**', '<<', '>>', '>>>', '&', '|', '^', '&&', '||', '??', '==',
    '!=', '===', '!==', '<', '>', '<=', '>=', ' in ', ' instanceof ']
const settings = ['=', '+=', '-=', '*=', '/=', '%=', '**=', '<<=', '>>=', '>>>=', '&=', '|=', '^=',
    '&&=', '||=', '??=']
const numbers = ['0', '1', '42', '.5', '1.', '1e3', '1.5e-3', '0x1F', '0b101', '0o17', '10n', '1_000']
const strings = ['""', "'a'", '"\\""', "'\\\\'", '"}"', "'{'", '"//"', "'/*'", '"\\n`"']
const regexes = ['/a/', '/[/}]/g', '/\\//', '/(a|b)+/gi', '/[^\\]]}/', '/a{1}/']

const name = () => pick(chance(80) ? plain : odd)
const body = () => depth > 6 ? '{}' : deeper(() =>
    `{${chance(5) ? '"use strict";' : ''}${statement()}${statement()}${chance(40) ? 'return ' + values() : ''}}`)
function parameters() {
    const was = [inGenerator, inAsync]
    inGenerator = inAsync = false
    const made = list(() => chance(80) ? 'p' + fresh++ : target() + (chance(30) ? '=' + unary() : ''), 3);
    [inGenerator, inAsync] = was
    return `(${made})`
}
function functionValue(async) {
    const star = chance(30)
    return within(() => (async ? 'async ' : '') + 'function' + (star ? '*' : ' ') +
        (chance(50) ? name() : '') + parameters() + body(), star, async)
}
function arrow() {
    const async = chance(30)
    return within(() => (async ? 'async ' : '') + (chance(40) ? name() : parameters()) + '=>' +
        (chance(50) ? body() : value()), false, async)
}
function method() {
    const kind = random(4)
    return ['', '*', 'async ', 'async*'][kind] + key() +
        within(() => parameters() + body(), !!(kind & 1), kind > 1)
}
const getter = () => within(() => pick(['get ', 'get\n']) + key() + '()' + body(), false, false)
const setter = () => within(() => `set ${key()}(${name()})` + body(), false, false)

function key() {
    return pick([name, () => pick(['if', 'class', 'get', 'set', 'static', 'async', 'await']),
        () => pick(strings), () => pick(['1', '0x1', '.5']), () => `[${value()}]`])()
}
function property() {
    return deeper(() => pick([name, name, () => `${key()}:${value()}`, () => `${key()}:${value()}`,
        () => '...' + value(), getter, setter, method])())
}
function member() {
    const made = deeper(() => pick(['', '', 'static ']) + pick([() => `${key()}=${value()}` + pick([';', '\n']),
        () => key() + ';', () => `#p${fresh++};`, getter, method, method])())
    return made + (chance(10) ? within(() => `static{${statement()}}`, false, false) : '')
}
const classValue = () => `class ${chance(50) ? 'K' : ''}${chance(30) ? ' extends ' + name() : ''}{${member()}${member()}}`

function pattern() {
    const set = () => chance(30) ? '=' + value() : ''
    if (chance(50))
        return `[${list(() => chance(10) ? '' : target() + set(), 3)}${chance(15) ? ',...' + name() : ''}]`
    return `{${list(() => chance(50) ? pick(plain) + set() : `${key()}:${target()}${set()}`, 3)}}`
}
const target = () => chance(60) || depth > 6 ? name() : deeper(pattern)
const place = () => name() + (chance(50) ? '' : pick(['.a', '.if', '[0]', '().x', '`a`.b', '(c).d']))

const given = () => list(() => (chance(15) ? '...' : '') + value(), 3)
function primary() {
    return deeper(() => pick(depth > 5 ? [name, name, () => pick(numbers), () => pick(strings), () => pick(regexes)] : [
        name, name, name, () => name() + '.' + name(), () => pick(numbers), () => pick(strings),
        () => pick(regexes), () => pick(['this', 'null', 'true', 'false']), () => '`x${' + values() + '}y`',
        () => `(${values()})`, () => `(${values()},${value()})`,
        () => `[${list(() => chance(10) ? '' : (chance(10) ? '...' : '') + value(), 3)}]`,
        () => `({${list(property, 3)}})`, () => `(${functionValue(false)})`, () => functionValue(false),
        () => functionValue(true), classValue, () => `new ${name()}.${name()}`, () => `new ${name()}(${given()})`,
        () => inFunction ? 'new.target' : 'a'])())
}
function left() {
    let made = primary(), chain = false
    for (let i = random(4); i--;)
        switch (random(6)) {
        case 0: made += pick(['.a', '.if', '.new', '.class', '.get', '.of']); break
        case 1: made += `[${values()}]`; break
        case 2: made += `(${given()})`; break
        case 3: made += pick(['?.a', '?.[0]', '?.(b)']); chain = true; break
        case 4: made += chain ? '.q' : '`t`'; break
        default: made += '.b'
        }
    return made
}
function unary() {
    if (depth > 7 || chance(60)) return left()
    return deeper(() => pick([() => '-' + unary(), () => '+ ' + unary(), () => '!' + unary(),
        () => '~' + unary(), () => 'typeof ' + unary(), () => pick(['++', '--']) + place(),
        () => place() + pick(['++', '--']), () => (inAsync ? 'await ' : 'void ') + unary()])())
}
function sum() {
    let made = unary()
    for (let i = 1 + random(4); i--;) {
        const sign = pick(signs)
        made += (sign === '**' && /^[-+!~tva]/.test(made) ? '*' : sign) + unary()
    }
    return made.replace(/\+\+\+|\+ ?\+\+/g, '+ ++').replace(/--?-/g, '- -')
}
function value() {
    if (depth > 6 || chance(35)) return unary()
    return deeper(() => pick([sum, sum, sum, () => `${unary()}${pick(signs)}${unary()}?${value()}:${value()}`,
        () => place() + pick(settings) + value(), () => `${pattern()}=${value()}`, arrow,
        () => inGenerator ? pick(['yield ', 'yield* ']) + value() : unary()])())
}
const values = () => chance(90) ? value() : `${value()},${value()}`

const end = () => chance(80) ? ';' : '\n'
const simple = [() => ';', () => values().replace(/^(?=\{|function|class|let|async function)/, '0,') + end(),
    () => `var ${chance(70) ? name() : pattern()}=${value()}${chance(20) ? ',' + name() : ''}${end()}`]
const compound = [...simple, ...simple, () => `if(${values()})${statement()}`,
    () => `if(${values()})${statement()}else ${statement()}`,
    () => `if(${values()}){${statement()}}else if(${values()})${statement()}else{${statement()}}`,
    () => `for(${pick(['', 'var i=0', values(), 'let j=' + value()])};${chance(70) ? values() : ''};${values()})${statement()}`,
    () => `for(${pick(['var ', 'let ', 'const ', ''])}${target()}${pick([' in ', ' of '])}${value()})${statement()}`,
    () => `while(${values()})${statement()}`, () => `do ${statement()}while(${values()})${end()}`,
    () => `try{${statement()}}` + pick([`catch{${statement()}}`, `catch(${target()}){${statement()}}`,
        `finally{${statement()}}`, `catch(e){}finally{${statement()}}`]),
    () => `switch(${values()}){case ${values()}:${statement()}${pick(['', 'break;'])}default:${statement()}case 2:}`,
    () => `l${fresh++}:${statement()}`, () => `lo:for(;;){${statement()}${pick(['break lo', 'continue lo', 'break'])}${end()}}`,
    () => `{${statement()}${statement()}}`, () => 'throw ' + values() + end(),
    () => within(() => `{function ${name()}${parameters()}${body()}}${pick(['', '/a/g;'])}`, false, false),
    () => within(() => `{async function ${name()}${parameters()}${body()}}`, false, true),
    () => `{let L=${value()};const C=${value()}}`, () => `{class K{${member()}${member()}}}`,
    () => `with(${values()})${statement()}`, () => '/*}*/' + statement(), () => '//{\n' + statement()]
const statement = () => deeper(() => pick(depth > 6 ? simple : compound)())
function program() {
    depth = 0
    inFunction = inGenerator = inAsync = false
    return Array.from({ length: 1 + random(3) }, statement).join('')
}

/* --- Cases --- */

const pieces = ['{', '}', '(', ')', '[', ']', '/', '"', "'", '`', '${', ';', ',', '=>', '=', '.', '?.',
    'function', 'async ', 'await ', 'yield ', 'class ', 'let ', '\n', '//', '/*', '*/', '\\', '...', 'in ',
    'of ', 'if(a)', 'else ', 'return ', '0', 'x', '\u2028', '++', ':', '?']
function damaged(text) {
    for (let i = 1 + random(3); i--;) {
        const from = random(text.length + 1), to = Math.min(text.length, from + random(6))
        const copy = random(text.length + 1)
        text = pick([() => text.slice(0, from) + text.slice(to),
            () => text.slice(0, from) + pick(pieces) + text.slice(from),
            () => text.slice(0, from) + pick(pieces) + text.slice(to),
            () => text.slice(0, from) + text.slice(copy, copy + random(40)) + text.slice(from)])()
    }
    return text
}

/* A case is one line, where ⏎ ends a line and «2028» is that character. */
const hand = fs.readFileSync(path.join(__dirname, 'cases.txt'), 'utf8').split('\n').filter(line => line)
    .map(line => line.replace(/⏎/g, '\n').replace(/«(\w+)»/g, (_, hex) => String.fromCodePoint(parseInt(hex, 16))))
const files = folders.flatMap(folder => fs.readdirSync(folder).map(file => path.join(folder, file)))
    .map(file => fs.readFileSync(file, 'utf8')).filter(text => !text.includes('\x01'))
const short = files.filter(text => text.length < 9000)

const cases = [...files]
for (const text of hand)
    cases.push(text, `function w(){${text}\n}`, `q=function(){${text}\n},r=1`, `${pick(hand)}\n${text}`,
        `function w(){${text}\n${pick(hand)}\n}z()`)
for (let i = 0; i < count; i++) {
    cases.push(program().slice(0, 4000), damaged(`${pick(hand)}\n${pick(hand)}`))
    if (short.length) cases.push(damaged(pick(short)))
}

/* --- What Node says --- */

function refusal(text) {
    try {
        module_ ? new vm.SourceTextModule(text) : new vm.Script(text)
        return null
    } catch (error) {
        return error.message
    }
}

/* The bytecode of each source, without addresses and places in the source. */
function bytecode(sources) {
    const list = path.join(build, 'sources.json')
    fs.writeFileSync(list, JSON.stringify(sources))
    const made = module_ ? 'new vm.SourceTextModule(text)' : 'new vm.Script(text)'
    /* Node's own functions compile on first use, so they get used before the output counts. */
    const child = spawnSync(process.execPath, ['--experimental-vm-modules', '--no-warnings', '--no-lazy',
        '--no-flush-bytecode', '--no-compilation-cache', '-e', `
        const vm = require('vm'), v8 = require('v8')
        const sources = JSON.parse(require('fs').readFileSync(${JSON.stringify(list)}, 'utf8'))
        for (let i = 0; i < 50; i++) { const text = 'a' + i; ${made}; new vm.Script(text) }
        v8.setFlagsFromString('--print-bytecode')
        sources.forEach((text, i) => { new vm.Script('function MARK_' + i + '(){}'); ${made} })
        new vm.Script('function MARK_END(){}')`], { maxBuffer: 1 << 30, encoding: 'latin1' })
    if (child.status !== 0) throw Error(`Node ended with ${child.status ?? child.signal}: ${child.stderr}`)
    const codes = sources.map(() => [])
    let code = null
    for (const line of child.stdout.split('\n')) {
        if (line.startsWith('[generated')) {
            const mark = /MARK_(\w+)/.exec(line)
            if (mark) code = codes[mark[1]] ?? []
            else code?.push('function')
        } else if (/^(\s*(\d+ +\w> +)?0x|Bytecode|Param|Regis| +\d+:)/.test(line) && !/MARK_/.test(line))
            code?.push(line.replace(/0x[0-9a-f]+/g, '').replace(/^\s*(\d+ +\w>)?\s*@/, '@'))
    }
    return codes.map(lines => {
        const text = lines.join('\n')
        /* A direct eval gets its place in the source as a number. */
        return /Eval/.test(text) ? text.replace(/.*LdaSmi.*/g, 'number') : text
    })
}

/* --- Comparing --- */

const programFile = path.join(build, 'batch')
fs.mkdirSync(build, { recursive: true })
const compiled = spawnSync(process.env.CC || 'cc', ['-std=c17', '-D_DEFAULT_SOURCE', '-O2', '-g',
    '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-Iapps/browser', '-o', programFile,
    'tests/js/batch.c', 'apps/browser/js.c', 'apps/browser/js_scan.c'], { cwd: root, stdio: 'inherit' })
if (compiled.status !== 0) process.exit(1)

let functions = 0
/* For each source '' or what is wrong, and what was printed. */
function compare(sources) {
    const child = spawnSync(programFile, module_ ? ['-m'] : [], { input: sources.join('\x01') + '\x01', maxBuffer: 1 << 29 })
    if (child.status !== 0) throw Error(`The parser ended with ${child.status ?? child.signal}: ${child.stderr}`)
    const printed = child.stdout.toString().split('\x01').slice(0, -1)
    const wrong = printed.map(text => text[0] === '!' ? 'refused: ' + text.slice(1)
        : refusal(text) ? 'printed wrong: ' + refusal(text) : '')
    for (let from = 0, to = 0; from < sources.length; from = to) {
        /* V8 prints some fifty times the source, so only so much at once. */
        for (let size = 0; to < sources.length && to - from < 400 && size < 400000; to++)
            size += sources[to].length
        const part = [...sources.keys()].slice(from, to).filter(i => !wrong[i])
        const codes = bytecode(part.flatMap(i => [sources[i], printed[i]]))
        part.forEach((i, k) => {
            functions += codes[2 * k].split('function').length - 1
            if (!codes[2 * k] || !same(codes[2 * k], codes[2 * k + 1])) wrong[i] = 'other bytecode'
        })
    }
    return sources.map((_, i) => [wrong[i], printed[i]])
}

/* Whether V8 sees that a variable never changes can depend on a pair of brackets, and with that the
 * registers. Where only this differs the code is the same. */
function same(a, b) {
    const slots = code => code.match(/\w+ContextSlot\w*/g)?.join()
    const loose = code => code.replace(/^(@ +\d+ :) [0-9a-f ]+/gm, '$1 ').replace(/\w+ContextSlot\w*/g, 'slot')
        .replace(/\b(r|Star)\d+/g, '$1')
    return a === b || (slots(a) !== slots(b) && loose(a) === loose(b))
}

/* The least of a source that still goes wrong. */
function shrunk(text) {
    for (let size = text.length >> 1; size >= 1;) {
        const tries = []
        for (let i = 0; i + size <= text.length && tries.length < 1000; i += Math.max(1, size >> 1)) {
            const less = text.slice(0, i) + text.slice(i + size)
            if (less && !refusal(less)) tries.push(less)
        }
        const still = tries.length ? compare(tries).findIndex(([wrong]) => wrong) : -1
        if (still < 0) size >>= 1
        else {
            text = tries[still]
            size = Math.min(size, text.length >> 1 || 1)
        }
    }
    return text
}

const whole = cases.map(text => text.toWellFormed()).filter(text => text)
const refusals = whole.map(refusal)
/* `debugger` leaves no more than an empty statement. */
const accepted = whole.filter((text, i) => refusals[i] === null && !/\bdebugger\b/.test(text))
const failures = compare(accepted).map(([wrong, text], i) => [wrong, accepted[i], text]).filter(([wrong]) => wrong)
console.log(`${whole.length} cases, ${accepted.length} that Node takes with ${functions} functions, ${failures.length} wrong`)
for (const [wrong, text] of failures.slice(0, 6)) {
    const least = text.length < 20000 ? shrunk(text) : text.slice(0, 300)
    console.log(`${wrong}\n  ${JSON.stringify(least)}\n  ${JSON.stringify(compare([least])[0][1].slice(0, 600))}`)
}

/* What only Node refuses. */
const others = whole.filter((_, i) => refusals[i] !== null)
const child = spawnSync(programFile, module_ ? ['-m'] : [], { input: others.join('\x01') + '\x01', maxBuffer: 1 << 29 })
if (child.status !== 0) throw Error(`The parser ended with ${child.status ?? child.signal}: ${child.stderr}`)
const early = new Map
child.stdout.toString().split('\x01').slice(0, -1).forEach((text, i) => {
    if (text[0] === '!') return
    const why = refusal(others[i]).replace(/(['"`]).*?\1/g, '_').replace(/Identifier .* has/, 'Identifier _ has')
        .replace(/#\S+/, '#_').replace(/Invalid regular expression.*/, 'Invalid regular expression')
    if (!early.has(why) || early.get(why)[1].length > others[i].length)
        early.set(why, [early.get(why)?.[0] ?? 0, others[i]])
    early.get(why)[0]++
})
console.log(`Only Node refuses ${[...early.values()].reduce((all, [n]) => all + n, 0)} of ${others.length}:`)
for (const [why, [n, text]] of [...early].sort((a, b) => b[1][0] - a[1][0]))
    console.log(`  ${n} ${why}   ${JSON.stringify(text.slice(0, 70))}`)
process.exit(failures.length ? 1 : 0)
