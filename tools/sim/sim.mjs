// Runs an app on the computer and shows it in the browser, built again after every change.
//
//   node tools/sim/sim.mjs <folder of the app> [port]
//
// The build goes to build/sim/<id of the app> in the current folder. Needs Node 20, a C compiler and python3.
import { spawn } from 'node:child_process'
import { existsSync, mkdirSync, readdirSync, readFileSync, renameSync, statSync, watch, writeFileSync } from 'node:fs'
import { createServer } from 'node:http'
import { basename, dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url)), root = resolve(here, '../..')
const refuse = why => { console.error(why); process.exit(2) }
const folder = resolve(process.argv[2] ?? '.'), name = id()
const core = new Map([
  [join(root, 'apps/gameboy'), 'components/gb'],
  [join(root, 'apps/nes'), 'components/nes'],
  [join(root, 'apps/snes'), 'components/snes'],
  [join(root, 'apps/sms'), 'components/sms'],
  [join(root, 'apps/pce'), 'components/pce'],
  [join(root, 'apps/gba'), 'components/gba'],
  [join(root, 'apps/p8'), 'components/p8'],
  [join(root, 'apps/files'), 'components/pictures'],
]).get(folder)
const out = resolve('build/sim', name), lib = resolve('build/sim/lib')
const cc = process.env.CC || 'cc', python = process.env.PYTHON || 'python3'
const FILE_MAX = 64 << 20

const include = ['components/gfx/include', 'components/player/include', 'components/system/include',
  'components/board/include', 'components/update/include', 'components/inbox/include', 'sdk/include', 'tools']
  .map(i => '-I' + join(root, i))
const san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined']
const warn = ['-Wall', '-Wextra', '-Wshadow', '-Wstrict-prototypes', '-Wmissing-prototypes', '-Wpointer-arith']
const flags = ['-std=c17', '-D_DEFAULT_SOURCE', '-g', ...san, ...warn, ...include]
const env = { ...process.env, ASAN_OPTIONS: 'abort_on_error=0:detect_leaks=0', UBSAN_OPTIONS: 'print_stacktrace=1' }
const openssl = process.env.OPENSSL_ROOT || ['/opt/homebrew/opt/openssl@3', '/usr/local/opt/openssl@3'].find(p => existsSync(p))

// The app's id: from app.json, or the name of the folder while there is none.
function id() {
  if (!existsSync(folder) || !statSync(folder).isDirectory())
    refuse(`There is no folder ${folder}.\nusage: node tools/sim/sim.mjs <folder of the app> [port]`)
  const file = join(folder, 'app.json')
  let id = basename(folder), from = 'The name of the folder', change = 'Rename it, or add an app.json with an "id"'
  if (existsSync(file)) {
    let info
    try { info = JSON.parse(readFileSync(file, 'utf8')) } catch (e) { refuse(`app.json is not valid JSON: ${e.message}`) }
    if (info?.id === undefined) refuse('app.json has no "id". Add it, docs/reference/app-json.md says how.')
    id = info.id, from = 'The "id" in app.json', change = 'Change it'
  }
  if (typeof id !== 'string' || !/^[a-z0-9-]{1,15}$/.test(id))
    refuse(`${from} is ${JSON.stringify(id)}. An id has 1 to 15 lower case letters, digits and -. ${change}.`)
  return id
}

// --- Building ---

const compilers = new Set()

// Runs a program without a shell. Resolves with its exit code and everything it said.
function run(program, args) {
  return new Promise(done => {
    const p = spawn(program, args, { cwd: root })
    let text = ''
    compilers.add(p)
    p.stdout.on('data', d => { text += d })
    p.stderr.on('data', d => { text += d })
    p.on('error', e => { text += e.message + '\n' })
    p.on('close', code => { compilers.delete(p); done({ ok: code === 0, text }) })
  })
}

const sources = dir => readdirSync(join(root, dir)).filter(f => f.endsWith('.c')).map(f => join(root, dir, f))
const newest = (dirs, type = '.h') => Math.max(...dirs.flatMap(d => readdirSync(join(root, d), { recursive: true })
  .filter(f => f.endsWith(type)).map(f => statSync(join(root, d, f)).mtimeMs)))
const built = o => existsSync(o) ? statSync(o).mtimeMs : 0

// The stage's cities are the shell's, with every name given a prefix, as in the Makefile, so that
// the app's own texts link next to them.
async function cities(headers) {
  const o = join(lib, 'cities.o'), made = join(lib, 'text'), shell = join(root, 'components/shell')
  const from = [join(shell, 'src/cities.c'), join(shell, 'src/find.c'), join(root, 'tools/stage/cities.c'),
    join(root, 'tools/text/make.py')]
  const changed = Math.max(headers, newest(['components/shell']), newest(['components/shell/text'], '.json'),
    ...from.map(f => statSync(f).mtimeMs))
  if (built(o) > changed) return { ok: true, text: '', o }
  const text = await run(python, [join(root, 'tools/text/make.py'), join(shell, 'text'), made])
  if (!text.ok) return { ...text, o }
  const names = [join(made, 'text.h'), join(shell, 'src/find.h'), join(shell, 'include/shell/cities.h')]
    .flatMap(f => readFileSync(f, 'utf8').match(/\b(text|find|city)_[a-z0-9_]*\b/g))
  writeFileSync(join(made, 'names.h'), [...new Set(names)].map(n => `#define ${n} stage_${n}\n`).join(''))
  return { ...await run(cc, [...flags, '-O2', '-I' + made, '-I' + join(shell, 'include'),
    '-include', join(made, 'names.h'), '-c', from[2], '-o', o]), o }
}

// The system's part is built once and again only when a source is newer than its object.
async function library() {
  const headers = Math.max(newest(['components/gfx', 'components/player', 'sdk/include', 'tools/stage',
    'tools/common', 'components/system/include', 'components/board/include', 'components/update/include', 'components/inbox']), statSync(join(root, 'targets/s3/svc/rules.h')).mtimeMs)
  const all = ['components/gfx/src', 'components/gfx/assets', 'components/player/src',
    'tools/common', 'tools/stage'].flatMap(sources)
    .filter(c => !c.endsWith('/cities.c')).concat(join(root, 'targets/s3/svc/rules.c'),
      join(root, 'components/system/src/keymap.c'), join(root, 'components/system/src/opener.c'),
      join(root, 'components/update/src/json.c'), join(root, 'components/inbox/src/inbox.c'))
  mkdirSync(lib, { recursive: true })
  return Promise.all([cities(headers), ...all.map(async c => {
    const o = join(lib, c.slice(root.length + 1).replaceAll('/', '_').replace(/\.c$/, '.o'))
    const t = built(o)
    if (t > statSync(c).mtimeMs && t > headers) return { ok: true, text: '', o }
    return { ...await run(cc, [...flags, '-O2', '-DAPP_FOLDER="the app"', '-c', c, '-o', o]), o }
  })])
}

// The objects of the running program stay until the next good build, for its debug information.
let slot = 'a'
async function build() {
  const objects = join(out, slot === 'a' ? 'b' : 'a')
  mkdirSync(objects, { recursive: true })
  const files = readdirSync(folder).filter(f => f.endsWith('.c') && f !== 'test.c').map(f => join(folder, f))
  const symbol = files.map(f => readFileSync(f, 'utf8').match(/const\s+os_app_t\s+(\w+)\s*=/)?.[1]).find(Boolean)
  if (!symbol) return { ok: false, text: `No file in ${folder} defines a const os_app_t.\n` }
  const app = ['-O0', '-I' + join(out, 'text')]
  if (core) {
    files.push(...sources(join(core, 'src')))
    app.push('-I' + join(root, core, 'include'))
  }
  const crypto = []
  if (name === 'passwords') {
    files.push(join(root, 'tools/vault/openssl.c'))
    if (openssl) {
      app.push('-I' + join(openssl, 'include'))
      crypto.push('-L' + join(openssl, 'lib'))
    }
    crypto.push('-lcrypto')
  }
  if (existsSync(join(folder, 'text'))) {
    const text = await run(python, [join(root, 'tools/text/make.py'), join(folder, 'text'), join(out, 'text')])
    if (!text.ok) return text
    files.push(join(out, 'text/text.c'))
  }
  for (const file of readdirSync(folder).filter(f => f.endsWith('.m3u') || f.endsWith('.p8'))) {
    const data = await run(python, [join(root, 'tools/apps/embed.py'), join(folder, file), join(out, 'text', file + '.inc')])
    if (!data.ok) return data
  }
  const info = join(folder, 'app.json'), declared = []
  if (existsSync(info)) {
    const network = await run(python, [join(root, 'tools/apps/network.py'), info])
    if (!network.ok) return network
    writeFileSync(join(out, 'network.h'), network.text)
    declared.push(`-DAPP_NETWORK="${join(out, 'network.h')}"`)
  }
  const [system, ...compiled] = await Promise.all([
    library(),
    ...files.map((c, i) => run(cc, [...flags, ...app, '-c', c, '-o', join(objects, `${i}.o`)])),
    run(cc, [...flags, '-O1', `-DAPP=${symbol}`, `-DAPP_ID="${name}"`, ...declared, '-c', join(here, 'sim.c'),
      '-o', join(objects, 'sim.o')]),
  ])
  const steps = [...system, ...compiled], text = steps.map(s => s.text).join('')
  if (!steps.every(s => s.ok)) return { ok: false, text }
  const own = [...files.map((_, i) => join(objects, `${i}.o`)), join(objects, 'sim.o')]
  const link = await run(cc, [...san, ...system.map(s => s.o), ...own, ...crypto, '-lm', '-o', join(out, 'app.new')])
  if (!link.ok) return { ok: false, text: text + link.text }
  renameSync(join(out, 'app.new'), join(out, 'app')) // A running app keeps its file.
  slot = basename(objects)
  return { ok: true, text }
}

// --- The app ---

const texts = join(folder, 'text')
const languages = existsSync(texts) ? readdirSync(texts).filter(f => /^[a-z]{2}\.json$/.test(f)).map(f => f.slice(0, 2)).sort() : []
const settings = { speed: '100', card: '1', full: '0', clock: '1', sensor: '1', tilt: '0 0 1000',
  language: languages.includes('en') || !languages.length ? 'en' : languages[0] }
const lines = s => [`speed ${s.speed}`, `card ${s.card}`, `full ${s.full}`, `clock ${s.clock}`,
  `tilt ${s.sensor === '1' ? s.tilt : 'none'}`]

let child = null
const state = { name, languages, settings, folder: join('build/sim', name, 'card') }
const viewers = new Set()
let picture = null

const pack = (kind, data) => {
  const head = Buffer.alloc(5)
  head.write(kind)
  head.writeUInt32LE(data.length, 1)
  return Buffer.concat([head, data])
}
function show(record) {
  const droppable = record[0] === 80
  for (const v of viewers) if (!droppable || !v.writableNeedDrain) v.write(record)
}
function send(change) {
  const { tone, notes, ...rest } = change
  Object.assign(state, rest)
  show(pack('J', Buffer.from(JSON.stringify(change))))
}

function start() {
  const me = spawn(join(out, 'app'), [settings.language], { cwd: out, env })
  let report = '', buffer = Buffer.alloc(0)
  child = me
  me.stdin.on('error', () => {})
  me.stderr.on('data', d => { process.stderr.write(d); report = (report + d).slice(-30000) })
  me.stdout.on('data', d => {
    buffer = Buffer.concat([buffer, d])
    while (buffer.length >= 5 && buffer.length >= 5 + buffer.readUInt32LE(1)) {
      const record = Buffer.from(buffer.subarray(0, 5 + buffer.readUInt32LE(1)))
      buffer = buffer.subarray(record.length)
      if (record[0] === 80) show(picture = record)
      else send(JSON.parse(record.subarray(5)))
    }
  })
  me.on('exit', (code, signal) => {
    if (child === me) child = null
    send({ notes: [0] })
    if (!me.stopping) send({ open: false, error: report || `The app stopped: ${signal ?? code}.` })
  })
  for (const line of lines(settings)) me.stdin.write(line + '\n')
  send({ error: null })
  console.log(`${join(out, 'app')} runs as process ${me.pid}`)
}

// Closing stdin lets the app close and save. A program stopped in a debugger is ended after 3 s.
function stop() {
  const me = child
  if (!me) return
  child = null
  me.stopping = true
  return new Promise(done => {
    const end = setTimeout(() => me.kill('SIGKILL'), 3000)
    me.on('exit', () => { clearTimeout(end); done() })
    me.stdin.end()
  })
}

let building = false, again = false
async function rebuild() {
  if (building) return void (again = true)
  building = true
  do {
    again = false
    const t = performance.now(), result = await build()
    send({ build: result })
    if (result.ok) {
      await stop()
      start()
      console.log(`built and started in ${Math.round(performance.now() - t)} ms`)
    } else {
      process.stderr.write(result.text)
    }
  } while (again)
  building = false
}

// --- The page ---

const localhost = port => [`localhost:${port}`, `127.0.0.1:${port}`]
const commands = /^((key|board) \d{1,5} \d{1,2} [02]|layout|step|g0|open|speed (0|25|100)|(card|full|clock|sensor) [01]|(tilt|turn) -?\d{1,4} -?\d{1,4} -?\d{1,4}|language [a-z]{2})$/

function command(line) {
  if (!commands.test(line)) return false
  const [key, ...value] = line.split(' ')
  if (key === 'language' && !languages.includes(value[0])) return false
  if (key in settings) {
    settings[key] = value.join(' ')
    send({ settings })
    if (key === 'sensor' || key === 'tilt') line = lines(settings)[4]
  }
  if (line === 'open' && !child) start()
  else child?.stdin.write(line + '\n')
  return true
}

// A path on the card: from the root, no empty parts, no . or .., nothing the card cannot store.
const fits = path => /^(\/[^/\\:*?"<>|\x00-\x1f]+)+$/.test(path) && !/\/\.\.?(\/|$)/.test(path) &&
  Buffer.byteLength(path) <= 511

function serve(q, r, port) {
  const own = localhost(port)
  if (!own.includes(q.headers.host)) return r.writeHead(403).end()
  if (q.method === 'POST' && !own.map(h => 'http://' + h).includes(q.headers.origin)) return r.writeHead(403).end()
  const url = new URL(q.url, 'http://localhost')
  if (q.method === 'GET' && url.pathname === '/') {
    r.writeHead(200, { 'content-type': 'text/html; charset=utf-8', 'cache-control': 'no-store',
      'content-security-policy': "default-src 'self' 'unsafe-inline'; img-src 'self' blob:; frame-ancestors 'none'" })
    return r.end(readFileSync(join(here, 'page.html')))
  }
  if (q.method === 'GET' && url.pathname === '/stream') {
    r.writeHead(200, { 'content-type': 'application/octet-stream', 'cache-control': 'no-store' })
    r.write(pack('J', Buffer.from(JSON.stringify(state))))
    if (picture) r.write(picture)
    viewers.add(r)
    return q.on('close', () => viewers.delete(r))
  }
  const body = []
  let size = 0
  q.on('data', d => { size += d.length; if (size <= FILE_MAX) body.push(d) })
  q.on('end', () => {
    const data = Buffer.concat(body), path = url.searchParams.get('path') ?? ''
    let ok = false
    if (q.method === 'POST' && url.pathname === '/do') ok = size < 100 && command(data.toString())
    else if (q.method === 'POST' && url.pathname === '/file' && fits(path) && size <= FILE_MAX && child) {
      child.stdin.write(`file ${size} ${path}\n`)
      child.stdin.write(data)
      ok = true
    }
    r.writeHead(ok ? 204 : 400).end()
  })
}

function listen(port) {
  const server = createServer((q, r) => serve(q, r, port))
  server.on('error', e => {
    if (e.code !== 'EADDRINUSE') throw e
    listen(port + 1)
  })
  server.listen(port, '127.0.0.1', () => console.log(`${name}: http://localhost:${port}`))
}

// --- Start and end ---

const watchers = []
async function end() {
  for (const watcher of watchers) watcher.close()
  for (const p of compilers) p.kill()
  await stop()
  process.exit(0)
}
for (const signal of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(signal, end)
process.on('exit', () => {
  child?.kill('SIGKILL')
  for (const p of compilers) p.kill('SIGKILL')
})

mkdirSync(out, { recursive: true })
listen(+(process.argv[3] ?? 4610))
let soon
for (const dir of core ? [folder, join(root, core)] : [folder]) {
  watchers.push(watch(dir, { recursive: true }, (_, file) => {
    if (!/\.(c|h|json|m3u|p8)$/.test(file ?? '') || resolve(dir, file).startsWith(out)) return
    clearTimeout(soon)
    soon = setTimeout(rebuild, 50)
  }))
}
await rebuild()
